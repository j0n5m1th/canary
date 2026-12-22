// The flasher's opt-in "delete saved logs" step, in a real browser (stand-ins: e2e/flasher.ts).
import { expect, test, type Page } from "@playwright/test";
import { flashWith, load } from "./flasher.ts";

const usedLogSectors = (page: Page) => page.evaluate(() => {
  const f = (window as any).__mock.flash as Uint8Array, base = 4 * 1024 * 1024;
  let used = 0;
  for (let s = base; s < 16 * 1024 * 1024; s += 4096) if (f.subarray(s, s + 4096).some((b) => b !== 0xff)) used++;
  return used;
});

test("saved logs: the checkbox is on the page before connecting, unchecked, and unchecked never scans", async ({ page }) => {
  await load(page, true);
  await expect(page.locator("#logs-delete")).toBeVisible();
  await expect(page.locator("#logs-delete")).not.toBeChecked();
  await page.check("#logs-delete");
  await page.uncheck("#logs-delete");
  await page.click("#connect-btn");
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#status")).not.toContainText("Deleted");
  await expect(page.locator("#trace")).not.toContainText("saved logs");
  expect(await usedLogSectors(page)).toBe(13);
});

test("saved logs: checked before connecting, they are deleted after the flash, and nothing else", async ({ page }) => {
  await flashWith(page, true, true);
  await expect(page.locator("#status")).toContainText("Deleted 3 saved logs", { timeout: 30_000 });
  expect(await usedLogSectors(page)).toBe(0);
  expect(await page.evaluate(() => (window as any).__mock.flash[4 * 1024 * 1024 - 4096])).toBe(0xa5);
});

test("saved logs: the choice does not carry over to the next flash", async ({ page }) => {
  await flashWith(page, true, true);
  await expect(page.locator("#status")).toContainText("Deleted 3 saved logs", { timeout: 30_000 });
  await expect(page.locator("#logs-delete")).not.toBeChecked();
  await expect(page.locator("#logs-delete")).toBeEnabled();
});

test("saved logs: asked to delete on a board with none, the page says so and flashes", async ({ page }) => {
  await flashWith(page, false, true);
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  await expect(page.locator("#logs-note")).toHaveText("No saved logs were found on this board.");
});

test("the technical log stays bounded while thousands of transfers are traced, and keeps the decision lines", async ({ page }) => {
  await flashWith(page, true, true);
  await expect(page.locator("#status")).toContainText("Flashed version 1.2.3", { timeout: 30_000 });
  const lines = await page.locator("#trace").evaluate((el) => el.textContent!.split("\n").length);
  expect(lines).toBeLessThan(1100);
  await expect(page.locator("#trace")).toContainText("transfer lines omitted");
  await expect(page.locator("#trace")).toContainText("saved logs: 3 bundle(s)");
});
