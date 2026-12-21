import assert from "node:assert/strict";
import { generateKeyPairSync, sign } from "node:crypto";
import { test } from "node:test";
import { flash, FlashError, overlapsPreserved } from "../src/lib/flasher/flash_flow.ts";
import { alignUp, loadManifest, sha256Hex, validate, type Manifest } from "../src/lib/flasher/manifest.ts";
import { Cmd, encodeCommand, flashSizeFromDevInfo, Picoboot, SysInfo, XIP_BASE } from "../src/lib/flasher/picoboot.ts";
import { MockDevice } from "../src/lib/flasher/transport_mock.ts";

const MIB = 1024 * 1024;

async function makeManifest(image: Uint8Array, over: Partial<Manifest> = {}): Promise<Manifest> {
  return {
    schema: 1, product: "display", board_target: "amoled164", version: "1.2.3", release_epoch: null,
    git_sha: "abc", build_id: null, file: "canary-1.2.3.bin", size: image.length,
    sha256: await sha256Hex(image), flash_offset: 0,
    preserve: [{ name: "license", offset: 4 * MIB - 4096, length: 4096 }],
    min_flash_bytes: 4 * MIB, uf2_family: "RP2350_ARM_S", ...over,
  };
}

function image(size = 10000): Uint8Array {
  const b = new Uint8Array(size);
  for (let i = 0; i < size; i++) b[i] = (i * 31 + 7) & 0xff;
  b[0] = 0x00; // not all-0xFF: a skipped write must show up
  return b;
}

test("command encoding matches the datasheet layout (golden bytes)", () => {
  const erase = encodeCommand(5, Cmd.FLASH_ERASE, 8, 0, [XIP_BASE, 0x2000]);
  assert.equal(Buffer.from(erase).toString("hex"),
    "0bd11f43" + "05000000" + "03" + "08" + "0000" + "00000000" + "00000010" + "00200000" + "0".repeat(16));
  const read = encodeCommand(1, Cmd.READ, 8, 256, [XIP_BASE + 0x100, 256]);
  assert.equal(Buffer.from(read).toString("hex").slice(0, 32), "0bd11f43" + "01000000" + "84" + "08" + "0000" + "00010000");
  const excl = encodeCommand(2, Cmd.EXCLUSIVE_ACCESS, 1, 0, [], [1]);
  assert.equal(excl[16], 1);
  const reboot = encodeCommand(3, Cmd.REBOOT2, 16, 0, [0, 500, 0, 0]);
  assert.equal(new DataView(reboot.buffer).getUint32(20, true), 500);
  assert.equal(reboot.length, 32);
});

test("GET_INFO encodes picoboot_get_info_cmd: type at 16, flag mask at 20, size 16", async () => {
  const dev = new MockDevice();
  await new Picoboot(dev).info(0x9);
  const c = dev.log.find((l) => l.id === Cmd.GET_INFO)!.bytes;
  assert.equal(c[9], 16);
  assert.equal(c[16], 1);
  assert.equal(new DataView(c.buffer, c.byteOffset).getUint32(20, true), 0x9);
});

/** A device that answers GET_INFO with exactly these words, zero-padded to 64 bytes as the real bootrom does. */
function infoReplyDevice(words: number[]): MockDevice {
  return new MockDevice({ infoReply: [...words, ...new Array(Math.max(0, 16 - words.length)).fill(0)] });
}

// Replies captured from a real RP2350 A2 in BOOTSEL (QFN60, flash devinfo 0x0c00 = the 16 MiB default):
// word 0 = words that follow, word 1 = flags answered, then the items in flag order.
const LO = 0xab886025, HI = 0xd4d4aacf;
const REAL_CHIP_ID = 0xd4d4aacfab886025n;

test("GET_INFO: real-board replies decode (flash size is the LAST word, not the chip ID's high word)", async () => {
  const both = await new Picoboot(infoReplyDevice([5, 0x9, 0, LO, HI, 0xc00])).info();
  assert.equal(both.flashSizeBytes, 16 * MIB, "the old parse read the chip ID's high word (0xd4d4aacf) as the size");
  assert.deepEqual(both.chip, { packageSel: 0, chipId: REAL_CHIP_ID });
  assert.equal(both.supported, 0x9);
  const chipOnly = await new Picoboot(infoReplyDevice([4, 0x1, 0, LO, HI])).info(SysInfo.CHIP_INFO);
  assert.deepEqual(chipOnly.chip, { packageSel: 0, chipId: REAL_CHIP_ID });
  assert.equal(chipOnly.flashSizeBytes, undefined);
  const flashOnly = await new Picoboot(infoReplyDevice([2, 0x8, 0xc00])).info(SysInfo.FLASH_DEV_INFO);
  assert.equal(flashOnly.flashSizeBytes, 16 * MIB);
  assert.equal(flashOnly.chip, undefined);
  // CRITICAL and CPU_INFO words sit between the chip ID and the flash word and are skipped by size.
  const all = await new Picoboot(infoReplyDevice([7, 0xf, 0, LO, HI, 0, 0, 0xc00])).info(0xf);
  assert.equal(all.flashSizeBytes, 16 * MIB);
});

test("GET_INFO: an item the bootrom did not answer is undefined, never a neighboring word", async () => {
  const r = await new Picoboot(new MockDevice({ infoSupported: SysInfo.CHIP_INFO })).info();
  assert.equal(r.supported, SysInfo.CHIP_INFO);
  assert.equal(r.chip?.chipId, REAL_CHIP_ID);
  assert.equal(r.flashSizeBytes, undefined);
});

test("GET_INFO: a truncated or empty reply is an error", async () => {
  await assert.rejects(new Picoboot(new MockDevice({ infoReply: [5, 0x9, 0, LO] })).info(), /truncated/);
  await assert.rejects(new Picoboot(infoReplyDevice([2, 0x9, 0])).info(), /truncated|short/);
  await assert.rejects(new Picoboot(new MockDevice({ infoReply: [] })).info(), /too short/);
  await assert.rejects(new Picoboot(new MockDevice()).info(0x10), /no known reply layout/);
});

test("OTP: the flash size is configured only when BOOT_FLAGS0.FLASH_DEVINFO_ENABLE is set", async () => {
  assert.equal(await new Picoboot(new MockDevice()).flashSizeIsConfigured(), true);
  assert.equal(await new Picoboot(new MockDevice({ otpFlashDevinfo: false })).flashSizeIsConfigured(), false);
  assert.equal(await new Picoboot(new MockDevice({ otpUnreadable: true })).flashSizeIsConfigured(), undefined);
});

test("flash size decoding", () => {
  assert.equal(flashSizeFromDevInfo(10 << 8), 4 * MIB);
  assert.equal(flashSizeFromDevInfo(0), 0);
});

test("picoboot: info, erase, write, read round-trip on the simulated device", async () => {
  const dev = new MockDevice();
  const pb = new Picoboot(dev);
  await pb.claim();
  await pb.exclusive(1);
  assert.equal(dev.exclusive, 1);
  const info = await pb.info();
  assert.equal(info.flashSizeBytes, 4 * MIB);
  assert.equal(info.chip?.chipId, REAL_CHIP_ID);
  const data = image(512);
  await pb.exitXip();
  await pb.eraseFlash(0, 4096);
  await pb.writeFlash(0, data);
  assert.ok((await pb.read(0, 512)).every((b) => b === 0), "without ENTER_CMD_XIP the chip returns zeros");
  await pb.enterCmdXip();
  assert.deepEqual(await pb.read(0, 512), data);
  await assert.rejects(pb.eraseFlash(100, 4096), /aligned/);
  await assert.rejects(pb.writeFlash(0, new Uint8Array(100)), /aligned/);
});

test("the bootrom's own refusal surfaces as an error", async () => {
  const pb = new Picoboot(new MockDevice({ flashBytes: MIB }));
  await assert.rejects(pb.read(2 * MIB, 256), /invalid address/);
});

test("flash: happy path writes, verifies, reboots; erases only the image's sectors", async () => {
  const dev = new MockDevice();
  const img = image();
  const m = await makeManifest(img);
  const phases: string[] = [];
  const r = await flash({ picoboot: new Picoboot(dev), manifest: m, image: img, onProgress: (p) => { if (!phases.includes(p.phase)) phases.push(p.phase); } });
  assert.equal(r.attempts, 1);
  assert.deepEqual(phases, ["checking", "preparing", "erasing", "writing", "verifying", "rebooting", "done"]);
  assert.deepEqual(dev.flash.slice(0, img.length), img);
  assert.ok(dev.rebooted);
  const end = alignUp(img.length, 4096);
  assert.ok(dev.flash.slice(end).every((b) => b === 0xff), "nothing beyond the image's last sector is touched");
  for (const c of dev.log.filter((c) => c.id === Cmd.FLASH_ERASE)) assert.ok(c.addr - XIP_BASE + c.size <= end);
});

test("flash: preserved region survives byte for byte", async () => {
  const dev = new MockDevice();
  const lic = 4 * MIB - 4096;
  dev.flash.fill(0xa5, lic);
  const img = image(300000);
  await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img });
  assert.ok(dev.flash.slice(lic).every((b) => b === 0xa5));
});

test("flash: one corrupted write is caught by read-back and retried", async () => {
  const dev = new MockDevice();
  dev.corruptWriteAt = 5000;
  const img = image();
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img });
  assert.equal(r.attempts, 2);
  assert.deepEqual(dev.flash.slice(0, img.length), img);
});

test("flash: persistent mismatch fails clearly and does NOT reboot into a bad image", async () => {
  const dev = new MockDevice();
  dev.badReadFrom = 100;
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img }),
    (e: FlashError) => e.kind === "verify" && /cable/.test(e.message));
  assert.equal(dev.rebooted, false);
});

test("flash: a verify mismatch says where the first differing byte is", async () => {
  const dev = new MockDevice();
  dev.badReadFrom = 4100;
  const img = image();
  const lines: string[] = [];
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, onLog: (l) => lines.push(l) }),
    (e: FlashError) => /first at offset 0x1004/.test(e.message));
  assert.equal(lines.length, 2);
});

test("flash: unplug mid-write is reported as a device error", async () => {
  const dev = new MockDevice();
  dev.unplugOnWrite = 2;
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img }),
    (e: FlashError) => e.kind === "device" && /recoverable/.test(e.message));
  assert.equal(dev.rebooted, false);
});

test("flash: a download that differs from the signed hash never reaches the device", async () => {
  const dev = new MockDevice();
  const img = image();
  const m = await makeManifest(img);
  const tampered = img.slice(); tampered[10] ^= 1;
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: m, image: tampered }), (e: FlashError) => e.kind === "refused");
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: m, image: img.slice(1) }), (e: FlashError) => e.kind === "refused");
  assert.equal(dev.log.length, 0);
});

test("flash: a board with too little flash is refused before erasing", async () => {
  const dev = new MockDevice({ flashBytes: 2 * MIB });
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img }), (e: FlashError) => e.kind === "refused");
  assert.ok(!dev.log.some((c) => c.id === Cmd.FLASH_ERASE));
});

test("flash: a board that does not report its flash size is refused", async () => {
  const dev = new MockDevice({ infoSupported: SysInfo.CHIP_INFO });
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img }),
    (e: FlashError) => e.kind === "refused" && /did not report/.test(e.message));
  assert.ok(!dev.log.some((c) => c.id === Cmd.FLASH_ERASE));
});

test("flash: a default (unconfigured) flash size is flagged, not silently trusted", async () => {
  const img = image();
  const lines: string[] = [];
  const configured = await flash({ picoboot: new Picoboot(new MockDevice()), manifest: await makeManifest(img), image: img, onLog: (l) => lines.push(l) });
  assert.equal(configured.flashSizeConfigured, true);
  assert.equal(lines.length, 0);
  // A 2 MiB chip whose bootrom reports the 16 MiB default passes the size check; the log says why that proves nothing.
  const dev = new MockDevice({ flashBytes: 2 * MIB, otpFlashDevinfo: false });
  const r = await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img, { preserve: [] }), image: img, onLog: (l) => lines.push(l) });
  assert.equal(r.flashSizeConfigured, false);
  assert.match(lines[0], /not a measurement/);
});

test("flash: erase commands are small and together cover exactly the image's sectors", async () => {
  const dev = new MockDevice();
  const img = image(300000);
  await flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img });
  const erases = dev.log.filter((c) => c.id === Cmd.FLASH_ERASE);
  assert.ok(erases.length > 1);
  assert.ok(erases.every((c) => c.size <= 64 * 1024));
  assert.equal(erases.reduce((n, c) => n + c.size, 0), alignUp(img.length, 4096));
});

test("flash: stale data left in the last erased sector past the image fails the verify", async () => {
  const dev = new MockDevice();
  dev.badReadFrom = 10100; // inside the last sector, past the 10000-byte image
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img }),
    (e: FlashError) => e.kind === "verify" && /first at offset 0x2774/.test(e.message));
  assert.equal(dev.rebooted, false);
});

test("flash: an image that would reach a preserved region is refused", async () => {
  const img = image();
  const m = await makeManifest(img, { preserve: [{ name: "license", offset: 4096, length: 4096 }] });
  assert.equal(overlapsPreserved(m, 0, 12288), "license");
  const dev = new MockDevice();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: m, image: img }), (e: FlashError) => e.kind === "refused");
  assert.equal(dev.log.length, 0);
});

test("flash: canceling before the erase stops cleanly", async () => {
  const dev = new MockDevice();
  const ac = new AbortController(); ac.abort();
  const img = image();
  await assert.rejects(flash({ picoboot: new Picoboot(dev), manifest: await makeManifest(img), image: img, signal: ac.signal }), (e: FlashError) => e.kind === "aborted");
});

test("manifest: signature accepted, tampering and wrong key rejected", async () => {
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const pub = new Uint8Array(publicKey.export({ format: "der", type: "spki" }).subarray(-32));
  const m = await makeManifest(image());
  const bytes = new TextEncoder().encode(JSON.stringify(m));
  const sig = new Uint8Array(sign(null, bytes, privateKey));
  assert.equal((await loadManifest(bytes, sig, pub)).version, "1.2.3");

  const tampered = bytes.slice(); tampered[20] ^= 1;
  await assert.rejects(loadManifest(tampered, sig, pub), /signature/);
  const other = generateKeyPairSync("ed25519").publicKey.export({ format: "der", type: "spki" }).subarray(-32);
  await assert.rejects(loadManifest(bytes, sig, new Uint8Array(other)), /signature/);
  await assert.rejects(loadManifest(bytes, sig.slice(1), pub), /signature/);
});

test("manifest: a release older than the page's minimum epoch is refused", async () => {
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const pub = new Uint8Array(publicKey.export({ format: "der", type: "spki" }).subarray(-32));
  const load = async (epoch: number | null, min?: number) => {
    const bytes = new TextEncoder().encode(JSON.stringify(await makeManifest(image(), { release_epoch: epoch })));
    return loadManifest(bytes, new Uint8Array(sign(null, bytes, privateKey)), pub, undefined, min);
  };
  assert.equal((await load(5)).release_epoch, 5);
  assert.equal((await load(5, 5)).release_epoch, 5);
  assert.equal((await load(null)).release_epoch, null);
  await assert.rejects(load(4, 5), /older than the minimum/);
  await assert.rejects(load(null, 5), /older than the minimum/);
});

test("manifest: validation rejects the wrong board and inconsistent layouts", async () => {
  const good = await makeManifest(image());
  validate(good);
  assert.throws(() => validate({ ...good, board_target: "lcd147" }), /AMOLED164/);
  assert.throws(() => validate({ ...good, file: "../evil.bin" }), /file name/);
  assert.throws(() => validate({ ...good, flash_offset: 4096 }), /flash_offset/);
  assert.throws(() => validate({ ...good, size: 4 * MIB }), /reaches the preserved/);
  assert.throws(() => validate({ ...good, sha256: "xyz" }), /sha256/);
});
