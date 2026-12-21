// Shared helpers for the page builder's end-to-end tests. They read the page the way a person would: the
// board's canvas, the JSON output, the visible forms; the one test hook is `data-draws` on the board,
// which counts canvas draws so a test can wait for a render instead of sleeping.
import { expect, type Locator, type Page } from "@playwright/test";

export interface PageDoc {
  version: number;
  order: number;
  hidden?: boolean;
  landscape: { grid: [number, number] };
  portrait: "same" | { grid: [number, number] };
  widgets: Array<{
    type: string;
    topic?: string;
    label: string;
    unit?: string;
    decimals?: number;
    min?: number;
    max?: number;
    invert?: boolean;
    landscape: { at: [number, number]; size: [number, number] };
    portrait?: { at: [number, number]; size: [number, number] };
  }>;
}

/** Opens the builder with empty storage (kept across reloads within the test). */
export async function openBuilder(page: Page, hash = ""): Promise<void> {
  await page.addInitScript(() => {
    if (!sessionStorage.getItem("e2e-fresh")) {
      localStorage.clear();
      sessionStorage.setItem("e2e-fresh", "1");
    }
  });
  await page.goto(`/builder/${hash}`);
  await expect(page.locator("#workspace")).toBeVisible();
}

export const board = (page: Page): Locator => page.locator("#board");
const draws = async (page: Page): Promise<number> => Number((await board(page).getAttribute("data-draws")) ?? "0");

/** Waits until the canvas has been drawn more than `after` times (or, with `any`, at least once). */
export async function waitForDraw(page: Page, after: number, any = false): Promise<void> {
  await expect.poll(() => draws(page), { timeout: 10_000 }).toBeGreaterThan(any ? 0 : after);
}

/** Runs `action` and waits for the render it causes. */
export async function drawn(page: Page, action: () => Promise<unknown>): Promise<void> {
  const before = await draws(page);
  await action();
  await waitForDraw(page, before);
}

/** A hash of the canvas pixels, and whether it is entirely black. */
export async function canvas(page: Page): Promise<{ hash: string; blank: boolean; width: number; height: number }> {
  return page.evaluate(() => {
    const c = document.getElementById("screen") as HTMLCanvasElement;
    const d = c.getContext("2d")!.getImageData(0, 0, c.width, c.height).data;
    let h = 2166136261;
    let blank = true;
    for (let i = 0; i < d.length; i += 4) {
      if (d[i] || d[i + 1] || d[i + 2]) blank = false;
      h = Math.imul(h ^ d[i] ^ (d[i + 1] << 8) ^ (d[i + 2] << 16), 16777619) >>> 0;
    }
    return { hash: h.toString(16), blank, width: c.width, height: c.height };
  });
}

/** The current page's JSON as shown in the output box (switches to the JSON tab). */
export async function pageDoc(page: Page): Promise<PageDoc> {
  // Not a real click: that would scroll the page down to the output, away from the board under test.
  await page.locator("#out-json").dispatchEvent("click");
  return JSON.parse(await page.locator("#json").inputValue()) as PageDoc;
}

export const addWidget = (page: Page, kind: string) => drawn(page, () => page.locator(`.pal[data-kind="${kind}"]`).click());

/** Adds a widget and, when its kind reads a topic, enters one: a generic widget starts with none, which is not valid. */
export async function addFilled(page: Page, kind: string, topic = "/Test/Topic"): Promise<void> {
  await addWidget(page, kind);
  const source = page.locator("#widget-form .field").filter({ hasText: /^Source/ }).locator("input");
  if ((await source.count()) > 0) await drawn(page, () => source.fill(topic));
}

/** The centre of a grid cell on screen (from the overlay's own grid lines). */
export async function cellCenter(page: Page, col: number, row: number, cols = 8): Promise<{ x: number; y: number }> {
  const b = await page.locator("#overlay .gcell").nth(row * cols + col).boundingBox();
  if (!b) throw new Error(`no cell ${col},${row}`);
  return { x: b.x + b.width / 2, y: b.y + b.height / 2 };
}

/** The on-screen box of the widget at list position `index` (0-based). */
export async function boxOf(page: Page, index: number): Promise<{ x: number; y: number; width: number; height: number }> {
  const b = await page.locator("#overlay .wbox").nth(index).boundingBox();
  if (!b) throw new Error(`no widget ${index}`);
  return b;
}

export async function dragMouse(page: Page, from: { x: number; y: number }, to: { x: number; y: number }, steps = 8): Promise<void> {
  await page.mouse.move(from.x, from.y);
  await page.mouse.down();
  await page.mouse.move(to.x, to.y, { steps });
  await page.mouse.up();
}

export const note = (page: Page): Locator => page.locator("#note");

/** A click with Ctrl held (Playwright's mouse.click takes no modifiers). */
export async function ctrlClick(page: Page, x: number, y: number): Promise<void> {
  await page.keyboard.down("Control");
  await page.mouse.click(x, y);
  await page.keyboard.up("Control");
}
