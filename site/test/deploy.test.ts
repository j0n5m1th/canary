import assert from "node:assert/strict";
import { createHash, generateKeyPairSync, sign } from "node:crypto";
import { mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { verifyRelease } from "../tools/verify-release.ts";

const MIB = 1024 * 1024;
const publicDir = fileURLToPath(new URL("../public/", import.meta.url));

function stage(opts: { key?: string; tamperImage?: boolean; otherSigner?: boolean } = {}) {
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const signer = opts.otherSigner ? generateKeyPairSync("ed25519").privateKey : privateKey;
  const raw = publicKey.export({ format: "der", type: "spki" }).subarray(-32).toString("hex");
  const dir = mkdtempSync(join(tmpdir(), "canary-rel-"));
  const image = Buffer.alloc(8192, 0x5a);
  const manifest = Buffer.from(JSON.stringify({
    schema: 1, product: "display", board_target: "amoled164", version: "9.9.9", release_epoch: null,
    git_sha: "abc", build_id: null, file: "canary-9.9.9.bin", size: image.length,
    sha256: createHash("sha256").update(image).digest("hex"), flash_offset: 0,
    preserve: [{ name: "license", offset: 4 * MIB - 4096, length: 4096 }],
    min_flash_bytes: 4 * MIB, uf2_family: "RP2350_ARM_S",
  }));
  writeFileSync(join(dir, "manifest.json"), manifest);
  writeFileSync(join(dir, "manifest.sig"), sign(null, manifest, signer));
  if (opts.tamperImage) image[0] ^= 1;
  writeFileSync(join(dir, "canary-9.9.9.bin"), image);
  const config = join(dir, "config.json");
  writeFileSync(config, JSON.stringify({ publicKey: opts.key ?? raw, releaseBase: "releases/latest/" }));
  return { dir, config };
}

test("verify-release: a correctly signed release passes", async () => {
  const { dir, config } = stage();
  assert.equal((await verifyRelease(dir, config)).version, "9.9.9");
});

test("verify-release: empty key, wrong key, tampered image all fail", async () => {
  let s = stage({ key: "" });
  await assert.rejects(verifyRelease(s.dir, s.config), /publicKey is empty/);
  s = stage({ otherSigner: true });
  await assert.rejects(verifyRelease(s.dir, s.config), /signature/);
  s = stage({ tamperImage: true });
  await assert.rejects(verifyRelease(s.dir, s.config), /SHA-256/);
});

test("site: the checked-in release config is sub-path safe", () => {
  const config = JSON.parse(readFileSync(join(publicDir, "release-config.json"), "utf8"));
  assert.match(config.releaseBase, /^[A-Za-z0-9._-]+(\/[A-Za-z0-9._-]+)*\/$/, "releaseBase must be relative");
});
