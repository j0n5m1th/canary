// Finding and erasing the board's saved logs (the "saved-logs" range a release declares in its signed
// manifest). Pure logic over a Picoboot client, like flash_flow.ts, which decides when to call it.
//
// The flasher does not parse the log store's format. A sector is "in use" if it is not entirely 0xFF,
// and only such sectors are erased, in ascending address order: a record's header sector is its first
// sector, so an interrupted erase leaves payload with no header, which the board ignores. The record
// count (reported after a delete) counts sectors that start with the store's header magic; it is a
// display number only and never decides what is erased.
import { ERASE_CHUNK, FLASH_SECTOR, type Picoboot } from "./picoboot.ts";
import type { Erasable } from "./manifest.ts";

export const SAVED_LOGS = "saved-logs";

/** "LLOG" as the store writes it (src/log_store/log_store_layout.h, kHeaderMagic, little-endian). */
const LOG_HEADER_MAGIC = [0x4c, 0x4c, 0x4f, 0x47];

export interface LogScan {
  region: Erasable;
  /** Flash offsets of the sectors that are not blank, ascending. */
  sectors: number[];
  /** Sectors that begin with the log header magic: roughly one per saved bundle. */
  records: number;
  bytes: number;
}

/** What the read-through saw, for the technical log: sectors in use, blank (0xFF) and zero-filled. */
export interface ScanStats { inUse: number; blank: number; zeros: number; }
export type ScanOutcome = { ok: true; scan: LogScan | null; stats: ScanStats } | { ok: false; reason: string };

export interface ScanOptions {
  region: Erasable;
  /** What the bootrom reports; it is the default 16 MiB unless the board's OTP configures the flash, so it is not trusted alone. */
  flashSize: number;
  /** Flash offset of the firmware image, read to detect a chip that is smaller than it claims. */
  imageOffset: number;
  /** Smallest flash the release supports: a smaller chip mirrors itself at multiples of this. */
  probeStep: number;
  /** Bytes per read command (multiple of the sector size). */
  chunk: number;
  onProgress?: (done: number, total: number) => void;
  checkAbort?: () => void;
}

const isBlank = (b: Uint8Array) => b.every((x) => x === 0xff);
const isZero = (b: Uint8Array) => b.every((x) => x === 0);
const same = (a: Uint8Array, b: Uint8Array) => a.length === b.length && a.every((x, i) => x === b[i]);

/**
 * Reads the declared range and lists what is stored in it. `ok: false` means the range cannot be
 * trusted on this board: a request to delete is then refused, before anything is changed.
 */
export async function scanSavedLogs(pb: Picoboot, o: ScanOptions): Promise<ScanOutcome> {
  const { region } = o;
  const end = region.offset + region.length;
  if (o.flashSize < end) return { ok: false, reason: `the board reports ${o.flashSize / 1024 / 1024} MiB of flash, less than the ${end / 1024 / 1024} MiB the release expects` };
  // Flash reads need the chip in XIP command mode, and the state a board is in when it is connected
  // differs (entered from running firmware or by the BOOTSEL button): ENTER_CMD_XIP alone left reads
  // returning zeros on some first connections. Exit first, as the flash path does, then enter, and do not
  // trust a first sector that reads as all zeros.
  let reference: Uint8Array = new Uint8Array(0);
  for (let attempt = 0; attempt < 2; attempt++) {
    await pb.exitXip();
    await pb.enterCmdXip();
    reference = await pb.read(o.imageOffset, FLASH_SECTOR);
    if (!isZero(reference)) break;
  }
  if (isZero(reference)) return { ok: false, reason: "flash reads back as zeros, so it cannot be inspected" };
  // A chip smaller than the bootrom believes wraps around: the "log" range would then be a copy of the
  // firmware's own flash, and erasing it would erase the firmware. Compare the first sector of the
  // image with the same-sized sector at every multiple of the smallest supported flash inside the range.
  if (isBlank(reference)) return { ok: false, reason: "there is no firmware at the start of flash to check the flash size against" };
  for (let p = Math.ceil(region.offset / o.probeStep) * o.probeStep; p < end; p += o.probeStep) {
    if (same(await pb.read(p, FLASH_SECTOR), reference)) return { ok: false, reason: `flash wraps around at ${p / 1024 / 1024} MiB: the chip is smaller than it reports` };
  }
  const sectors: number[] = [];
  let records = 0, blank = 0, zeros = 0;
  for (let off = region.offset; off < end; off += o.chunk) {
    o.checkAbort?.();
    const n = Math.min(o.chunk, end - off);
    const data = await pb.read(off, n);
    for (let s = 0; s < n; s += FLASH_SECTOR) {
      const sector = data.subarray(s, s + FLASH_SECTOR);
      if (isBlank(sector)) { blank++; continue; }
      if (isZero(sector)) zeros++;
      sectors.push(off + s);
      if (LOG_HEADER_MAGIC.every((b, i) => sector[i] === b)) records++;
    }
    o.onProgress?.(off + n - region.offset, region.length);
  }
  const stats = { inUse: sectors.length, blank, zeros };
  return { ok: true, scan: sectors.length ? { region, sectors, records, bytes: sectors.length * FLASH_SECTOR } : null, stats };
}

/** Consecutive sectors merged into erase commands of at most ERASE_CHUNK bytes, ascending. */
export function eraseRuns(sectors: number[]): { offset: number; length: number }[] {
  const runs: { offset: number; length: number }[] = [];
  for (const s of sectors) {
    const last = runs[runs.length - 1];
    if (last && last.offset + last.length === s && last.length < ERASE_CHUNK) last.length += FLASH_SECTOR;
    else runs.push({ offset: s, length: FLASH_SECTOR });
  }
  return runs;
}

/** Erases the scanned sectors, then reads them back and checks they are blank. Throws on any failure. */
export async function clearSavedLogs(pb: Picoboot, scan: LogScan, chunk: number, onProgress?: (done: number, total: number) => void): Promise<void> {
  const runs = eraseRuns(scan.sectors);
  const total = scan.sectors.length * FLASH_SECTOR;
  await pb.exitXip();
  let done = 0;
  for (const r of runs) {
    await pb.eraseFlash(r.offset, r.length);
    done += r.length;
    onProgress?.(done, total);
  }
  await pb.enterCmdXip();
  for (const r of runs) {
    for (let off = 0; off < r.length; off += chunk) {
      const n = Math.min(chunk, r.length - off);
      if (!isBlank(await pb.read(r.offset + off, n))) throw new Error(`the flash at 0x${(r.offset + off).toString(16)} did not erase`);
    }
  }
}
