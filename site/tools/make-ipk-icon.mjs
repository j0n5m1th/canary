// Draws the Systemcore package's tile image, ipk/canary.png: the Canary logo (public/logo.svg) centered on a
// dark card. The web UI shows the image cropped to a wide frame, so it is 16:9 with the logo well inside it, never cut off.
// Run from site/ after a change to the logo, and commit the PNG: node tools/make-ipk-icon.mjs
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "@playwright/test";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const svg = readFileSync(join(root, "public", "logo.svg"), "utf8");
const W = 800;
const H = 450;
const html = `<!doctype html><body style="margin:0;width:${W}px;height:${H}px;background:#181c24;display:flex;align-items:center;justify-content:center">
<div style="height:62%;aspect-ratio:738/538;display:flex">${svg.replace(/^<\?xml[^>]*>\s*/, "").replace(/ width="738" height="538"/, ' width="100%" height="100%"')}</div></body>`;

const browser = await chromium.launch();
try {
  const page = await browser.newPage({ viewport: { width: W, height: H } });
  await page.setContent(html);
  const png = await page.screenshot({ type: "png" });
  writeFileSync(join(root, "..", "ipk", "canary.png"), png);
  console.log(`wrote ipk/canary.png (${png.length} bytes)`);
} finally {
  await browser.close();
}
