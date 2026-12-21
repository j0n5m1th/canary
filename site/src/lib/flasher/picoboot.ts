// Thin PICOBOOT client (RP2350 datasheet section 5.6.5). Talks only through a Transport, so the
// same code runs against WebUSB and against the simulated device used by the tests.
//
// Byte layouts follow the datasheet and picotool's picoboot_connection/ (used as an oracle, not a
// dependency). Verified on one real board (Chrome, Windows): exclusive access, erase, write, read,
// status and reboot2; GET_INFO and OTP_READ replies were captured from the same board (RP2350 A2).

export const XIP_BASE = 0x10000000;
export const FLASH_SECTOR = 4096;
export const FLASH_PAGE = 256;
/** Bytes per erase command: keeps each one well inside the transfer timeout even on a slow flash chip. */
export const ERASE_CHUNK = 16 * FLASH_SECTOR;

const MAGIC = 0x431fd10b;
const CMD_SIZE = 32;
/** Buffer size for reading the zero-length acknowledgment packet (WebUSB may not complete a 0-byte read). */
const ACK_READ = 64;
/** Upper bound requested for a GET_INFO reply; the bootrom sends only what the flags select. */
const GET_INFO_REPLY_MAX = 64;

export const Cmd = {
  EXCLUSIVE_ACCESS: 0x01,
  REBOOT: 0x02,
  FLASH_ERASE: 0x03,
  READ: 0x84,
  WRITE: 0x05,
  EXIT_XIP: 0x06,
  ENTER_CMD_XIP: 0x07,
  EXEC: 0x08,
  VECTOR_TABLE: 0x09,
  REBOOT2: 0x0a,
  GET_INFO: 0x8b,
  OTP_READ: 0x8c,
  OTP_WRITE: 0x0d,
} as const;

export const ExclusiveMode = { NOT_EXCLUSIVE: 0, EXCLUSIVE: 1, EXCLUSIVE_AND_EJECT: 2 } as const;

/** GET_INFO sub-type 1 (SYS_INFO) flag bits; the reply carries the selected items in this order. */
export const SysInfo = { CHIP_INFO: 0x0001, CRITICAL: 0x0002, CPU_INFO: 0x0004, FLASH_DEV_INFO: 0x0008 } as const;

/** Words each SYS_INFO item occupies in the reply, in reply order. CHIP_INFO is the package selection, then the 64-bit chip ID. */
const SYS_INFO_WORDS: readonly (readonly [number, number])[] = [
  [SysInfo.CHIP_INFO, 3], [SysInfo.CRITICAL, 1], [SysInfo.CPU_INFO, 1], [SysInfo.FLASH_DEV_INFO, 1],
];
const SYS_INFO_KNOWN = SYS_INFO_WORDS.reduce((m, [bit]) => m | bit, 0);

/** OTP rows holding BOOT_FLAGS0 and its two redundant copies (otp_data.h); bit 5 is FLASH_DEVINFO_ENABLE. */
const OTP_BOOT_FLAGS0_ROW = 0x48;
const BOOT_FLAGS0_FLASH_DEVINFO_ENABLE = 1 << 5;

export const Reboot2 = { NORMAL: 0x0, BOOTSEL: 0x2, RAM_IMAGE: 0x3, FLASH_UPDATE: 0x4 } as const;

/** Control requests on the PICOBOOT interface. */
export const IfRequest = { RESET: 0x41, CMD_STATUS: 0x42 } as const;

/** What the flasher needs from a USB device, already claimed on the PICOBOOT interface. */
export interface Transport {
  /** Vendor control transfer, device-to-host, to the interface. */
  controlIn(request: number, length: number): Promise<Uint8Array>;
  /** Vendor control transfer, host-to-device, to the interface (no data stage). */
  controlOut(request: number): Promise<void>;
  /** Bulk OUT; a zero-length array sends the zero-length packet used to acknowledge reads. */
  bulkOut(data: Uint8Array): Promise<void>;
  /** Bulk IN of up to `length` bytes (0 receives the acknowledgment ZLP). */
  bulkIn(length: number): Promise<Uint8Array>;
}

export class PicobootError extends Error {
  readonly statusCode: number;
  constructor(message: string, statusCode = 0) {
    super(message);
    this.statusCode = statusCode;
    this.name = "PicobootError";
  }
}

const STATUS_NAMES: Record<number, string> = {
  0: "ok", 1: "unknown command", 2: "invalid command length", 3: "invalid transfer length",
  4: "invalid address", 5: "bad alignment", 6: "interleaved write", 7: "rebooting",
  8: "unknown error", 9: "invalid state", 10: "not permitted", 11: "invalid arg",
  12: "buffer too small", 13: "precondition not met", 14: "modified data", 15: "invalid data",
  16: "not found", 17: "unsupported modification",
};

export function encodeCommand(token: number, id: number, size: number, transferLength: number, args: number[], byteArgs: number[] = []): Uint8Array {
  const out = new Uint8Array(CMD_SIZE);
  const v = new DataView(out.buffer);
  v.setUint32(0, MAGIC, true);
  v.setUint32(4, token, true);
  out[8] = id;
  out[9] = size;
  v.setUint32(12, transferLength, true);
  byteArgs.forEach((b, i) => { out[16 + i] = b; });
  args.forEach((a, i) => v.setUint32(16 + i * 4, a >>> 0, true));
  return out;
}

/** The chip's unique 64-bit ID (what picotool prints as "chipid"; it identifies the individual board). */
export interface ChipInfo { packageSel: number; chipId: bigint; }
export interface SysInfoResult {
  /** The subset of the requested flags the bootrom answered; items it did not answer are undefined below. */
  supported: number;
  chip?: ChipInfo;
  flashSizeBytes?: number;
  /** The reply's data words, after the length and flags words. */
  raw: number[];
}

/** Flash size from a FLASH_DEV_INFO word: CS0_SIZE in bits 11:8 is a power-of-two code, 0 = none (0x0c00 = 16 MiB, as picotool reports). */
export function flashSizeFromDevInfo(word: number): number {
  const code = (word >>> 8) & 0xf;
  return code === 0 ? 0 : 4096 << code;
}

export class Picoboot {
  private token = 1;

  private readonly t: Transport;
  constructor(t: Transport) { this.t = t; }

  private async run(id: number, size: number, args: number[], opts: { byteArgs?: number[]; out?: Uint8Array; inLength?: number } = {}): Promise<Uint8Array> {
    const transfer = opts.out?.length ?? opts.inLength ?? 0;
    const token = this.token++;
    await this.t.bulkOut(encodeCommand(token, id, size, transfer, args, opts.byteArgs));
    let result: Uint8Array = new Uint8Array(0);
    try {
      if (opts.out && transfer > 0) await this.t.bulkOut(opts.out);
      else if (opts.inLength) {
        result = await this.t.bulkIn(opts.inLength);
        if (result.length !== opts.inLength) throw new PicobootError(`short read: ${result.length} of ${opts.inLength} bytes`);
      }
      // Acknowledge: a zero-length packet in the opposite direction of the data stage. After a
      // read the data has already arrived in full, so a failed acknowledgment is recovered from
      // (the interface reset below) instead of failing the whole read; the status check that
      // follows still catches a genuine bootrom error.
      if (opts.inLength) {
        try { await this.t.bulkOut(new Uint8Array(0)); } catch { await this.recover(); }
      } else await this.t.bulkIn(ACK_READ);
    } catch (e) {
      // A rejected command stalls the data stage; the bootrom's status says why, so prefer it.
      let reason: unknown = e;
      try { await this.check(); } catch (statusError) { if (statusError instanceof PicobootError && statusError.statusCode) reason = statusError; }
      await this.recover();
      throw reason;
    }
    return result;
  }

  /** Status of the last command: throws if the bootrom reports an error. */
  async commandStatus(): Promise<{ token: number; code: number; cmdId: number; inProgress: boolean }> {
    const d = await this.t.controlIn(IfRequest.CMD_STATUS, 16);
    if (d.length < 16) throw new PicobootError("short status reply");
    const v = new DataView(d.buffer, d.byteOffset, d.byteLength);
    return { token: v.getUint32(0, true), code: v.getUint32(4, true), cmdId: d[8], inProgress: d[9] !== 0 };
  }

  /** Throws unless the last command completed with status 0. */
  async check(): Promise<void> {
    const s = await this.commandStatus();
    if (s.code !== 0) throw new PicobootError(`bootrom reported ${STATUS_NAMES[s.code] ?? "status " + s.code} (command 0x${s.cmdId.toString(16)})`, s.code);
  }

  /** Clears a stalled/aborted command state (the interface reset request). */
  async recover(): Promise<void> {
    try { await this.t.controlOut(IfRequest.RESET); } catch { /* device may be gone */ }
  }

  async claim(): Promise<void> { await this.recover(); }

  async exclusive(mode: number): Promise<void> {
    await this.run(Cmd.EXCLUSIVE_ACCESS, 1, [], { byteArgs: [mode] });
    await this.check();
  }

  async info(flags: number = SysInfo.CHIP_INFO | SysInfo.FLASH_DEV_INFO): Promise<SysInfoResult> {
    if (flags & ~SYS_INFO_KNOWN) throw new PicobootError("GET_INFO: a requested item has no known reply layout");
    // picoboot_get_info_cmd: bType u8 (1 = SYS_INFO), bParam u8, wParam u16, dParams[3] u32 (SDK
    // boot/picoboot.h); dParams[0] is the flag mask. 16 argument bytes.
    const bytes = encodeCommand(this.token++, Cmd.GET_INFO, 16, GET_INFO_REPLY_MAX, [], [1]);
    new DataView(bytes.buffer).setUint32(20, flags, true);
    await this.t.bulkOut(bytes);
    let reply: Uint8Array;
    try {
      reply = await this.t.bulkIn(GET_INFO_REPLY_MAX);
      await this.t.bulkOut(new Uint8Array(0));
    } catch (e) { await this.recover(); throw e; }
    await this.check();
    const v = new DataView(reply.buffer, reply.byteOffset, reply.byteLength);
    const words: number[] = [];
    for (let i = 0; i + 4 <= reply.length; i += 4) words.push(v.getUint32(i, true));
    // Observed on a real RP2350 (A2), not what the SDK's rom_get_sys_info() documents for the ROM
    // call: word 0 is the number of words that follow it, word 1 the flags the bootrom answered,
    // then those items in flag order. E.g. flags 0x9 -> [5, 0x9, package, chipid lo, chipid hi,
    // flash devinfo]; the flash word is the LAST word, not the fourth.
    if (words.length < 2) throw new PicobootError(`GET_INFO reply too short (${reply.length} bytes)`);
    if (words[0] + 1 > words.length) throw new PicobootError(`truncated GET_INFO reply: it announces ${words[0]} words after the first but carries ${words.length - 1}`);
    const supported = words[1] & flags;
    const data = words.slice(2, 1 + words[0]);
    const result: SysInfoResult = { supported, raw: data };
    let i = 0;
    for (const [bit, count] of SYS_INFO_WORDS) {
      if (!(supported & bit)) continue;
      if (i + count > data.length) throw new PicobootError(`truncated GET_INFO reply: ${data.length} data words, item 0x${bit.toString(16)} needs ${count} more at word ${i}`);
      if (bit === SysInfo.CHIP_INFO) result.chip = { packageSel: data[i], chipId: (BigInt(data[i + 2]) << 32n) | BigInt(data[i + 1]) };
      else if (bit === SysInfo.FLASH_DEV_INFO) result.flashSizeBytes = flashSizeFromDevInfo(data[i]);
      i += count;
    }
    return result;
  }

  async read(offset: number, length: number): Promise<Uint8Array> {
    const data = await this.run(Cmd.READ, 8, [XIP_BASE + offset, length], { inLength: length });
    await this.check();
    return data;
  }

  /** Takes flash out of XIP so it can be erased/programmed (no arguments, no data). */
  async exitXip(): Promise<void> {
    await this.run(Cmd.EXIT_XIP, 0, []);
    await this.check();
  }

  /** Puts flash back in XIP command mode; without it a flash READ returns zeros. */
  async enterCmdXip(): Promise<void> {
    await this.run(Cmd.ENTER_CMD_XIP, 0, []);
    await this.check();
  }

  async eraseFlash(offset: number, length: number): Promise<void> {
    if (offset % FLASH_SECTOR || length % FLASH_SECTOR) throw new PicobootError("erase must be sector (4 KiB) aligned");
    await this.run(Cmd.FLASH_ERASE, 8, [XIP_BASE + offset, length]);
    await this.check();
  }

  async writeFlash(offset: number, data: Uint8Array): Promise<void> {
    if (offset % FLASH_PAGE || data.length % FLASH_PAGE) throw new PicobootError("write must be page (256 B) aligned");
    await this.run(Cmd.WRITE, 8, [XIP_BASE + offset, data.length], { out: data });
    await this.check();
  }

  /** OTP_READ: `count` rows from `row`, as 4-byte raw words or 2-byte ECC halfwords. */
  async otpRead(row: number, count: number, ecc: boolean): Promise<Uint8Array> {
    // OTP_READ args: wRow u16, wRowCount u16, bEcc u8; cmd size 5
    const len = count * (ecc ? 2 : 4);
    const data = await this.run(Cmd.OTP_READ, 5, [], { byteArgs: [row & 0xff, row >> 8, count & 0xff, count >> 8, ecc ? 1 : 0], inLength: len });
    await this.check();
    return data;
  }

  /**
   * True when the bootrom's flash size comes from OTP (BOOT_FLAGS0.FLASH_DEVINFO_ENABLE); false when
   * it is only the bootrom's default of 16 MiB, which says nothing about the chip fitted; undefined
   * when OTP could not be read. The bootrom's GET_INFO flash size is a measurement only in the first case.
   */
  async flashSizeIsConfigured(): Promise<boolean | undefined> {
    try {
      const d = await this.otpRead(OTP_BOOT_FLAGS0_ROW, 3, false);
      const dv = new DataView(d.buffer, d.byteOffset, d.byteLength);
      const [a, b, c] = [dv.getUint32(0, true), dv.getUint32(4, true), dv.getUint32(8, true)];
      // The three rows are redundant copies; take the bitwise majority.
      return (((a & b) | (a & c) | (b & c)) & BOOT_FLAGS0_FLASH_DEVINFO_ENABLE) !== 0;
    } catch { return undefined; }
  }

  /** Reboots; the device disappears, so there is no status to read afterwards. */
  async reboot2(flags: number = Reboot2.NORMAL, delayMs = 500, p0 = 0, p1 = 0): Promise<void> {
    try {
      await this.run(Cmd.REBOOT2, 16, [flags, delayMs, p0, p1]);
    } catch {
      // The bootrom may drop off the bus before the acknowledgment; callers verify before rebooting.
    }
  }
}
