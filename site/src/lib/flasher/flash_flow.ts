// The flashing sequence: pure logic over a
// Picoboot client, so every step and failure path runs in the unit tests against a simulated device.
import { alignUp, sha256Hex, type Manifest } from "./manifest.ts";
import { ERASE_CHUNK, ExclusiveMode, FLASH_PAGE, FLASH_SECTOR, Reboot2, type Picoboot } from "./picoboot.ts";
import { clearSavedLogs, SAVED_LOGS, scanSavedLogs, type LogScan } from "./saved_logs.ts";

export type Phase = "checking" | "preparing" | "scanning" | "erasing" | "writing" | "verifying" | "clearing" | "rebooting" | "done";
export interface Progress { phase: Phase; done: number; total: number; message?: string; }

export class FlashError extends Error {
  /** "logs": the firmware is flashed and verified but the saved logs could not be deleted. */
  readonly kind: "refused" | "verify" | "device" | "aborted" | "logs";
  constructor(message: string, kind: "refused" | "verify" | "device" | "aborted" | "logs") { super(message); this.kind = kind; this.name = "FlashError"; }
}

export interface FlashInput {
  picoboot: Picoboot;
  manifest: Manifest;
  /** The firmware image as downloaded; checked against the manifest before the device is touched. */
  image: Uint8Array;
  onProgress?: (p: Progress) => void;
  signal?: AbortSignal;
  /** One-line diagnostics (verify mismatches and the like) for the page's technical log. */
  onLog?: (line: string) => void;
  subtle?: SubtleCrypto;
  /** Bytes per write/read command (multiple of 256). */
  chunk?: number;
  /**
   * Also delete the board's saved logs, after the new firmware is written and verified. Needs a release
   * that declares the saved-logs range; the range is read first and the flash refuses, before erasing
   * anything, if it cannot be shown to be safe. Default: the logs are neither read nor touched.
   */
  deleteLogs?: boolean;
  /** A sentence for the person flashing, e.g. that deleting was requested but no saved logs were found. */
  onNotice?: (text: string) => void;
}

export interface FlashResult {
  version: string; bytesWritten: number; attempts: number; flashSizeBytes: number; /** The board's unique chip ID, 16 hex digits. */ chipId?: string;
  /** True when the flash size came from the board's OTP configuration; false when it is only the bootrom's default. */
  flashSizeConfigured: boolean;
  /** Bytes of saved logs erased (0 when not requested or none were found), and roughly how many bundles that was. */
  logBytesDeleted: number;
  logBundlesDeleted: number;
}

const MAX_ATTEMPTS = 2;

/** The inviolable range rule: `[offset, offset+length)` must not touch any preserved region. */
export function overlapsPreserved(m: Manifest, offset: number, length: number): string | null {
  for (const p of m.preserve) if (offset < p.offset + p.length && p.offset < offset + length) return p.name;
  return null;
}

/** Where and how the read-back differs from the image, for the log and the error message. */
export function describeMismatch(expected: Uint8Array, actual: Uint8Array): string {
  let first = -1, count = 0;
  for (let i = 0; i < expected.length; i++) {
    if (expected[i] !== actual[i]) { if (first < 0) first = i; count++; }
  }
  if (first < 0) return "no byte differs";
  const hex = (a: Uint8Array) => [...a.subarray(first, first + 8)].map((b) => b.toString(16).padStart(2, "0")).join(" ");
  return `${count} of ${expected.length} bytes differ, first at offset 0x${first.toString(16)}: wrote ${hex(expected)}, read ${hex(actual)}`;
}

export async function flash(input: FlashInput): Promise<FlashResult> {
  const { picoboot: pb, manifest: m, image, signal } = input;
  const chunk = input.chunk ?? FLASH_SECTOR;
  const emit = (phase: Phase, done = 0, total = 0, message?: string) => input.onProgress?.({ phase, done, total, message });
  const checkAbort = () => { if (signal?.aborted) throw new FlashError("canceled before anything dangerous happened", "aborted"); };

  // 1. The image must be exactly what the signed manifest describes, before the device is touched.
  emit("checking", 0, 0, "checking the download");
  if (image.length !== m.size) throw new FlashError(`the download is ${image.length} bytes but the manifest says ${m.size}`, "refused");
  if ((await sha256Hex(image, input.subtle)) !== m.sha256) throw new FlashError("the download does not match the signed checksum; refusing to flash", "refused");
  const eraseLength = alignUp(m.size, FLASH_SECTOR);
  const clash = overlapsPreserved(m, m.flash_offset, eraseLength);
  if (clash) throw new FlashError(`refusing: the write range would overwrite the preserved "${clash}" region`, "refused");
  const logRegion = m.erasable?.find((e) => e.name === SAVED_LOGS);
  if (logRegion) {
    const hit = overlapsPreserved(m, logRegion.offset, logRegion.length);
    if (hit) throw new FlashError(`refusing: the saved-logs range would erase the preserved "${hit}" region`, "refused");
    if (logRegion.offset < m.flash_offset + eraseLength && m.flash_offset < logRegion.offset + logRegion.length) {
      throw new FlashError("refusing: the saved-logs range overlaps the firmware image", "refused");
    }
  }
  checkAbort();

  // 2. Claim the device and look at it.
  emit("preparing", 0, 0, "reading the board");
  try {
    await pb.claim();
    await pb.exclusive(ExclusiveMode.EXCLUSIVE);
    const info = await pb.info();
    if (info.flashSizeBytes === undefined) {
      throw new FlashError("the board did not report its flash size, so it cannot be checked; refusing to flash", "refused");
    }
    const flashSize = info.flashSizeBytes;
    if (flashSize < m.min_flash_bytes) {
      throw new FlashError(`this board reports ${flashSize / 1024 / 1024} MiB of flash; the firmware needs at least ${m.min_flash_bytes / 1024 / 1024} MiB. Is it the right board?`, "refused");
    }
    // The bootrom reports 16 MiB unless the board's OTP configures the flash; then the check above proves nothing.
    const configured = (await pb.flashSizeIsConfigured()) === true;
    if (!configured) input.onLog?.(`flash size ${flashSize / 1024 / 1024} MiB is the bootrom's default or could not be confirmed from OTP; it is not a measurement of the chip`);
    checkAbort();

    // Saved logs, only when the user chose to delete them: find what is there and prove the range is safe
    // to erase before anything is touched; the delete itself happens after the new firmware verifies.
    let wipe: LogScan | null = null;
    if (input.deleteLogs) {
      if (!logRegion) throw new FlashError("this release does not offer deleting saved logs; flash without that option", "refused");
      emit("scanning", 0, logRegion.length, "looking for saved logs");
      const found = await scanSavedLogs(pb, {
        region: logRegion, flashSize, imageOffset: m.flash_offset, probeStep: m.min_flash_bytes, chunk,
        onProgress: (done, total) => emit("scanning", done, total, "looking for saved logs"), checkAbort,
      });
      if (!found.ok) {
        input.onLog?.(`saved logs: cannot be deleted (${found.reason})`);
        throw new FlashError(`the saved logs cannot be deleted on this board: ${found.reason}. Nothing was changed. Flash again without the delete option to flash the firmware only.`, "refused");
      }
      input.onLog?.(`saved logs: read ${logRegion.length} bytes: ${found.stats.inUse} sectors in use (${found.stats.zeros} all zeros), ${found.stats.blank} blank`);
      if (found.scan) {
        wipe = found.scan;
        input.onLog?.(`saved logs: ${wipe.records} bundle(s), ${wipe.bytes} bytes; deleting them after the flash`);
      } else {
        input.onLog?.("saved logs: none found");
        input.onNotice?.("No saved logs were found on this board.");
      }
    }

    // 3. Erase exactly the image's sectors, write, read back, compare; one automatic retry.
    // `expected` is everything the erase touched: the image, then 0xFF to the end of its last sector.
    const expected = new Uint8Array(eraseLength).fill(0xff);
    expected.set(image);
    const padded = expected.subarray(0, alignUp(m.size, FLASH_PAGE));
    let lastError = "";
    for (let attempt = 1; attempt <= MAX_ATTEMPTS; attempt++) {
      await pb.exitXip();
      emit("erasing", 0, eraseLength, attempt > 1 ? "erasing again" : undefined);
      for (let off = 0; off < eraseLength; off += ERASE_CHUNK) {
        const n = Math.min(ERASE_CHUNK, eraseLength - off);
        await pb.eraseFlash(m.flash_offset + off, n);
        emit("erasing", off + n, eraseLength);
        checkAbort();
      }
      for (let off = 0; off < padded.length; off += chunk) {
        await pb.writeFlash(m.flash_offset + off, padded.subarray(off, Math.min(off + chunk, padded.length)));
        emit("writing", Math.min(off + chunk, padded.length), padded.length);
        // Not cancellable mid-write on purpose: a half-written image must be finished or retried.
      }
      await pb.enterCmdXip();
      // Read back the whole erased range, not just the image: its blank tail must be blank too.
      const back = new Uint8Array(eraseLength);
      for (let off = 0; off < eraseLength; off += chunk) {
        const n = Math.min(chunk, eraseLength - off);
        back.set(await pb.read(m.flash_offset + off, n), off);
        emit("verifying", off + n, eraseLength);
      }
      const backHash = await sha256Hex(back.subarray(0, m.size), input.subtle);
      if (backHash === m.sha256 && back.subarray(m.size).every((b) => b === 0xff)) {
        if (wipe) {
          // Not cancellable: the firmware is good, and an erase interrupted between sectors is safe anyway.
          emit("clearing", 0, wipe.bytes, "deleting saved logs");
          try {
            await clearSavedLogs(pb, wipe, chunk, (done, total) => emit("clearing", done, total, "deleting saved logs"));
          } catch (e) {
            throw new FlashError(`the new firmware was written and verified, but deleting the saved logs failed: ${(e as Error).message}. The board is still in flash mode; flash again to retry, or flash without the delete option to keep what is left.`, "logs");
          }
        }
        emit("rebooting");
        await pb.reboot2(Reboot2.NORMAL, 500);
        emit("done", m.size, m.size);
        return { version: m.version, bytesWritten: padded.length, attempts: attempt, flashSizeBytes: flashSize, chipId: info.chip?.chipId.toString(16).padStart(16, "0"), flashSizeConfigured: configured, logBytesDeleted: wipe?.bytes ?? 0, logBundlesDeleted: wipe?.records ?? 0 };
      }
      lastError = `the flash read back differently from what was written (${describeMismatch(expected, back)})`;
      input.onLog?.(`attempt ${attempt}: ${lastError}`);
    }
    throw new FlashError(`${lastError}, twice. Try another cable or USB port; the board is still in flash mode, so it is safe to try again.`, "verify");
  } catch (e) {
    if (e instanceof FlashError) throw e;
    throw new FlashError(`lost contact with the board: ${(e as Error).message}. Unplug it, enter flash mode again and retry; an interrupted board stays recoverable.`, "device");
  }
}
