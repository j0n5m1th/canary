import assert from "node:assert/strict";
import { test } from "node:test";
import { flash, FlashError } from "../src/lib/flasher/flash_flow.ts";
import { alignUp, sha256Hex, validate, type Manifest } from "../src/lib/flasher/manifest.ts";
import { Cmd, ERASE_CHUNK, FLASH_SECTOR, Picoboot, XIP_BASE } from "../src/lib/flasher/picoboot.ts";
import { eraseRuns, scanSavedLogs } from "../src/lib/flasher/saved_logs.ts";
import { MockDevice } from "../src/lib/flasher/transport_mock.ts";

const MIB = 1024 * 1024;
const LOGS = { name: "saved-logs", offset: 4 * MIB, length: 12 * MIB };

function image(size = 10000): Uint8Array {
  const b = new Uint8Array(size);
  for (let i = 0; i < size; i++) b[i] = (i * 31 + 7) & 0xff;
  b[0] = 0x00;
  return b;
}

async function makeManifest(img: Uint8Array, over: Partial<Manifest> = {}): Promise<Manifest> {
  return {
    schema: 1, product: "display", board_target: "amoled164", version: "1.2.3", release_epoch: null,
    git_sha: "abc", build_id: null, file: "canary-1.2.3.bin", size: img.length, sha256: await sha256Hex(img), flash_offset: 0,
    preserve: [{ name: "license", offset: 4 * MIB - 4096, length: 4096 }], erasable: [LOGS],
    min_flash_bytes: 4 * MIB, uf2_family: "RP2350_ARM_S", ...over,
  };
}

/** A 16 MiB board holding old firmware, a license, and three saved bundles (a header sector, then payload). */
function boardWithLogs(opts: ConstructorParameters<typeof MockDevice>[0] = {}) {
  const dev = new MockDevice({ flashBytes: 16 * MIB, ...opts });
  dev.flash.set(image(6000).map((b) => b ^ 0x55), 0);
  dev.flash.fill(0xa5, 4 * MIB - 4096, 4 * MIB);
  const used: number[] = [];
  let sector = 0;
  for (const payloadSectors of [3, 5, 2]) {
    for (let i = 0; i <= payloadSectors; i++) {
      const off = 4 * MIB + (sector + i) * FLASH_SECTOR;
      dev.flash.fill(i === 0 ? 0x11 : 0x22, off, off + FLASH_SECTOR - 7);
      if (i === 0) dev.flash.set([0x4c, 0x4c, 0x4f, 0x47], off);
      used.push(off);
    }
    sector += payloadSectors + 2; // a blank sector between bundles, as after an eviction
  }
  return { dev, used };
}

const regionBlank = (dev: MockDevice) => dev.flash.subarray(4 * MIB, 16 * MIB).every((b) => b === 0xff);

test("saved logs: without a callback the flasher never looks at them, let alone deletes them", async () => {
  const { dev, used } = boardWithLogs();
  const img = image();
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img });
  assert.equal(r.logBytesDeleted, 0);
  assert.ok(dev.log.filter((c) => c.id === Cmd.READ).every((c) => c.addr - XIP_BASE < 4 * MIB));
  assert.ok(used.every((o) => dev.flash[o] !== 0xff));
});

test("saved logs: not asked to delete means they are neither read nor changed", async () => {
  const { dev } = boardWithLogs();
  const before = dev.flash.slice(4 * MIB);
  const img = image();
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: false });
  assert.equal(r.logBytesDeleted, 0);
  assert.ok(dev.log.filter((c) => c.id === Cmd.READ).every((c) => c.addr - XIP_BASE < 4 * MIB), "no time is spent scanning");
  assert.deepEqual(dev.flash.slice(4 * MIB), before);
  assert.deepEqual(dev.flash.slice(0, img.length), img);
});

test("saved logs: deleted after the firmware verifies, only the used sectors, license untouched", async () => {
  const { dev, used } = boardWithLogs();
  const img = image();
  const phases: string[] = [];
  const r = await flash({
    picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img,
    onProgress: (p) => { if (!phases.includes(p.phase)) phases.push(p.phase); },
    deleteLogs: true,
  });
  assert.equal(r.logBytesDeleted, used.length * FLASH_SECTOR);
  assert.equal(r.logBundlesDeleted, 3);
  assert.ok(regionBlank(dev), "the whole log range is blank afterwards");
  assert.ok(dev.flash.subarray(4 * MIB - 4096, 4 * MIB).every((b) => b === 0xa5), "the preserved sector is untouched");
  assert.deepEqual(dev.flash.slice(0, img.length), img);
  assert.ok(dev.rebooted);
  assert.deepEqual(phases, ["checking", "preparing", "scanning", "erasing", "writing", "verifying", "clearing", "rebooting", "done"]);
  // Erases in the range are ascending, never larger than the chunk, and cover exactly the used sectors.
  const erases = dev.log.filter((c) => c.id === Cmd.FLASH_ERASE && c.addr - XIP_BASE >= 4 * MIB);
  assert.ok(erases.every((c) => c.size <= ERASE_CHUNK));
  assert.deepEqual(erases.map((c) => c.addr), [...erases.map((c) => c.addr)].sort((a, b) => a - b));
  assert.equal(erases.reduce((n, c) => n + c.size, 0), used.length * FLASH_SECTOR);
  // Header sectors go before their payload.
  assert.equal(erases[0].addr - XIP_BASE, used[0]);
  // The image's sectors were erased and written before the logs were touched.
  const firstLogErase = dev.log.indexOf(erases[0]);
  const lastWrite = dev.log.map((c) => c.id).lastIndexOf(Cmd.WRITE);
  assert.ok(lastWrite >= 0 && lastWrite < firstLogErase);
});

test("saved logs: asked to delete on a board with none, it says so and flashes normally", async () => {
  const dev = new MockDevice({ flashBytes: 16 * MIB });
  dev.flash.set(image(6000), 0);
  const img = image();
  const notes: string[] = [];
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true, onNotice: (t) => notes.push(t) });
  assert.equal(r.logBytesDeleted, 0);
  assert.deepEqual(notes, ["No saved logs were found on this board."]);
  assert.ok(dev.rebooted);
});

test("saved logs: a chip smaller than the bootrom believes is detected; nothing is erased or flashed", async () => {
  // A 4 MiB chip whose bootrom reports the 16 MiB default: the "log range" is a mirror of the firmware.
  const dev = new MockDevice({ flashBytes: 4 * MIB, otpFlashDevinfo: false, wrap: true });
  const old = image(6000).map((b) => b ^ 0x55);
  dev.flash.set(old, 0);
  const img = image();
  const lines: string[] = [];
  await assert.rejects(
    flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true, onLog: (l) => lines.push(l) }),
    (e: FlashError) => e.kind === "refused" && /wraps around at 4 MiB/.test(e.message) && /Nothing was changed/.test(e.message));
  assert.ok(lines.some((l) => /wraps around at 4 MiB/.test(l)), lines.join(", "));
  assert.ok(!dev.log.some((c) => c.id === Cmd.FLASH_ERASE || c.id === Cmd.WRITE), "the board was not modified");
  assert.deepEqual(dev.flash.slice(0, old.length), old);
  // The same board still flashes when deleting is not requested.
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img });
  assert.equal(r.logBytesDeleted, 0);
  assert.deepEqual(dev.flash.slice(0, img.length), img);
});

test("saved logs: refused, before anything changes, when the board has less flash than the range or no firmware to compare against", async () => {
  const img = image();
  const small = new MockDevice({ flashBytes: 8 * MIB });
  small.flash.set(image(6000), 0);
  await assert.rejects(flash({ picoboot: new Picoboot(small), manifest: await makeManifest(img), image: img, deleteLogs: true }),
    (e: FlashError) => e.kind === "refused" && /less than the 16 MiB/.test(e.message));
  assert.ok(!small.log.some((c) => c.id === Cmd.FLASH_ERASE));

  const { dev } = boardWithLogs();
  dev.flash.fill(0xff, 0, 4 * MIB - 4096); // a blank board cannot be compared
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true }),
    (e: FlashError) => e.kind === "refused" && /no firmware at the start/.test(e.message));
  assert.ok(!dev.log.some((c) => c.id === Cmd.FLASH_ERASE));
});

test("saved logs: a release that does not declare the range refuses a delete request", async () => {
  const dev = new MockDevice({ flashBytes: 16 * MIB });
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img, { erasable: undefined }), image: img, deleteLogs: true }),
    (e: FlashError) => e.kind === "refused");
  assert.ok(!dev.log.some((c) => c.id === Cmd.FLASH_ERASE));
});

test("saved logs: a freshly connected board whose XIP only works after an exit is still scanned", async () => {
  const { dev, used } = boardWithLogs({ coldXip: true });
  const img = image();
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true });
  assert.equal(r.logBytesDeleted, used.length * FLASH_SECTOR, "reads were zeros until the scan exited XIP first");
  assert.ok(regionBlank(dev));
});

test("saved logs: a board whose flash reads as zeros cannot be scanned, and says why", async () => {
  const { dev } = boardWithLogs({ xipBroken: true });
  const r = await scanSavedLogs(new Picoboot(dev), { region: LOGS, flashSize: 16 * MIB, imageOffset: 0, probeStep: 4 * MIB, chunk: 4096 });
  assert.equal(r.ok, false);
  assert.match((r as { reason: string }).reason, /zeros/);
});

test("saved logs: a failed delete is reported as such, the firmware stays flashed, and the board does not reboot", async () => {
  const { dev } = boardWithLogs({ failEraseFrom: 4 * MIB });
  const img = image();
  await assert.rejects(
    flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true }),
    (e: FlashError) => e.kind === "logs" && /firmware was written and verified/.test(e.message));
  assert.deepEqual(dev.flash.slice(0, img.length), img);
  assert.equal(dev.rebooted, false);
});

test("saved logs: when the firmware write fails to verify, the logs are not touched", async () => {
  const { dev, used } = boardWithLogs();
  dev.badReadFrom = 100;
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, deleteLogs: true }), (e: FlashError) => e.kind === "verify");
  assert.ok(used.every((o) => dev.flash[o] !== 0xff));
  assert.equal(dev.rebooted, false);
});

test("saved logs: a range that overlaps the image or a preserved region is refused before the device is touched", async () => {
  const img = image();
  for (const bad of [{ ...LOGS, offset: 0 }, { ...LOGS, offset: 4 * MIB - 8192 }]) {
    const dev = new MockDevice({ flashBytes: 16 * MIB });
    await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img, { erasable: [bad] }), image: img }), (e: FlashError) => e.kind === "refused");
    assert.equal(dev.log.length, 0);
  }
});

test("saved logs: erase runs merge neighbors up to the chunk size and keep gaps", () => {
  const s = FLASH_SECTOR;
  assert.deepEqual(eraseRuns([0, s, 2 * s, 5 * s]), [{ offset: 0, length: 3 * s }, { offset: 5 * s, length: s }]);
  const many = Array.from({ length: 40 }, (_, i) => i * s);
  const runs = eraseRuns(many);
  assert.ok(runs.every((r) => r.length <= ERASE_CHUNK));
  assert.equal(runs.reduce((n, r) => n + r.length, 0), 40 * s);
  assert.deepEqual(eraseRuns([]), []);
});

test("manifest: the erasable list is validated", async () => {
  const img = image();
  const good = await makeManifest(img);
  assert.equal(validate(good).erasable?.[0].name, "saved-logs");
  validate({ ...good, erasable: undefined });
  assert.throws(() => validate({ ...good, erasable: [{ ...LOGS, offset: 100 }] }), /aligned/);
  assert.throws(() => validate({ ...good, erasable: [{ ...LOGS, offset: 0 }] }), /overlaps the image/);
  assert.throws(() => validate({ ...good, erasable: [{ ...LOGS, offset: 4 * MIB - 4096 }] }), /preserved/);
  assert.throws(() => validate({ ...good, erasable: [LOGS, LOGS] }), /name/);
  assert.throws(() => validate({ ...good, erasable: [{ ...LOGS, name: "../x" }] }), /name/);
  assert.throws(() => validate({ ...good, erasable: [{ ...LOGS, length: 0 }] }), /entry/);
  assert.throws(() => validate({ ...good, erasable: "all" }), /list/);
});
