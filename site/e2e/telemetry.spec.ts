// What the hosted site sends, in a real browser. The page only sends from its own host name, so these tests
// open that name and answer it from the local build; the Worker's side is a stand-in that keeps what it gets.
import { expect, test, type Page } from "@playwright/test";
import { flashWith, load } from "./flasher.ts";
import { addFilled } from "./helpers.ts";

const HOST = "https://canary.jon-smith.dev";
// If a request ever escaped the stand-in, it must not reach the live site and count as a real flash.
test.use({ launchOptions: { args: ["--host-resolver-rules=MAP canary.jon-smith.dev 127.0.0.1:9"] } });

async function hosted(page: Page, baseURL: string, status = 204) {
  const events: Array<Record<string, unknown>> = [];
  const origins: Array<string | undefined> = [];
  await page.route(`${HOST}/**`, async (route) => {
    const url = new URL(route.request().url());
    if (url.pathname === "/api/events") {
      origins.push((await route.request().allHeaders()).origin);
      events.push(route.request().postDataJSON());
      return route.fulfill({ status });
    }
    return route.fulfill({ response: await page.request.get(baseURL + url.pathname) });
  });
  return { events, origins };
}

test("visiting pages sends nothing", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  for (const path of ["/", "/docs/privacy/", "/builder/"]) await page.goto(HOST + path);
  await expect(page.locator("#download-btn")).toBeVisible();
  expect(events).toEqual([]);
});

test("a flash is counted with its version", async ({ page, baseURL }) => {
  const { events, origins } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect.poll(() => events).toEqual([{ type: "flash", outcome: "ok", version: "1.2.3" }]);
  expect(origins).toEqual([HOST]); // the Worker refuses anything else
});

test("a flash that fails is counted as failed", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.route("**/canary-1.2.3.bin", (r) => r.fulfill({ body: Buffer.alloc(20000) }));
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toHaveText("Flashing did not complete");
  await expect.poll(() => events).toHaveLength(1);
  expect(events[0].outcome).not.toBe("ok");
});

test("a page JSON download is counted, with nothing about the page", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  // Without folder access, "Save all pages" downloads the files.
  await page.addInitScript(() => { delete (window as { showDirectoryPicker?: unknown }).showDirectoryPicker; });
  await page.goto(`${HOST}/builder/`);
  await addFilled(page, "numeric"); // "Save all pages" refuses an empty page
  for (const button of ["#download-btn", "#save-pages-btn"]) {
    const download = page.waitForEvent("download");
    await page.click(button);
    await download;
  }
  await expect.poll(() => events).toEqual([{ type: "download" }, { type: "download" }]);
});

test("with telemetry down, a flash works and says nothing about it", async ({ page, baseURL }) => {
  await hosted(page, baseURL!, 500);
  await load(page, false, `${HOST}/flash/`);
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#flash-error")).toHaveText("");
});

test("a copy on any other host sends nothing", async ({ page }) => {
  const sent: string[] = [];
  page.on("request", (r) => { if (r.url().includes("/api/")) sent.push(r.url()); });
  await flashWith(page, false, false);
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  expect(sent).toEqual([]);
});
