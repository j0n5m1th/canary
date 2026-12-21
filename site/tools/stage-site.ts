// Stages the site for a hand deploy: builds the page, verifies a signed release directory
// (the output of `python scripts/release.py build`) and copies it into <out>/releases/latest/ and
// <out>/releases/<version>/. Usage: npm run stage-site -- <release-dir> [--out dist]
// Refuses (exit 1, with the reason) on anything that does not verify. No network, no wrangler.
import { execFileSync } from "node:child_process";
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { fromHex, sha256Hex, verifySignature, type Manifest } from "../src/lib/flasher/manifest.ts";
import { verifyRelease } from "./verify-release.ts";

const siteRoot = fileURLToPath(new URL("..", import.meta.url));
const defaultConfig = join(siteRoot, "public", "release-config.json");

// The three files the page loads from a release directory.
export function releaseFiles(manifest: Manifest): string[] {
  return ["manifest.json", "manifest.sig", manifest.file];
}

// The Systemcore package (scripts/build-ipk.py) is built by its own job and is not in the signed manifest. It is optional
// here, but when <release-dir>/canary_<version>.ipk exists it must come with its .sha256 (sha256sum format) and
// .sha256.sig (the release key's Ed25519 signature over the .sha256 file), and both are checked before anything is staged.
// The three files keep their names; the page builder offers them through builder/systemcore-package.json.
export const ipkSourceName = (version: string) => `canary_${version}.ipk`;

export interface StagedIpk { name: string; sha256: string; files: string[] }

// Checks the package against its checksum and the checksum against its signature; undefined when there is no package.
export async function verifyIpk(dir: string, version: string, configPath: string = defaultConfig): Promise<StagedIpk | undefined> {
  const name = ipkSourceName(version);
  const path = join(dir, name);
  if (!existsSync(path)) return undefined;
  const bytes = new Uint8Array(readFileSync(path));
  if (Buffer.from(bytes.subarray(0, 8)).toString("latin1") !== "!<arch>\n") throw new Error(`${name} is not an ar archive (an IPK)`);
  for (const f of [`${name}.sha256`, `${name}.sha256.sig`]) {
    if (!existsSync(join(dir, f))) throw new Error(`${f} is missing: the Systemcore package is only published with its checksum and signature`);
  }
  const sums = new Uint8Array(readFileSync(join(dir, `${name}.sha256`)));
  const m = /^([0-9a-f]{64})  ([^\s]+)\r?\n$/i.exec(Buffer.from(sums).toString("utf8"));
  if (!m || m[2] !== name) throw new Error(`${name}.sha256 is not "<sha256>  ${name}"`);
  const sha256 = await sha256Hex(bytes);
  if (m[1].toLowerCase() !== sha256) throw new Error(`${name} does not match ${name}.sha256`);
  const { publicKey } = JSON.parse(readFileSync(configPath, "utf8")) as { publicKey?: string };
  const sig = new Uint8Array(readFileSync(join(dir, `${name}.sha256.sig`)));
  if (!(await verifySignature(sums, sig, fromHex(publicKey ?? "")))) throw new Error(`${name}.sha256.sig does not verify against the release key`);
  return { name, sha256, files: [name, `${name}.sha256`, `${name}.sha256.sig`] };
}

// verifyRelease plus: the file name matches the version, and SHA256SUMS lists and matches the files.
export async function verifyReleaseDir(dir: string, configPath: string = defaultConfig): Promise<Manifest> {
  const manifest = await verifyRelease(dir, configPath);
  if (!/^[0-9A-Za-z._-]+$/.test(manifest.version)) throw new Error(`manifest version "${manifest.version}" is not usable as a folder name`);
  if (manifest.file !== `canary-${manifest.version}.bin`) {
    throw new Error(`manifest file "${manifest.file}" does not match version ${manifest.version} (expected canary-${manifest.version}.bin)`);
  }
  const sumsPath = join(dir, "SHA256SUMS");
  if (!existsSync(sumsPath)) throw new Error(`${dir}: SHA256SUMS is missing`);
  const sums = new Map<string, string>();
  for (const line of readFileSync(sumsPath, "utf8").split(/\r?\n/)) {
    if (!line.trim()) continue;
    const m = /^([0-9a-f]{64}) [ *](.+)$/i.exec(line);
    if (!m) throw new Error(`SHA256SUMS: unparseable line "${line}"`);
    sums.set(m[2], m[1].toLowerCase());
  }
  for (const name of releaseFiles(manifest)) {
    const want = sums.get(name);
    if (!want) throw new Error(`SHA256SUMS does not list ${name}`);
    const got = await sha256Hex(new Uint8Array(readFileSync(join(dir, name))));
    if (got !== want) throw new Error(`SHA256SUMS: ${name} does not match its checksum`);
  }
  return manifest;
}

// Verifies a staged site: the page files, then the release the page would load, and its versioned copy.
export async function verifyStagedSite(out: string): Promise<Manifest> {
  for (const f of ["index.html", join("flash", "index.html"), "_headers", "release-config.json"]) {
    if (!existsSync(join(out, f))) throw new Error(`${out}: ${f} is missing; run \`npm run stage-site\``);
  }
  const latest = join(out, "releases", "latest");
  if (!existsSync(join(latest, "manifest.json"))) throw new Error(`${latest}/manifest.json is missing; run \`npm run stage-site -- <release-dir>\``);
  const config = join(out, "release-config.json");
  const manifest = await verifyRelease(latest, config);
  await verifyRelease(join(out, "releases", manifest.version), config);
  return manifest;
}

function runBuild(out: string): void {
  execFileSync(process.execPath, [join(siteRoot, "build.mjs"), "--out", out, "--keep-releases", "--require-pagebuilder"], { cwd: siteRoot, stdio: "inherit" });
}

export interface StageOptions { releaseDir: string; out: string; config?: string; build?: (out: string) => void }

export async function stageSite(opts: StageOptions): Promise<Manifest> {
  const manifest = await verifyReleaseDir(opts.releaseDir, opts.config);
  const ipk = await verifyIpk(opts.releaseDir, manifest.version, opts.config);
  (opts.build ?? runBuild)(opts.out);
  for (const sub of ["latest", manifest.version]) {
    const target = join(opts.out, "releases", sub);
    rmSync(target, { recursive: true, force: true });
    mkdirSync(target, { recursive: true });
    for (const name of releaseFiles(manifest)) cpSync(join(opts.releaseDir, name), join(target, name));
    if (ipk) for (const name of ipk.files) cpSync(join(opts.releaseDir, name), join(target, name));
  }
  if (ipk) {
    mkdirSync(join(opts.out, "builder"), { recursive: true });
    writeFileSync(join(opts.out, "builder", "systemcore-package.json"), JSON.stringify({ available: true, version: manifest.version, file: ipk.name, sha256: ipk.sha256 }) + "\n");
  }
  await verifyStagedSite(opts.out);
  return manifest;
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const args = process.argv.slice(2);
  const outIndex = args.indexOf("--out");
  const out = resolve(outIndex >= 0 ? (args[outIndex + 1] ?? "") : join(siteRoot, "dist"));
  const releaseDir = args.find((a, i) => !a.startsWith("--") && (outIndex < 0 || i !== outIndex + 1));
  if (!releaseDir || (outIndex >= 0 && !args[outIndex + 1])) {
    console.error("usage: stage-site <release-dir> [--out dist]");
    process.exit(2);
  }
  stageSite({ releaseDir: resolve(releaseDir), out }).then(
    (m) => {
      console.log(`OK: staged ${m.file} (version ${m.version}) in ${out}/releases/latest and releases/${m.version}`);
      const ipk = existsSync(join(out, "releases", "latest", ipkSourceName(m.version)));
      console.log(ipk ? `Also staged the Systemcore package (${ipkSourceName(m.version)}, checksum and signature verified); the page builder offers it.` : `No ${ipkSourceName(m.version)} in the release directory: the page builder will not offer a Systemcore package.`);
      console.log(`Releases in ${out}/releases: ${readdirSync(join(out, "releases")).join(", ")}`);
      console.log('Next: npm run serve (check it), then npm run deploy (the owner\'s step; see docs/releasing.md, "Hosting the site")');
    },
    (e) => { console.error(`REFUSED: ${(e as Error).message}`); process.exit(1); });
}
