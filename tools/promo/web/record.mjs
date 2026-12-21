// Records the real web flasher and the real page builder in a real browser, for the promo video.
//
//   node tools/promo/web/record.mjs <flasher|builder|shots> [outdir]
//
// Needs `python tools/promo/web/stage_site.py` first (the staged site in build/promo/site) and Playwright's
// Chromium (site/node_modules; `npx playwright install chromium` once). Writes <outdir>/<name>.webm
// (default build/promo/clips). The pages are the shipped ones; the only stand-in is the USB device for the
// flasher (usb_mock.js). The pointer is a drawn arrow because a recorded page has none.
import { createServer } from "node:http";
import { existsSync, mkdirSync, readFileSync, renameSync, statSync } from "node:fs";
import { dirname, extname, join, normalize, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const repo = resolve(here, "..", "..", "..");
const site = join(repo, "build", "promo", "site");
const { chromium } = await import(
  "file:///" + join(repo, "site", "node_modules", "playwright", "index.mjs").replaceAll("\\", "/")
);

const mime = {
  ".html": "text/html; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".json": "application/json",
  ".wasm": "application/wasm",
  ".bin": "application/octet-stream",
  ".sig": "application/octet-stream",
  ".rules": "text/plain",
  ".svg": "image/svg+xml",
  ".png": "image/png",
  ".ico": "image/x-icon",
  ".woff2": "font/woff2",
  ".txt": "text/plain; charset=utf-8",
};
function serve() {
  const server = createServer((req, res) => {
    const url = new URL(req.url, "http://x");
    let path = normalize(decodeURIComponent(url.pathname)).replace(/^([/\\])+/, "");
    let file = join(site, path);
    if (existsSync(file) && statSync(file).isDirectory()) file = join(file, "index.html");
    if (!file.startsWith(site) || !existsSync(file)) {
      res.writeHead(404).end("not found");
      return;
    }
    res.writeHead(200, { "content-type": mime[extname(file)] ?? "application/octet-stream", "cache-control": "no-store" });
    res.end(readFileSync(file));
  });
  return new Promise((ok) => server.listen(0, "127.0.0.1", () => ok(server)));
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const W = 1600;
const H = 900;

/** Moves the pointer to the middle of an element in eased steps, like a hand. */
async function glide(page, locator, { steps = 38, dx = 0, dy = 0 } = {}) {
  const box = await locator.boundingBox();
  await page.mouse.move(box.x + box.width / 2 + dx, box.y + box.height / 2 + dy, { steps });
}

async function flasher(page, base) {
  await page.addInitScript({ path: join(here, "usb_mock.js") });
  await page.goto(base + "/flash/");
  await page.locator("#connect-btn:not([disabled])").waitFor();
  // Zoomed out a little so the steps, the button and the progress all fit in one frame.
  await page.evaluate(() => {
    document.body.style.zoom = "0.8";
    // The collapsed "Technical log" appends one line per USB transfer to a growing string (quadratic: seconds
    // for a whole image), which would make this recording crawl; with the log not recorded anyway, drop it.
    Object.defineProperty(document.getElementById("trace"), "textContent", { get: () => "", set: () => {} });
  });
  await sleep(300);
  await page.mouse.move(W * 0.82, H * 0.2);
  await sleep(3800); // read the three steps
  const button = page.locator("#connect-btn");
  await glide(page, button);
  await sleep(500);
  await page.mouse.down();
  await sleep(90);
  await page.mouse.up();
  const t0 = Date.now();
  const watcher = setInterval(async () => {
    const text = await page.locator("#status").textContent().catch(() => "");
    console.log(`  +${((Date.now() - t0) / 1000).toFixed(1)}s status: ${text.slice(0, 70)} | bar ${await page.locator("#bar").getAttribute("value").catch(() => "")}`);
  }, 2000);
  await page.locator("#status", { hasText: /Flashed version/ }).waitFor({ timeout: 90_000 });
  clearInterval(watcher);
  await sleep(3200);
}

async function builder(page, base) {
  await page.goto(base + "/builder/");
  await page.locator("#workspace").waitFor();
  await sleep(1800);
  await page.mouse.move(W * 0.5, H * 0.5);
  for (let i = 0; i < 6; i++) {
    await page.mouse.wheel(0, 70); // scroll down to the widget list, board and form
    await sleep(60);
  }
  await sleep(1200);
  const add = async (kind, topic, label, dragToCell) => {
    const pal = page.locator(`.pal[data-kind="${kind}"]`);
    await glide(page, pal, { steps: 30 });
    await sleep(350);
    if (dragToCell !== undefined) {
      // Drag it from the list onto a cell of the board, as a person would.
      await page.mouse.down();
      await sleep(120);
      await glide(page, page.locator("#overlay .gcell").nth(dragToCell), { steps: 34 });
      await sleep(250);
      await page.mouse.up();
    } else {
      await page.mouse.click(...(await center(pal)));
    }
    await sleep(700);
    if (topic) {
      const source = page.locator("#widget-form .field").filter({ hasText: /^Source/ }).locator("input");
      if ((await source.count()) > 0) {
        await glide(page, source.first(), { steps: 26 });
        await source.first().click();
        await source.first().fill("");
        await page.keyboard.type(topic, { delay: 55 });
        await sleep(500);
      }
    }
    if (label) {
      const field = page.locator("#widget-form .field").filter({ has: page.locator(".field-label", { hasText: /^Label/ }) }).locator("input").first();
      if ((await field.count()) > 0) {
        await glide(page, field, { steps: 20 });
        await field.click();
        await field.fill("");
        await page.keyboard.type(label, { delay: 55 });
        await sleep(450);
      }
    }
  };
  await add("numeric", "/Robot/Drive/SpeedMps", "Speed");
  await add("boolean", "/Robot/Shooter/AtSpeed", "At Speed", 8 * 2 + 0);
  await add("radial_gauge", "/Robot/Shooter/FlywheelRpm", "Flywheel");
  await sleep(2200);
  // Down to the output: the JSON the board receives, then the robot code that publishes it.
  // Scroll the whole Output section (tabs, the JSON, the Copy button) into the frame: smooth, in small steps.
  const t0 = Date.now();
  const stamp = (what) => console.log(`  +${((Date.now() - t0) / 1000).toFixed(1)}s ${what}`);
  const target = await page.evaluate(() => {
    const top = document.getElementById("output").getBoundingClientRect().top + window.scrollY;
    return Math.max(0, top - 70);
  });
  const from = await page.evaluate(() => window.scrollY);
  for (let i = 1; i <= 40; i++) {
    await page.evaluate((y) => window.scrollTo(0, y), from + ((target - from) * i) / 40);
    await sleep(40);
  }
  await sleep(1400);
  stamp("output in view");
  const json = page.locator("#out-json");
  await glide(page, json, { steps: 30 });
  await sleep(400);
  await json.click();
  await sleep(1800); // read the JSON
  const copy = page.locator("#copy-btn");
  await glide(page, copy, { steps: 30 });
  await sleep(400);
  await page.mouse.down();
  await sleep(90);
  await page.mouse.up();
  stamp("copy clicked");
  await sleep(2200);
  const java = page.locator("#out-java");
  await glide(page, java, { steps: 24 });
  await sleep(300);
  await java.click();
  stamp("java tab");
  await sleep(3600);
}

async function center(locator) {
  const b = await locator.boundingBox();
  return [b.x + b.width / 2, b.y + b.height / 2];
}

async function shots(page, base) {
  await page.addInitScript({ path: join(here, "usb_mock.js") });
  const out = join(repo, "build", "promo", "clips");
  mkdirSync(out, { recursive: true });
  await page.goto(base + "/flash/");
  await sleep(1200);
  await page.screenshot({ path: join(out, "shot-flasher.png") });
  await page.goto(base + "/builder/");
  await page.locator("#workspace").waitFor();
  await sleep(1500);
  await page.screenshot({ path: join(out, "shot-builder.png"), fullPage: true });
}

const what = process.argv[2];
const outDir = resolve(process.argv[3] ?? join(repo, "build", "promo", "clips"));
if (!["flasher", "builder", "shots"].includes(what)) {
  console.error("usage: node record.mjs <flasher|builder|shots> [outdir]");
  process.exit(2);
}
if (!existsSync(join(site, "index.html"))) {
  console.error("no staged site: run `python tools/promo/web/stage_site.py` first");
  process.exit(2);
}
mkdirSync(outDir, { recursive: true });
const server = await serve();
const base = `http://127.0.0.1:${server.address().port}`;
const browser = await chromium.launch();
const context = await browser.newContext({
  viewport: { width: W, height: H },
  recordVideo: what === "shots" ? undefined : { dir: outDir, size: { width: W, height: H } },
  colorScheme: "dark",
});
const page = await context.newPage();
page.on("pageerror", (e) => console.error("[page error]", e));
page.on("console", (m) => m.type() === "error" && console.error("[console]", m.text()));
try {
  await { flasher, builder, shots }[what](page, base);
} finally {
  const video = page.video();
  await context.close();
  if (video) {
    const path = await video.path();
    const target = join(outDir, `${what}.webm`);
    renameSync(path, target);
    console.log("recorded", target);
  }
  await browser.close();
  server.close();
}
