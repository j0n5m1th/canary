// A simulated BOOTSEL device implementing the PICOBOOT wire protocol on a Transport, for tests.
// It models flash as NOR (erase sets 0xFF, programming can only clear bits), enforces the
// bootrom's alignment rules, and has hooks to inject the faults the flash flow must survive.
import { Cmd, FLASH_PAGE, FLASH_SECTOR, IfRequest, XIP_BASE, type Transport } from "./picoboot.ts";

export interface MockOptions {
  flashBytes?: number;
  /** CHIP_INFO words: package selection, then the 64-bit chip ID as low and high words. */
  chip?: [number, number, number];
  /** Flags the simulated bootrom answers in GET_INFO (default: all four SYS_INFO items). */
  infoSupported?: number;
  /** Replace the whole GET_INFO reply (flags word first), to simulate a malformed one. */
  infoReply?: number[];
  /** BOOT_FLAGS0.FLASH_DEVINFO_ENABLE in OTP (default true); false = the bootrom reports its 16 MiB default. */
  otpFlashDevinfo?: boolean;
  /** Behave like a chip smaller than the bootrom's 16 MiB default: addresses wrap around at `flashBytes`. */
  wrap?: boolean;
  /** A freshly connected board: ENTER_CMD_XIP only takes effect after EXIT_XIP (or an erase/write), until then reads return zeros. */
  coldXip?: boolean;
  /** Reads always return zeros, whatever the XIP commands say. */
  xipBroken?: boolean;
  /** Fail (status "unknown error") every erase at or above this flash offset. */
  failEraseFrom?: number;
  /** Fail every OTP_READ with "not permitted". */
  otpUnreadable?: boolean;
}

export class MockDevice implements Transport {
  readonly flash: Uint8Array;
  /** Every command received: id, address and size, for golden-vector style assertions. */
  readonly log: { id: number; addr: number; size: number; bytes: Uint8Array }[] = [];
  exclusive = 0;
  rebooted = false;
  /** Flip one bit of the next write whose offset range contains this flash offset (once). */
  corruptWriteAt: number | null = null;
  /** Throw (device unplugged) on the Nth write command, 1-based. */
  unplugOnWrite: number | null = null;
  /** Make every read return flipped data from this flash offset on. */
  badReadFrom: number | null = null;
  private writes = 0;
  /** Flash is readable only after ENTER_CMD_XIP; erase/program/EXIT_XIP take it away (as on the chip). */
  private xipReady = false;
  private xipExited = false;
  private status = 0;
  private lastId = 0;
  private lastToken = 0;
  private pendingWrite: { addr: number; size: number } | null = null;
  private inQueue: Uint8Array | null = null;
  private readonly chip: [number, number, number];
  private readonly opts: MockOptions;

  constructor(opts: MockOptions = {}) {
    this.opts = opts;
    this.flash = new Uint8Array(opts.flashBytes ?? 4 * 1024 * 1024).fill(0xff);
    this.chip = opts.chip ?? [0, 0xab886025, 0xd4d4aacf];
  }

  private fail(code: number): void { this.status = code; }

  private flashOffset(addr: number, size: number): number | null {
    let off = addr - XIP_BASE;
    if (this.opts.wrap && off >= 0 && off < 16 * 1024 * 1024) off %= this.flash.length;
    return off >= 0 && off + size <= this.flash.length ? off : null;
  }

  async controlIn(request: number, length: number): Promise<Uint8Array> {
    if (request !== IfRequest.CMD_STATUS) throw new Error("unexpected control request");
    const b = new Uint8Array(16);
    const v = new DataView(b.buffer);
    v.setUint32(0, this.lastToken, true);
    v.setUint32(4, this.status, true);
    b[8] = this.lastId;
    return b.slice(0, length);
  }

  async controlOut(request: number): Promise<void> {
    if (request === IfRequest.RESET) { this.pendingWrite = null; this.inQueue = null; this.status = 0; return; }
    throw new Error("unexpected control request");
  }

  async bulkOut(data: Uint8Array): Promise<void> {
    if (this.pendingWrite) {
      const { addr, size } = this.pendingWrite;
      this.pendingWrite = null;
      if (data.length !== size) return this.fail(3);
      this.program(addr, data);
      return;
    }
    if (data.length === 0) return; // acknowledgment of a read
    if (data.length !== 32) throw new Error(`command must be 32 bytes, got ${data.length}`);
    this.command(data);
  }

  async bulkIn(length: number): Promise<Uint8Array> {
    const q = this.inQueue ?? new Uint8Array(0);
    this.inQueue = null;
    return q.slice(0, length);
  }

  private program(addr: number, data: Uint8Array): void {
    this.writes += 1;
    if (this.unplugOnWrite === this.writes) throw new Error("device unplugged");
    const off = this.flashOffset(addr, data.length);
    if (off === null) return this.fail(4);
    for (let i = 0; i < data.length; i++) this.flash[off + i] &= data[i];
    if (this.corruptWriteAt !== null && this.corruptWriteAt >= off && this.corruptWriteAt < off + data.length) {
      this.flash[this.corruptWriteAt] ^= 0x01;
      this.corruptWriteAt = null;
    }
  }

  private command(c: Uint8Array): void {
    const v = new DataView(c.buffer, c.byteOffset, c.byteLength);
    if (v.getUint32(0, true) !== 0x431fd10b) return this.fail(1);
    const id = c[8];
    const transfer = v.getUint32(12, true);
    const addr = v.getUint32(16, true);
    const size = v.getUint32(20, true);
    this.lastToken = v.getUint32(4, true);
    this.lastId = id;
    this.status = 0;
    this.log.push({ id, addr, size, bytes: c.slice() });
    switch (id) {
      case Cmd.EXCLUSIVE_ACCESS: this.exclusive = c[16]; break;
      case Cmd.FLASH_ERASE: {
        const off = this.flashOffset(addr, size);
        if (addr % FLASH_SECTOR || size % FLASH_SECTOR) return this.fail(5);
        if (off === null) return this.fail(4);
        if (this.opts.failEraseFrom !== undefined && off >= this.opts.failEraseFrom) return this.fail(8);
        this.flash.fill(0xff, off, off + size);
        this.xipReady = false;
        this.xipExited = true;
        break;
      }
      case Cmd.WRITE:
        if (addr % FLASH_PAGE || size % FLASH_PAGE || transfer !== size) return this.fail(5);
        if (this.flashOffset(addr, size) === null) return this.fail(4);
        this.pendingWrite = { addr, size };
        this.xipReady = false;
        break;
      case Cmd.READ: {
        const off = this.flashOffset(addr, size);
        if (off === null) return this.fail(4);
        const out = this.xipReady ? this.flash.slice(off, off + size) : new Uint8Array(size);
        if (this.badReadFrom !== null) for (let i = 0; i < size; i++) if (off + i >= this.badReadFrom) out[i] ^= 0x80;
        this.inQueue = out;
        break;
      }
      case Cmd.GET_INFO: {
        // Reply as a real RP2350 sends it: [words that follow, flags answered, items in flag order].
        const flags = v.getUint32(20, true) & (this.opts.infoSupported ?? 0xf);
        const words: number[] = [0, flags];
        if (flags & 1) words.push(...this.chip);
        if (flags & 2) words.push(0);
        if (flags & 4) words.push(0);
        // Without OTP configuration the bootrom reports its 16 MiB default whatever chip is fitted.
        if (flags & 8) words.push((this.opts.otpFlashDevinfo === false ? 12 : this.sizeCode()) << 8);
        words[0] = words.length - 1;
        const w = this.opts.infoReply ?? words;
        const out = new Uint8Array(w.length * 4);
        const ov = new DataView(out.buffer);
        w.forEach((x, i) => ov.setUint32(i * 4, x >>> 0, true));
        this.inQueue = out;
        break;
      }
      case Cmd.OTP_READ: {
        if (this.opts.otpUnreadable) return this.fail(10);
        const row = v.getUint16(16, true), count = v.getUint16(18, true), ecc = c[20] !== 0;
        if (ecc || row !== 0x48 || count !== 3) return this.fail(11);
        const out = new Uint8Array(12);
        const ov = new DataView(out.buffer);
        for (let i = 0; i < 3; i++) ov.setUint32(i * 4, (this.opts.otpFlashDevinfo ?? true) ? 0x20 : 0, true);
        this.inQueue = out;
        break;
      }
      case Cmd.EXIT_XIP: this.xipReady = false; this.xipExited = true; break;
      case Cmd.ENTER_CMD_XIP: this.xipReady = !this.opts.xipBroken && (!this.opts.coldXip || this.xipExited); break;
      case Cmd.REBOOT2: this.rebooted = true; break;
      default: this.fail(1);
    }
  }

  private sizeCode(): number { return Math.log2(this.flash.length / 4096); }
}
