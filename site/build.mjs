// Builds the static site into site/dist/ with Astro, then adds the files Astro does not know about.
// Options: --out <dir> builds somewhere else; --keep-releases keeps <out>/releases/ across the rebuild
// (stage-site uses both, so staging a new release does not delete the other versions' folders).
// --require-pagebuilder fails the build when the page builder's WebAssembly module (public/pagebuilder/,
// made by `python scripts/build-pagebuilder-wasm.py`, never committed) is missing; without it a missing
// module only warns, so the flasher alone still builds. stage-site and CI deploys pass it.
// --systemcore builds the variant that scripts/build-ipk.py packages for the Systemcore: the page builder as the
// root page with the docs and their search beside it, so the references work with no internet.
import { execFileSync } from "node:child_process";
import { cpSync, existsSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";
import { dirname, join, resolve } from "node:path";

const root = dirname(fileURLToPath(import.meta.url));
// The hosted site: the Systemcore package links here for the one page it cannot carry, the flasher.
const HOSTED_SITE = "https://canary.jon-smith.dev";
const args = process.argv.slice(2);
const outIndex = args.indexOf("--out");
if (outIndex >= 0 && !args[outIndex + 1]) {
  console.error("usage: node build.mjs [--out <dir>] [--keep-releases] [--require-pagebuilder] [--systemcore]");
  process.exit(2);
}
const dist = outIndex >= 0 ? resolve(args[outIndex + 1]) : join(root, "dist");
const keepReleases = args.includes("--keep-releases");
const requirePagebuilder = args.includes("--require-pagebuilder");
const systemcore = args.includes("--systemcore");

let kept;
if (keepReleases && existsSync(join(dist, "releases"))) {
  kept = join(mkdtempSync(join(tmpdir(), "canary-keep-")), "releases");
  cpSync(join(dist, "releases"), kept, { recursive: true });
}
rmSync(dist, { recursive: true, force: true });

const astro = join(root, "node_modules", "astro", "bin", "astro.mjs");
execFileSync(process.execPath, [astro, "build", "--outDir", dist], {
  cwd: root,
  stdio: "inherit",
  env: { ...process.env, ...(systemcore ? { PUBLIC_SITE_TARGET: "systemcore" } : {}) },
});

if (!existsSync(join(dist, "_headers"))) {
  console.error("build failed: public/_headers did not reach the output (the site's security headers and cache rules)");
  process.exit(1);
}
cpSync(join(root, "udev", "70-rp2350-bootsel.rules"), join(dist, "70-rp2350-bootsel.rules"));

// The custom-page JSON Schema is served at /docs/nt4-pages.schema.json (its "$id"): the repository's one copy,
// never committed under site/.
cpSync(resolve(root, "..", "docs", "nt4-pages.schema.json"), join(dist, "docs", "nt4-pages.schema.json"));

// The licence and third-party notices travel with the binaries this site serves (the firmware, the
// WebAssembly engine and the bundled fonts), as plain text so a browser shows them.
cpSync(resolve(root, "..", "LICENSE"), join(dist, "LICENSE.txt"));
cpSync(resolve(root, "..", "THIRD_PARTY_NOTICES.md"), join(dist, "THIRD_PARTY_NOTICES.txt"));

// The repository's example pages, offered by the page builder's "Load an example" list.
const examples = resolve(root, "..", "examples", "pages");
if (existsSync(examples)) {
  const out = join(dist, "builder", "examples");
  cpSync(examples, out, { recursive: true, filter: (src) => !src.endsWith(".md") });
  const names = readdirSync(out).filter((n) => n.endsWith(".json")).map((n) => n.slice(0, -5)).sort();
  writeFileSync(join(out, "index.json"), JSON.stringify(names) + "\n");
}
// The 3D-print files (the repository's hardware/), linked from the Print and assemble page. Both builds carry
// them, so the Systemcore package serves them with no internet too.
cpSync(resolve(root, "..", "hardware"), join(dist, "hardware"), { recursive: true, filter: (src) => !src.endsWith(".md") });
if (systemcore) {
  // The package is the page builder at the root of the Systemcore's own address (index.html, examples/,
  // systemcore-package.json beside it) plus the docs under /docs/, so the references work with no internet.
  // The flasher stays out: it needs WebUSB, which a page on the robot's plain http address cannot use.
  const builderDir = join(dist, "builder");
  for (const e of readdirSync(builderDir)) cpSync(join(builderDir, e), join(dist, e), { recursive: true, force: true });
  for (const e of ["builder", "flash", "404.html", "_headers", "_redirects"]) rmSync(join(dist, e), { recursive: true, force: true });
  // The docs link to two pages the package does not have at those addresses: the builder is its root page, and
  // the flasher exists only on the hosted site (and needs a WebUSB browser, so it was never an offline reference).
  const docPages = readdirSync(join(dist, "docs"), { recursive: true, encoding: "utf8" }).filter((f) => f.endsWith(".html")).map((f) => join(dist, "docs", f));
  for (const f of docPages) {
    const html = readFileSync(f, "utf8");
    // A repository doc may name the builder by its hosted address (docs/nt4-api.md does); on the robot that
    // must still be the local copy, which works with no internet.
    const out = html
      .replaceAll('href="/builder/"', 'href="/"')
      .replaceAll(`href="${HOSTED_SITE}/builder/"`, 'href="/"')
      .replaceAll('href="/flash/"', `href="${HOSTED_SITE}/flash/"`);
    // A link written another way (a fragment, a query) would 404 in the package: fail the build rather than ship it.
    const missed = /href="\/(?:builder|flash)\//.exec(out);
    if (missed) {
      console.error(`build failed: ${f} links to a page the Systemcore package does not have, in a form the build does not retarget (${missed[0]}...)`);
      process.exit(1);
    }
    if (out !== html) writeFileSync(f, out);
  }
  // Keep only the build output the remaining pages use: follow file names from index.html and every docs page
  // through the scripts and stylesheets they load (their imports, fonts, images), and delete the rest of
  // _astro/ (the pages that are gone).
  const assets = readdirSync(join(dist, "_astro"));
  const keep = new Set();
  const queue = [join(dist, "index.html"), ...docPages];
  while (queue.length) {
    const text = readFileSync(queue.pop(), "utf8");
    for (const a of assets) {
      if (keep.has(a) || !text.includes(a)) continue;
      keep.add(a);
      if (/\.(js|css)$/.test(a)) queue.push(join(dist, "_astro", a));
    }
  }
  for (const a of assets) if (!keep.has(a)) rmSync(join(dist, "_astro", a));
}
for (const f of ["pagebuilder.js", "pagebuilder.wasm"]) {
  if (existsSync(join(dist, "pagebuilder", f))) continue;
  const msg = `public/pagebuilder/${f} is missing: the page builder will not start. Build it with: python scripts/build-pagebuilder-wasm.py`;
  if (requirePagebuilder) {
    console.error("build failed: " + msg);
    process.exit(1);
  }
  console.warn("warning: " + msg);
}
// The docs search index (Pagefind reads the built pages; the page's search box loads it from /pagefind/).
const pagefind = join(root, "node_modules", "pagefind", "lib", "runner", "bin.cjs");
execFileSync(process.execPath, [pagefind, "--site", dist, "--glob", "docs/**/*.html", "--quiet"], { cwd: root, stdio: "inherit" });
if (kept) {
  cpSync(kept, join(dist, "releases"), { recursive: true });
  rmSync(dirname(kept), { recursive: true, force: true });
}
console.log("built", dist);
