// Pre-deploy gate: checks a staged release directory (manifest.json, manifest.sig, the .bin) with the
// SAME code the page runs (src/manifest.ts), against the public key in public/release-config.json.
// Usage: npm run verify-release -- <dir> [config.json]. Exits 1 on any failure.
import { readFile } from "node:fs/promises";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { fromHex, loadManifest, sha256Hex, type Manifest } from "../src/lib/flasher/manifest.ts";

export async function verifyRelease(dir: string, configPath: string): Promise<Manifest> {
  const config = JSON.parse(await readFile(configPath, "utf8")) as { publicKey?: string; releaseBase?: string; minReleaseEpoch?: number };
  if (!/^[0-9a-f]{64}$/i.test(config.publicKey ?? "")) {
    throw new Error(`${configPath}: publicKey is empty or not 64 hex characters; the page would refuse to flash`);
  }
  if (!config.releaseBase || /^([a-z]+:|\/)/i.test(config.releaseBase) || !config.releaseBase.endsWith("/")) {
    throw new Error(`${configPath}: releaseBase must be a relative path ending in "/"`);
  }
  const manifestBytes = new Uint8Array(await readFile(join(dir, "manifest.json")));
  const sig = new Uint8Array(await readFile(join(dir, "manifest.sig")));
  const manifest = await loadManifest(manifestBytes, sig, fromHex(config.publicKey!), undefined, config.minReleaseEpoch);
  const image = new Uint8Array(await readFile(join(dir, manifest.file)));
  if (image.length !== manifest.size) throw new Error(`${manifest.file}: ${image.length} bytes, manifest says ${manifest.size}`);
  if ((await sha256Hex(image)) !== manifest.sha256) throw new Error(`${manifest.file}: SHA-256 does not match the manifest`);
  return manifest;
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const dir = process.argv[2];
  if (!dir) { console.error("usage: verify-release <dir> [config.json]"); process.exit(2); }
  const config = process.argv[3] ?? fileURLToPath(new URL("../public/release-config.json", import.meta.url));
  verifyRelease(dir, config).then(
    (m) => console.log(`OK: ${m.file} (${m.size} bytes, version ${m.version}) verifies against the release key`),
    (e) => { console.error(`FAIL: ${(e as Error).message}`); process.exit(1); });
}
