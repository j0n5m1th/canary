// What the hosted site sends, in a real browser. The page only sends from its own host name, so these tests
// open that name and answer it from the local build; the Worker's side is a stand-in that keeps what it gets.
import { expect, test, type Page } from "@playwright/test";
import { flashWith, load } from "./flasher.ts";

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

const flashes = (events: Array<Record<string, unknown>>) => events.filter((e) => e.type !== "pageview");

test("page views: one per page, and only the tab's first starts a visit", async ({ page, baseURL }) => {
  const { events, origins } = await hosted(page, baseURL!);
  await page.goto(`${HOST}/`);
  await expect.poll(() => events.length).toBe(1);
  await page.goto(`${HOST}/docs/privacy/`);
  await expect.poll(() => events).toEqual([
    { type: "pageview", path: "/", referrer: null, visit: true },
    { type: "pageview", path: "/docs/privacy/", referrer: null, visit: false },
  ]);
  expect(origins).toEqual([HOST, HOST]); // the Worker refuses anything else
});

test("a flash is counted with its version and the team number", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.fill("#team-number", "1234");
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#team-note")).toHaveText("Thanks, team 1234!");
  expect(flashes(events)).toEqual([{ type: "flash", outcome: "ok", version: "1.2.3", team: 1234 }]);
});

test("the team number is optional, and a wrong one is not sent and does not stop the flash", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.fill("#team-number", "12a");
  await expect(page.locator("#team-note")).toContainText("not a team number");
  await expect(page.locator("#team-share")).toBeDisabled();
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect.poll(() => flashes(events)).toEqual([{ type: "flash", outcome: "ok", version: "1.2.3", team: null }]);
});

test("a flash that fails is counted as failed", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.route("**/canary-1.2.3.bin", (r) => r.fulfill({ body: Buffer.alloc(20000) }));
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toHaveText("Flashing did not complete");
  await expect.poll(() => flashes(events)).toHaveLength(1);
  expect(flashes(events)[0].outcome).not.toBe("ok");
});

test("a team can share its number without flashing", async ({ page, baseURL }) => {
  const { events } = await hosted(page, baseURL!);
  await load(page, false, `${HOST}/flash/`);
  await page.fill("#team-number", "254");
  await page.click("#team-share");
  await expect(page.locator("#team-note")).toHaveText("Thanks, team 254!");
  expect(flashes(events)).toEqual([{ type: "team", team: 254 }]);
});

test("with telemetry down, a flash works and says nothing about it", async ({ page, baseURL }) => {
  await hosted(page, baseURL!, 500);
  await load(page, false, `${HOST}/flash/`);
  await page.fill("#team-number", "1234");
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#flash-error")).toHaveText("");
  await expect(page.locator("#team-note")).toHaveText("");
});

test("a copy on any other host sends nothing and has no team field", async ({ page }) => {
  const sent: string[] = [];
  page.on("request", (r) => { if (r.url().includes("/api/")) sent.push(r.url()); });
  await flashWith(page, false, false);
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#team")).toHaveCount(0);
  expect(sent).toEqual([]);
});
