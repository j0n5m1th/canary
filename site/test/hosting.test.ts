import assert from "node:assert/strict";
import { createHash, generateKeyPairSync, sign } from "node:crypto";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { execFileSync, spawnSync } from "node:child_process";
import { after, test } from "node:test";
import { fileURLToPath } from "node:url";
import { WRANGLER_VERSION, deployGuard, wranglerArgs } from "../tools/deploy.ts";
import { stageSite } from "../tools/stage-site.ts";
import { CSP, CSP_SYSTEMCORE } from "../src/csp.mjs";

const MIB = 1024 * 1024;
const root = fileURLToPath(new URL("..", import.meta.url));
const sha = (b: Buffer | string) => createHash("sha256").update(b).digest("hex");
// Astro moves its build output (site/.astro/.prerender) into the --out directory with rename(), which fails
// across file systems (EXDEV), so the scratch directories sit next to site/.astro, not in the OS temp directory
// (a tmpfs /tmp, or a container's overlay file system, is a different one).
const scratch = join(root, ".test-tmp");
const tmp = () => {
  mkdirSync(scratch, { recursive: true });
  return mkdtempSync(join(scratch, "canary-host-"));
};
after(() => rmSync(scratch, { recursive: true, force: true }));

interface Opts { key?: string; tamperImage?: boolean; otherSigner?: boolean; sumsMismatch?: boolean; sumsMissing?: boolean; file?: string }

// A throw-away signed release (never the real key) plus a config holding its public key.
function release(opts: Opts = {}) {
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const signer = opts.otherSigner ? generateKeyPairSync("ed25519").privateKey : privateKey;
  const raw = publicKey.export({ format: "der", type: "spki" }).subarray(-32).toString("hex");
  const dir = tmp();
  const image = Buffer.alloc(8192, 0x5a);
  const file = opts.file ?? "canary-9.9.9.bin";
  const manifest = Buffer.from(JSON.stringify({
    schema: 1, product: "display", board_target: "amoled164", version: "9.9.9", release_epoch: null,
    git_sha: "abc", build_id: null, file, size: image.length, sha256: sha(image), flash_offset: 0,
    preserve: [{ name: "license", offset: 4 * MIB - 4096, length: 4096 }],
    min_flash_bytes: 4 * MIB, uf2_family: "RP2350_ARM_S",
  }));
  const sig = sign(null, manifest, signer);
  writeFileSync(join(dir, "manifest.json"), manifest);
  writeFileSync(join(dir, "manifest.sig"), sig);
  const onDisk = Buffer.from(image);
  if (opts.tamperImage) onDisk[0] ^= 1;
  writeFileSync(join(dir, file), onDisk);
  writeFileSync(join(dir, "canary-9.9.9.uf2"), "ignored");
  writeFileSync(join(dir, "RELEASE_NOTES.md"), "ignored");
  const lines = [["manifest.json", manifest], ["manifest.sig", sig], [file, image]]
    .filter(([n]) => !(opts.sumsMissing && n === file))
    .map(([n, b]) => `${opts.sumsMismatch && n === "manifest.sig" ? "0".repeat(64) : sha(b as Buffer)}  ${n}`);
  writeFileSync(join(dir, "SHA256SUMS"), lines.join("\n") + "\n");
  const config = join(tmp(), "release-config.json");
  writeFileSync(config, JSON.stringify({ publicKey: opts.key ?? raw, releaseBase: "releases/latest/" }));
  return { dir, config, signer };
}

// Stands in for build.mjs: the page files, with the throw-away config as the output's config.
function fakeBuild(config: string) {
  return (out: string) => {
    const keep = existsSync(join(out, "releases")) ? join(tmp(), "r") : undefined;
    if (keep) cpSync(join(out, "releases"), keep, { recursive: true });
    rmSync(out, { recursive: true, force: true });
    mkdirSync(out, { recursive: true });
    writeFileSync(join(out, "index.html"), "<html></html>");
    mkdirSync(join(out, "flash"));
    writeFileSync(join(out, "flash", "index.html"), "<html></html>");
    writeFileSync(join(out, "_headers"), "/*\n  X-Frame-Options: DENY\n");
    cpSync(config, join(out, "release-config.json"));
    if (keep) cpSync(keep, join(out, "releases"), { recursive: true });
  };
}

const list = (d: string) => readdirSync(d).sort();

test("stage-site: a good release stages exactly latest/ and <version>/", async () => {
  const { dir, config } = release();
  const out = join(tmp(), "dist");
  const m = await stageSite({ releaseDir: dir, out, config, build: fakeBuild(config) });
  assert.equal(m.version, "9.9.9");
  assert.deepEqual(list(join(out, "releases")), ["9.9.9", "latest"]);
  for (const sub of ["latest", "9.9.9"]) {
    assert.deepEqual(list(join(out, "releases", sub)), ["canary-9.9.9.bin", "manifest.json", "manifest.sig"]);
    for (const f of list(join(out, "releases", sub))) {
      assert.deepEqual(readFileSync(join(out, "releases", sub, f)), readFileSync(join(dir, f)));
    }
  }
});

test("stage-site: the Systemcore package is staged with its checksum and signature, only when present and valid", async () => {
  const { dir, config, signer } = release();
  const out = join(tmp(), "dist");
  await stageSite({ releaseDir: dir, out, config, build: fakeBuild(config) });
  assert.deepEqual(list(join(out, "releases", "latest")), ["canary-9.9.9.bin", "manifest.json", "manifest.sig"], "nothing extra without the package");
  assert.ok(!existsSync(join(out, "builder", "systemcore-package.json")), "the build's own {available: false} is left alone");

  const name = "canary_9.9.9.ipk";
  const ipk = Buffer.concat([Buffer.from("!<arch>\n"), Buffer.from("package")]);
  const sums = Buffer.from(`${sha(ipk)}  ${name}\n`);
  const put = (o: { ipk?: Buffer; sums?: Buffer | null; sig?: Buffer | null } = {}) => {
    writeFileSync(join(dir, name), o.ipk ?? ipk);
    for (const f of [`${name}.sha256`, `${name}.sha256.sig`]) rmSync(join(dir, f), { force: true });
    if (o.sums !== null) writeFileSync(join(dir, `${name}.sha256`), o.sums ?? sums);
    if (o.sig !== null) writeFileSync(join(dir, `${name}.sha256.sig`), o.sig ?? sign(null, sums, signer));
  };
  const stage = () => stageSite({ releaseDir: dir, out: join(tmp(), "dist"), config, build: fakeBuild(config) });

  put();
  await stageSite({ releaseDir: dir, out, config, build: fakeBuild(config) });
  for (const sub of ["latest", "9.9.9"]) {
    const d = join(out, "releases", sub);
    assert.deepEqual(readFileSync(join(d, name)), ipk);
    assert.deepEqual(readFileSync(join(d, `${name}.sha256`)), sums);
    assert.equal(readFileSync(join(d, `${name}.sha256.sig`)).length, 64);
  }
  assert.deepEqual(JSON.parse(readFileSync(join(out, "builder", "systemcore-package.json"), "utf8")), { available: true, version: "9.9.9", file: name, sha256: sha(ipk) });

  put({ ipk: Buffer.from("not an archive") });
  await assert.rejects(stage(), /not an ar archive/);
  put({ sums: null });
  await assert.rejects(stage(), /sha256 is missing/);
  put({ sig: null });
  await assert.rejects(stage(), /sig is missing/);
  put({ ipk: Buffer.concat([ipk, Buffer.from("x")]) });
  await assert.rejects(stage(), /does not match .*sha256/);
  put({ sig: sign(null, sums, generateKeyPairSync("ed25519").privateKey) });
  await assert.rejects(stage(), /does not verify against the release key/);
  put({ sums: Buffer.from(`${sha(ipk)}  other.ipk\n`) });
  await assert.rejects(stage(), /is not "<sha256>/);
});

test("stage-site: refuses every kind of bad release and stages nothing", async () => {
  const cases: Array<[string, Opts, RegExp]> = [
    ["bad signature", { otherSigner: true }, /signature/],
    ["tampered image", { tamperImage: true }, /SHA-256/],
    ["SHA256SUMS mismatch", { sumsMismatch: true }, /SHA256SUMS: manifest\.sig does not match/],
    ["missing SHA256SUMS entry", { sumsMissing: true }, /SHA256SUMS does not list canary-9.9.9.bin/],
    ["empty publicKey", { key: "" }, /publicKey is empty/],
    ["version/file mismatch", { file: "canary-1.0.0.bin" }, /does not match version 9\.9\.9/],
  ];
  for (const [name, opts, why] of cases) {
    const { dir, config } = release(opts);
    const out = join(tmp(), "dist");
    let built = false;
    await assert.rejects(stageSite({ releaseDir: dir, out, config, build: (o) => { built = true; fakeBuild(config)(o); } }), why, name);
    assert.ok(!built && !existsSync(out), `${name}: nothing may be built or staged`);
  }
  const { dir, config } = release();
  rmSync(join(dir, "SHA256SUMS"));
  await assert.rejects(stageSite({ releaseDir: dir, out: join(tmp(), "dist"), config, build: fakeBuild(config) }), /SHA256SUMS is missing/);
});

test("stage-site: other versions are untouched and stale latest files are cleared", async () => {
  const { dir, config } = release();
  const out = join(tmp(), "dist");
  const build = fakeBuild(config);
  build(out);
  mkdirSync(join(out, "releases", "0.0.1"), { recursive: true });
  writeFileSync(join(out, "releases", "0.0.1", "canary-0.0.1.bin"), "old");
  mkdirSync(join(out, "releases", "latest"), { recursive: true });
  writeFileSync(join(out, "releases", "latest", "canary-0.0.1.bin"), "stale");
  await stageSite({ releaseDir: dir, out, config, build });
  assert.equal(readFileSync(join(out, "releases", "0.0.1", "canary-0.0.1.bin"), "utf8"), "old");
  assert.deepEqual(list(join(out, "releases", "latest")), ["canary-9.9.9.bin", "manifest.json", "manifest.sig"]);
});

test("deploy: the guard refuses without a staged, verifying tree and wrangler is pinned", async () => {
  const empty = tmp();
  await assert.rejects(deployGuard(empty), /missing/);
  const { dir, config } = release();
  const out = join(tmp(), "dist");
  await stageSite({ releaseDir: dir, out, config, build: fakeBuild(config) });
  await deployGuard(out);
  writeFileSync(join(out, "releases", "latest", "canary-9.9.9.bin"), "tampered");
  await assert.rejects(deployGuard(out), /bytes|SHA-256/);
  assert.deepEqual(wranglerArgs(["--dry-run"]), ["--yes", "wrangler@4.141.0", "deploy", "--dry-run"]);
  const pkg = JSON.parse(readFileSync(join(root, "package.json"), "utf8"));
  assert.equal(WRANGLER_VERSION, "4.141.0");
  assert.ok(!JSON.stringify({ ...pkg.dependencies, ...pkg.devDependencies }).includes("wrangler"), "wrangler is not a dependency");
});

// ---- _headers ----

interface Rule { pattern: string; headers: Array<[string, string]> }

function parseHeaders(text: string): Rule[] {
  const rules: Rule[] = [];
  for (const line of text.split("\n")) {
    if (!line.trim() || line.startsWith("#")) continue;
    if (/^\s/.test(line)) {
      const m = /^\s+(!?\s*[A-Za-z][A-Za-z0-9-]*)(?::\s*(.*))?$/.exec(line);
      assert.ok(m && rules.length, `unparseable header line: ${line}`);
      rules[rules.length - 1].headers.push([m[1].toLowerCase().replace(/^!\s*/, ""), m[2] ?? ""]);
    } else {
      assert.ok(line.startsWith("/"), `rule must start with /: ${line}`);
      rules.push({ pattern: line.trim(), headers: [] });
    }
  }
  return rules;
}

const matches = (pattern: string, path: string) =>
  new RegExp("^" + pattern.replace(/[.+?^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*") + "$").test(path);

test("_headers: within Cloudflare's limits, parses, and every rule has headers", () => {
  const text = readFileSync(join(root, "public", "_headers"), "utf8");
  assert.ok(!text.includes("\r"), "LF line endings");
  const rules = parseHeaders(text);
  assert.ok(rules.length >= 1 && rules.length <= 100, `${rules.length} rules`);
  for (const line of text.split("\n")) assert.ok(line.length <= 2000);
  for (const r of rules) assert.ok(r.headers.length > 0, `${r.pattern} sets nothing`);
});

test("_headers: the CSP equals src/csp.mjs (the pages' meta policy) plus frame-ancestors, with no external origin", () => {
  const rules = parseHeaders(readFileSync(join(root, "public", "_headers"), "utf8"));
  const csp = rules.find((r) => r.pattern === "/*")!.headers.find(([n]) => n === "content-security-policy")![1];
  assert.equal(csp, `${CSP}; frame-ancestors 'none'`);
  assert.ok(!/https?:\/\//.test(csp));
  assert.match(csp, /script-src 'self' 'wasm-unsafe-eval';/, "WebAssembly may compile, nothing else is relaxed");
  assert.ok(!/unsafe-inline|'unsafe-eval'/.test(csp));
  for (const [name, want] of [["x-content-type-options", "nosniff"], ["x-frame-options", "DENY"], ["referrer-policy", "no-referrer"]]) {
    assert.equal(rules.find((r) => r.pattern === "/*")!.headers.find(([n]) => n === name)?.[1], want, name);
  }
});

test("_headers: no two rules set Cache-Control on one path (Cloudflare would join the values)", () => {
  const rules = parseHeaders(readFileSync(join(root, "public", "_headers"), "utf8"));
  const paths = ["/", "/index.html", "/flash/", "/flash/index.html", "/builder/", "/builder/index.html", "/docs/", "/docs/nt4-api/", "/docs/nt4-api/index.html", "/docs/nt4-pages.schema.json", "/404.html",
    "/_astro/Base.BwMyfKyI.css", "/_astro/builder.C1f2.js", "/release-config.json", "/theme-init.js", "/logo.svg",
    "/pagebuilder/pagebuilder.js", "/pagebuilder/pagebuilder.wasm", "/pagefind/pagefind.js", "/pagefind/index/en_abc.pf_index", "/builder/systemcore-package.json", "/builder/examples/index.json",
    "/70-rp2350-bootsel.rules", "/releases/latest/manifest.json", "/releases/latest/manifest.sig",
    "/releases/latest/canary-9.9.9.bin", "/releases/9.9.9/manifest.json", "/releases/9.9.9/canary-9.9.9.bin"];
  for (const p of paths) {
    const hits = rules.filter((r) => matches(r.pattern, p) && r.headers.some(([n]) => n === "cache-control"));
    assert.ok(hits.length <= 1, `${p} matches ${hits.map((h) => h.pattern).join(" and ")}`);
  }
  const cache = (p: string) => rules.find((r) => matches(r.pattern, p) && r.headers.some(([n]) => n === "cache-control"))?.headers.find(([n]) => n === "cache-control")?.[1];
  assert.equal(cache("/releases/latest/manifest.json"), "no-store");
  assert.equal(cache("/releases/latest/canary-9.9.9.bin"), "no-store");
  assert.match(cache("/_astro/Base.BwMyfKyI.css")!, /immutable/, "fingerprinted build output is cached forever");
  for (const p of ["/", "/index.html", "/flash/", "/flash/index.html", "/builder/", "/docs/", "/docs/nt4-api/", "/docs/nt4-pages.schema.json", "/404.html", "/release-config.json", "/pagebuilder/pagebuilder.wasm", "/builder/systemcore-package.json"]) {
    assert.equal(cache(p), "no-cache", p);
  }
  assert.equal(cache("/releases/9.9.9/manifest.json"), undefined, "versioned folders keep the default");
});

test("build: the output carries _headers, every page, and the example pages (real build into a temp dir)", () => {
  const out = join(tmp(), "dist");
  const run = (args: string[]) => import("node:child_process").then((c) => c.execFileSync(process.execPath, [join(root, "build.mjs"), "--out", out, ...args], { cwd: root, stdio: "pipe" }));
  return run([]).then(async () => {
    assert.ok(existsSync(join(out, "_headers")) && existsSync(join(out, "_redirects")));
    for (const page of ["index.html", "404.html", "flash/index.html", "builder/index.html", "docs/index.html", "docs/getting-started/index.html", "docs/nt4-api/index.html", "docs/release-notes/index.html", "docs/widgets/index.html"]) {
      assert.ok(existsSync(join(out, page)), `${page} is in the output`);
    }
    assert.deepEqual(readFileSync(join(out, "docs", "nt4-pages.schema.json")), readFileSync(join(root, "..", "docs", "nt4-pages.schema.json")), "the schema is served as the repository's own copy");
    assert.equal(JSON.parse(readFileSync(join(out, "docs", "nt4-pages.schema.json"), "utf8")).$id, "https://canary.jon-smith.dev/docs/nt4-pages.schema.json", "its $id is the URL it is served at");
    const names = JSON.parse(readFileSync(join(out, "builder", "examples", "index.json"), "utf8")) as string[];
    assert.ok(names.length >= 8 && names.every((n) => existsSync(join(out, "builder", "examples", `${n}.json`))), "the example pages are in the output");
    mkdirSync(join(out, "releases", "0.0.1"), { recursive: true });
    writeFileSync(join(out, "releases", "0.0.1", "x"), "kept");
    await run(["--keep-releases"]);
    assert.equal(readFileSync(join(out, "releases", "0.0.1", "x"), "utf8"), "kept");
    await run([]);
    assert.ok(!existsSync(join(out, "releases")), "a plain rebuild starts clean");
  });
});

test("build: every page carries the CSP, with nothing inline and nothing from another origin", () => {
  const out = join(tmp(), "dist");
  execFileSync(process.execPath, [join(root, "build.mjs"), "--out", out], { cwd: root, stdio: "pipe" });
  const pages: string[] = [];
  const walk = (d: string) => {
    for (const e of readdirSync(d, { withFileTypes: true })) {
      const p = join(d, e.name);
      if (e.isDirectory()) walk(p);
      else if (e.name.endsWith(".html")) pages.push(p);
    }
  };
  walk(out);
  assert.ok(pages.length >= 9);
  for (const page of pages) {
    const html = readFileSync(page, "utf8");
    const name = page.slice(out.length);
    assert.ok(html.includes(`http-equiv="Content-Security-Policy" content="${CSP}"`), `${name}: CSP meta`);
    for (const m of html.matchAll(/<script\b([^>]*)>/g)) assert.match(m[1], /\bsrc="/, `${name}: inline <script>`);
    assert.ok(!/<style\b/i.test(html), `${name}: inline <style>`);
    assert.ok(!/\sstyle="/i.test(html), `${name}: inline style attribute`);
    assert.ok(!/\son[a-z]+="/i.test(html), `${name}: inline event handler`);
    for (const m of html.matchAll(/<(?:script|img|link)\b[^>]*?\b(?:src|href)="([^"]+)"/g)) {
      assert.ok(!/^[a-z][a-z0-9+.-]*:/i.test(m[1]) && !m[1].startsWith("//"), `${name}: external resource ${m[1]}`);
    }
  }
  for (const css of readdirSync(join(out, "_astro")).filter((f) => f.endsWith(".css"))) {
    assert.ok(!/url\(\s*["']?(https?:|\/\/)/.test(readFileSync(join(out, "_astro", css), "utf8")), `${css}: external url()`);
  }
});

// ---- wrangler.toml ----

test("wrangler.toml: static-only, assets in ./dist, one custom-domain route", () => {
  const lines = readFileSync(join(root, "wrangler.toml"), "utf8").split("\n");
  const live = lines.filter((l) => !l.trim().startsWith("#") && l.trim()).join("\n");
  assert.match(live, /^name = "canary"$/m);
  assert.match(live, /^\[assets\]\s*\ndirectory = "\.\/dist"$/m);
  assert.ok(!/^\s*main\s*=/m.test(live), "no Worker script");
  assert.equal((live.match(/^\[\[routes\]\]$/gm) ?? []).length, 1, "exactly one route");
  assert.match(live, /^pattern = "canary\.jon-smith\.dev"$/m);
  assert.match(live, /^custom_domain = true$/m);
  assert.match(live, /^workers_dev = false$/m, "served only from the custom domain");
  assert.match(live, /^preview_urls = false$/m);
});

// ---- no product name on the public site ----

test("site: nothing the site serves names the product (page, scripts, styles, udev rule)", () => {
  const out = join(tmp(), "dist");
  execFileSync(process.execPath, [join(root, "build.mjs"), "--out", out], { cwd: root, stdio: "pipe" });
  const seen: string[] = [];
  const walk = (d: string) => {
    for (const e of readdirSync(d, { withFileTypes: true })) {
      const p = join(d, e.name);
      if (e.isDirectory()) walk(p);
      else {
        seen.push(e.name);
        assert.ok(!/limelight/i.test(e.name), `file name: ${e.name}`);
        assert.ok(!/limelight/i.test(readFileSync(p, "utf8")), `contents of ${e.name}`);
      }
    }
  };
  walk(out);
  assert.ok(seen.includes("index.html") && seen.includes("70-rp2350-bootsel.rules") && seen.some((n) => n.endsWith(".js")));
});

test("build: --require-pagebuilder fails when the WebAssembly module is missing, and a plain build only warns", () => {
  const built = existsSync(join(root, "public", "pagebuilder", "pagebuilder.wasm")) && existsSync(join(root, "public", "pagebuilder", "pagebuilder.js"));
  const run = (extra: string[]) => spawnSync(process.execPath, [join(root, "build.mjs"), "--out", join(tmp(), "dist"), ...extra], { cwd: root, encoding: "utf8" });
  const plain = run([]);
  assert.equal(plain.status, 0, plain.stderr);
  const strict = run(["--require-pagebuilder"]);
  if (built) {
    assert.equal(strict.status, 0, strict.stderr);
  } else {
    assert.equal(plain.stderr.includes("build-pagebuilder-wasm.py"), true, "warns how to build it");
    assert.equal(strict.status, 1);
  }
});

test("build: --systemcore is the page builder as the root page with the docs beside it, the hub allowed and no flasher", () => {
  const out = join(tmp(), "dist");
  execFileSync(process.execPath, [join(root, "build.mjs"), "--out", out, "--systemcore"], { cwd: root, stdio: "pipe" });
  const page = readFileSync(join(out, "index.html"), "utf8");
  assert.ok(page.includes(`content="${CSP_SYSTEMCORE}"`), "the Systemcore policy");
  assert.ok(CSP_SYSTEMCORE.includes("connect-src 'self' ws://*:6810;") && !/unsafe-inline|'unsafe-eval'/.test(CSP_SYSTEMCORE));
  assert.ok(!page.includes('href="/flash/"') && page.includes('href="/docs/getting-started/"'), "the header offers the docs and not the flasher");
  for (const gone of ["builder", "flash", "404.html", "_headers", "_redirects"]) {
    assert.ok(!existsSync(join(out, gone)), `${gone} is not in the package build`);
  }
  for (const kept of ["examples/index.json", "systemcore-package.json", "logo.svg", "theme-init.js", "release-config.json", "docs/index.html", "docs/getting-started/index.html", "docs/nt4-pages.schema.json", "pagefind/pagefind.js", "70-rp2350-bootsel.rules", "hardware/canary-case.step", "hardware/canary-case-sled.step", "hardware/mock-amoled164.step", "hardware/canary-drawing.pdf"]) {
    assert.ok(existsSync(join(out, kept)), `${kept} is in the package build`);
  }
  // Every local link and image in the docs resolves inside the package, and the two pages it lacks are retargeted.
  const docs = readdirSync(join(out, "docs"), { recursive: true, encoding: "utf8" }).filter((f) => f.endsWith(".html"));
  assert.ok(docs.length >= 5);
  for (const f of docs) {
    const html = readFileSync(join(out, "docs", f), "utf8");
    assert.ok(!html.includes('href="/builder/"') && !html.includes('href="/flash/"'), `${f}: no link to a page the package lacks`);
    assert.ok(!html.includes('href="https://canary.jon-smith.dev/builder/"'), `${f}: the builder is the package's own, not the hosted one`);
    for (const m of html.matchAll(/(?:href|src)="(\/[^"#?]*)/g)) {
      const t = join(out, m[1]);
      assert.ok(existsSync(t) && (!m[1].endsWith("/") || existsSync(join(t, "index.html"))), `${f}: ${m[1]} is missing from the package`);
    }
  }
  const assets = new Set(readdirSync(join(out, "_astro")));
  for (const f of docs) {
    for (const m of readFileSync(join(out, "docs", f), "utf8").matchAll(/\/_astro\/([^"' )]+)/g)) assert.ok(assets.has(m[1]), `${f}: _astro/${m[1]} was pruned`);
  }
});

test("build: the docs search index is built and holds the docs", () => {
  const out = join(tmp(), "dist");
  execFileSync(process.execPath, [join(root, "build.mjs"), "--out", out], { cwd: root, stdio: "pipe" });
  assert.ok(existsSync(join(out, "pagefind", "pagefind.js")));
  const meta = readdirSync(join(out, "pagefind")).filter((f) => f.endsWith(".pf_meta"));
  assert.ok(meta.length >= 1, "an index for the docs");
});
