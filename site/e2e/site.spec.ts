// The site around the builder: navigation, what is served and how, and that nothing leaves the origin.
import { expect, test } from "@playwright/test";
import { openBuilder } from "./helpers.ts";

test("the navigation links every section both ways", async ({ page }) => {
  await page.goto("/");
  await expect(page).toHaveTitle("Canary");
  await expect(page.locator("h1")).toContainText("live dashboard");
  const nav = page.locator("#site-nav");
  await nav.getByRole("link", { name: "Flash" }).click();
  await expect(page).toHaveURL(/\/flash\/$/);
  await expect(page).toHaveTitle("Flash firmware · Canary");
  await expect(nav.locator("a[aria-current=page]")).toHaveText("Flash");
  await nav.getByRole("link", { name: "Builder" }).click();
  await expect(page).toHaveURL(/\/builder\/$/);
  await expect(page).toHaveTitle("Builder · Canary");
  await expect(nav.locator("a[aria-current=page]")).toHaveText("Builder");
  await nav.getByRole("link", { name: "Docs", exact: true }).click();
  await expect(page).toHaveURL(/\/docs\/getting-started\/$/);
  await expect(nav.locator("a[aria-current=page]")).toHaveText("Docs");
  await expect(page.locator(".side").getByRole("link", { name: "Home" })).toBeVisible();
  await expect(page.locator(".side").getByRole("link", { name: "Built-in pages" })).toBeVisible();
  await expect(page.locator(".side").getByRole("link", { name: "Release notes" })).toBeVisible();
  await page.locator(".side").getByRole("link", { name: "Built-in pages" }).click();
  await expect(page).toHaveURL(/\/docs\/built-in-pages\/$/);
  await nav.getByRole("link", { name: "Home", exact: true }).click();
  await expect(page).toHaveURL(/\/$/);
  await expect(nav.locator("a[aria-current=page]")).toHaveText("Home");
});

test("the old flasher address redirects, and an unknown address gets the site's own 404", async ({ page }) => {
  await page.goto("/update-firmware/");
  await expect(page).toHaveURL(/\/flash\/$/);
  const missing = await page.goto("/no-such-page/");
  expect(missing?.status()).toBe(404);
  await expect(page.locator("h1")).toHaveText("That page is not here.");
});

test("the docs have a sidebar, a table of contents and a previous/next pager, and the NT4 reference is the repository's own", async ({ page }) => {
  await page.goto("/docs/getting-started/");
  await expect(page.locator("h1")).toHaveText("Getting started");
  await expect(page.locator(".side a[aria-current=page]")).toHaveText("Getting started");
  await expect(page.locator(".pager a[rel=next]")).toBeVisible();
  await page.locator(".side").getByRole("link", { name: "NT4 API reference" }).click();
  await expect(page).toHaveURL(/\/docs\/nt4-api\/$/);
  await expect(page.locator("h2#custom-pages")).toBeVisible();
  await expect(page.locator(".toc a[href='#custom-pages']")).toBeVisible();
  await page.locator(".side").getByRole("link", { name: "Widget reference" }).click();
  await expect(page.locator("table tbody tr")).not.toHaveCount(0);
});

test("the theme toggle switches and remembers the color theme", async ({ page }) => {
  await page.goto("/");
  const bg = () => page.evaluate(() => getComputedStyle(document.body).backgroundColor);
  await page.emulateMedia({ colorScheme: "dark" });
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark"); // the page follows the system until the visitor chooses
  const dark = await bg();
  await page.locator("#theme-toggle").click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
  expect(await bg()).not.toBe(dark);
  await page.reload();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
});

test("on a phone the menu opens and closes, and no page scrolls sideways", async ({ browser }) => {
  const context = await browser.newContext({ viewport: { width: 400, height: 800 }, hasTouch: true, isMobile: true });
  const page = await context.newPage();
  for (const path of ["/", "/flash/", "/docs/", "/docs/getting-started/", "/docs/nt4-api/", "/docs/widgets/"]) {
    await page.goto(path);
    const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
    expect(overflow, path).toBeLessThanOrEqual(1);
  }
  await page.goto("/");
  await expect(page.locator("#site-nav")).toBeHidden();
  await page.locator("#menu-toggle").tap();
  await expect(page.locator("#site-nav")).toBeVisible();
  await page.locator("#site-nav").getByRole("link", { name: "Docs", exact: true }).tap();
  await expect(page).toHaveURL(/\/docs\/getting-started\/$/);
  await context.close();
});

test("the flasher page still starts (it needs WebUSB, which this browser has)", async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(String(e)));
  page.on("console", (m) => { if (m.type() === "error") errors.push(m.text()); });
  await page.goto("/flash/");
  await expect(page.locator("#app:visible, #unsupported:visible, #nokey:visible")).toHaveCount(1);
  expect(errors).toEqual([]);
});

test("the WebAssembly module and glue are served with the right types, and every page carries the policy", async ({ page }) => {
  const wasm = await page.request.get("/pagebuilder/pagebuilder.wasm");
  expect(wasm.status()).toBe(200);
  expect(wasm.headers()["content-type"]).toBe("application/wasm");
  const glue = await page.request.get("/pagebuilder/pagebuilder.js");
  expect(glue.headers()["content-type"]).toContain("javascript");
  for (const path of ["/", "/flash/", "/builder/", "/docs/", "/docs/nt4-api/"]) {
    const html = await (await page.request.get(path)).text();
    expect(html).toContain("script-src 'self' 'wasm-unsafe-eval'");
    expect(html).not.toMatch(/ style=|<style|onclick=|javascript:/i);
  }
});

test("no page asks another origin for anything, and the policy blocks nothing it needs", async ({ page }) => {
  const origins = new Set<string>();
  const violations: string[] = [];
  page.on("request", (r) => origins.add(new URL(r.url()).origin));
  page.on("console", (m) => { if (/Content Security Policy|Refused to/i.test(m.text())) violations.push(m.text()); });
  for (const path of ["/", "/flash/", "/docs/", "/docs/built-in-pages/", "/docs/nt4-api/", "/docs/release-notes/", "/docs/widgets/", "/404.html"]) await page.goto(path);
  await expect(page.locator("h1")).toBeVisible();
  expect([...origins]).toEqual([new URL(page.url()).origin]);
  expect(violations).toEqual([]);
});

test("the builder asks only its own origin for anything, and the page's policy blocks nothing it needs", async ({ page }) => {
  const origins = new Set<string>();
  const violations: string[] = [];
  page.on("request", (r) => origins.add(new URL(r.url()).origin));
  page.on("console", (m) => { if (/Content Security Policy|Refused to/i.test(m.text())) violations.push(m.text()); });
  await openBuilder(page);
  await page.locator('.pal[data-kind="numeric"]').click();
  await page.locator("#example-select").selectOption("CanDemo");
  await page.locator("#out-java").click();
  expect([...origins]).toEqual([new URL(page.url()).origin]);
  expect(violations).toEqual([]);
});

test("the builder works at phone width without sideways scrolling, and tapping adds a widget", async ({ browser }) => {
  const context = await browser.newContext({ viewport: { width: 400, height: 800 }, hasTouch: true, isMobile: true });
  const page = await context.newPage();
  await openBuilder(page);
  const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
  expect(overflow).toBeLessThanOrEqual(1);
  await page.locator('.pal[data-kind="numeric"]').tap();
  await expect(page.locator(".wbox")).toHaveCount(1);
  await context.close();
});

test("the board's picture is drawn by the same code on every load (a fixed page renders identically)", async ({ page }) => {
  const hashes: string[] = [];
  for (let i = 0; i < 2; i++) {
    await page.goto("/builder/");
    await page.evaluate(() => localStorage.clear());
    await page.goto("/builder/");
    await expect(page.locator("#workspace")).toBeVisible();
    await page.locator("#example-select").selectOption("DriveTelemetry");
    await expect(page.locator("#verdict")).toContainText("Valid");
    await expect.poll(() => page.locator("#board").getAttribute("data-draws")).not.toBeNull();
    await page.waitForTimeout(300);
    hashes.push(await page.evaluate(() => {
      const c = document.getElementById("screen") as HTMLCanvasElement;
      const d = c.getContext("2d")!.getImageData(0, 0, c.width, c.height).data;
      let h = 2166136261;
      for (let j = 0; j < d.length; j += 4) h = Math.imul(h ^ d[j] ^ (d[j + 1] << 8) ^ (d[j + 2] << 16), 16777619) >>> 0;
      return h.toString(16);
    }));
  }
  expect(hashes[0]).toBe(hashes[1]);
});

test("the Systemcore package link shows only where the site holds the package", async ({ page }) => {
  await page.goto("/builder/");
  await expect(page.locator("#loading")).toBeHidden();
  await expect(page.locator("#systemcore-pkg")).toBeHidden();

  await page.route("**/builder/systemcore-package.json", (route) => route.fulfill({ status: 200, contentType: "application/json", body: JSON.stringify({ available: true, version: "1.2.3", file: "canary_1.2.3.ipk", sha256: "ab".repeat(32) }) }));
  await page.goto("/builder/");
  await expect(page.locator("#systemcore-pkg")).toBeVisible();
  await expect(page.locator("#systemcore-pkg-version")).toHaveText("(version 1.2.3)");
  await expect(page.locator("#systemcore-pkg-link")).toHaveAttribute("href", "../releases/latest/canary_1.2.3.ipk");
  await expect(page.locator("#systemcore-pkg-sums")).toHaveAttribute("href", "../releases/latest/canary_1.2.3.ipk.sha256");
  await expect(page.locator("#systemcore-pkg-sig")).toHaveAttribute("href", "../releases/latest/canary_1.2.3.ipk.sha256.sig");
  await expect(page.locator("#systemcore-pkg-sha")).toHaveText("ab".repeat(32));
});

// The package copy of the page builder: marked as running on a Systemcore, with the policy the package build gives
// it (scripts/build-ipk.py), reads the board's version-mismatch alert from the hub (NT4 on port 6810) and shows it.
// The hub is a stand-in WebSocket that answers a subscribe the way a Systemcore does: announces, then values.
test("the page builder on a Systemcore shows the board's version-mismatch alert, and clears it when the board does", async ({ page }) => {
  await page.route("**/builder/systemcore-package.json", (route) => route.fulfill({ status: 200, contentType: "application/json", body: '{"available":false,"onSystemcore":true,"version":"0.3.0"}' }));
  await page.route("**/builder/", async (route) => {
    const response = await route.fetch();
    await route.fulfill({ response, body: (await response.text()).replace("connect-src 'self';", "connect-src 'self' ws://*:6810;") });
  });

  const u64 = (n: number) => { const b = Buffer.alloc(9); b[0] = 0xcf; b.writeBigUInt64BE(BigInt(n), 1); return b; };
  const str = (s: string) => Buffer.concat([Buffer.from([0xa0 | s.length]), Buffer.from(s)]);
  const record = (id: number, type: number, value: Buffer) => Buffer.concat([Buffer.from([0x94]), u64(id), u64(1000), Buffer.from([type]), value]);
  const topic = "/Netcomm/Alerts/Canary/2/page-builder-version.e661a4d1/";
  const text = "Package 0.3.0 vs firmware 0.4.1"; // under 32 bytes: a one-byte string header
  let hub: { send(data: string | Buffer): void } | undefined;
  await page.routeWebSocket(/:6810\//, (ws) => {
    hub = ws;
    ws.onMessage((message) => {
      if (typeof message !== "string" || !message.includes("subscribe")) return;
      ws.send(JSON.stringify([
        { method: "announce", params: { name: `${topic}active`, id: 7, type: "int", pubuid: 0, properties: {} } },
        { method: "announce", params: { name: `${topic}text`, id: 8, type: "string", pubuid: 0, properties: {} } },
      ]));
      ws.send(Buffer.concat([record(8, 4, str(text)), record(7, 2, u64(5000))]));
    });
  });

  await page.goto("/builder/");
  const box = page.locator("#version-alert");
  await expect(box).toBeVisible();
  await expect(box).toHaveAttribute("data-level", "low");
  await expect(page.locator("#version-alert-list li")).toHaveCount(1);
  await expect(page.locator("#version-alert-list li")).toHaveText(`Version mismatch (low): ${text}`);

  // The board's package check found the versions equal again: it un-publishes the alert.
  hub!.send(JSON.stringify([{ method: "unannounce", params: { name: `${topic}active`, id: 7 } }]));
  await expect(box).toBeHidden();
});

test("a copy that is not on a Systemcore never reaches for the hub", async ({ page }) => {
  const sockets: string[] = [];
  await page.routeWebSocket(/:6810\//, (ws) => { sockets.push(ws.url()); });
  await page.goto("/builder/");
  await expect(page.locator("#loading")).toBeHidden();
  await page.waitForTimeout(500);
  expect(sockets).toEqual([]);
  await expect(page.locator("#version-alert")).toBeHidden();
});
