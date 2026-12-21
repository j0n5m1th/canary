// Release manifest: signature check first, parse and validate second, so nothing in an
// unsigned manifest is ever interpreted.

export interface Preserve { name: string; offset: number; length: number; }
/** A flash range the release says the flasher may erase on request (never as part of a normal flash). */
export interface Erasable { name: string; offset: number; length: number; }
export interface Manifest {
  schema: 1;
  product: string;
  board_target: "amoled164";
  version: string;
  release_epoch: number | null;
  git_sha: string;
  build_id: string | null;
  file: string;
  size: number;
  sha256: string;
  flash_offset: 0;
  preserve: Preserve[];
  /** Optional: ranges that may be erased on the user's request, e.g. "saved-logs". */
  erasable?: Erasable[];
  min_flash_bytes: number;
  uf2_family: string;
}

export class ManifestError extends Error {
  constructor(message: string) { super(message); this.name = "ManifestError"; }
}

const hex = (bytes: Uint8Array) => [...bytes].map((b) => b.toString(16).padStart(2, "0")).join("");
export function fromHex(s: string): Uint8Array {
  if (!/^([0-9a-f]{2})+$/i.test(s)) throw new ManifestError("not a hex string");
  return Uint8Array.from(s.match(/../g)!.map((h) => parseInt(h, 16)));
}

export async function sha256Hex(data: Uint8Array, subtle: SubtleCrypto = globalThis.crypto.subtle): Promise<string> {
  return hex(new Uint8Array(await subtle.digest("SHA-256", data as BufferSource)));
}

export async function verifySignature(manifestBytes: Uint8Array, signature: Uint8Array, publicKey: Uint8Array, subtle: SubtleCrypto = globalThis.crypto.subtle): Promise<boolean> {
  if (publicKey.length !== 32) throw new ManifestError("the pinned release key is not a 32-byte Ed25519 key");
  if (signature.length !== 64) return false;
  const key = await subtle.importKey("raw", publicKey as BufferSource, { name: "Ed25519" }, false, ["verify"]);
  return subtle.verify({ name: "Ed25519" }, key, signature as BufferSource, manifestBytes as BufferSource);
}

const isInt = (n: unknown): n is number => typeof n === "number" && Number.isSafeInteger(n) && n >= 0;

/** Validates a parsed manifest's shape and internal consistency. Throws ManifestError. */
export function validate(m: any): Manifest {
  const bad = (why: string): never => { throw new ManifestError(`invalid manifest: ${why}`); };
  if (typeof m !== "object" || m === null) bad("not an object");
  if (m.schema !== 1) bad(`unsupported schema ${m.schema}`);
  if (m.product !== "display") bad("wrong product");
  if (m.board_target !== "amoled164") bad(`this flasher only handles the AMOLED164 board, not "${m.board_target}"`);
  if (typeof m.version !== "string" || !/^[0-9A-Za-z.+-]{1,32}$/.test(m.version)) bad("bad version");
  if (typeof m.file !== "string" || !/^[A-Za-z0-9._-]{1,80}\.bin$/.test(m.file)) bad("bad file name");
  if (!isInt(m.size) || m.size === 0) bad("bad size");
  if (typeof m.sha256 !== "string" || !/^[0-9a-f]{64}$/.test(m.sha256)) bad("bad sha256");
  if (m.flash_offset !== 0) bad("flash_offset must be 0");
  if (!isInt(m.min_flash_bytes) || m.min_flash_bytes % 4096) bad("bad min_flash_bytes");
  if (m.uf2_family !== "RP2350_ARM_S") bad("wrong chip family");
  if (!Array.isArray(m.preserve)) bad("preserve missing");
  for (const p of m.preserve) {
    if (typeof p?.name !== "string" || !isInt(p.offset) || !isInt(p.length) || p.length === 0) bad("bad preserve entry");
    if (p.offset % 4096 || p.length % 4096) bad(`preserve "${p.name}" is not sector aligned`);
    if (p.offset + p.length > m.min_flash_bytes) bad(`preserve "${p.name}" lies outside the flash`);
    if (alignUp(m.size, 4096) > p.offset) bad(`the image reaches the preserved "${p.name}" region`);
  }
  if (m.erasable !== undefined) {
    if (!Array.isArray(m.erasable) || m.erasable.length > 8) bad("erasable must be a short list");
    const seen = new Set<string>();
    for (const e of m.erasable) {
      if (typeof e?.name !== "string" || !/^[a-z-]{1,32}$/.test(e.name) || seen.has(e.name)) bad("bad erasable name");
      seen.add(e.name);
      if (!isInt(e.offset) || !isInt(e.length) || e.length === 0) bad("bad erasable entry");
      if (e.offset % 4096 || e.length % 4096) bad(`erasable "${e.name}" is not sector aligned`);
      if (e.offset < alignUp(m.size, 4096)) bad(`erasable "${e.name}" overlaps the image`);
      for (const p of m.preserve) {
        if (e.offset < p.offset + p.length && p.offset < e.offset + e.length) bad(`erasable "${e.name}" overlaps the preserved "${p.name}" region`);
      }
    }
  }
  return m as Manifest;
}

export const alignUp = (n: number, a: number) => Math.ceil(n / a) * a;

/**
 * Checks the signature, then parses and validates. Throws on any failure. When `minReleaseEpoch` is
 * given (release-config.json), a signed manifest older than it is refused, so an old signed release
 * cannot be replayed from a stale mirror or cache.
 */
export async function loadManifest(manifestBytes: Uint8Array, signature: Uint8Array, publicKey: Uint8Array, subtle?: SubtleCrypto, minReleaseEpoch?: number): Promise<Manifest> {
  if (!(await verifySignature(manifestBytes, signature, publicKey, subtle))) {
    throw new ManifestError("the manifest signature does not match the release key; refusing to flash");
  }
  let parsed: unknown;
  try { parsed = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(manifestBytes)); }
  catch { throw new ManifestError("invalid manifest: not JSON"); }
  const m = validate(parsed);
  if (minReleaseEpoch !== undefined && (m.release_epoch === null || m.release_epoch < minReleaseEpoch)) {
    throw new ManifestError(`this release (epoch ${m.release_epoch ?? "unknown"}) is older than the minimum this page accepts (${minReleaseEpoch}); refusing to flash`);
  }
  return m;
}
