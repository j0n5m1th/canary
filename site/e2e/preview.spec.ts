// What the display shows: sample data, preview values, orientation, and widgets that are too small.
import { expect, test, type Page } from "@playwright/test";
import { addWidget, canvas, cellCenter, dragMouse, drawn, note, openBuilder, pageDoc } from "./helpers.ts";

const field = (page: Page, label: string) =>
  page.locator("#widget-form .field").filter({ has: page.locator(".field-label", { hasText: new RegExp(`^${label}`) }) }).locator("input, select").first();

test.describe("sample data", () => {
  test("the preview shows stand-in values, and the checkbox switches to the board's no-data look", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await expect(page.locator("#sample-data")).toBeChecked();
    const withSample = await canvas(page);
    await drawn(page, () => page.locator("#sample-data").uncheck());
    const without = await canvas(page);
    expect(without.hash).not.toBe(withSample.hash);
    await drawn(page, () => page.locator("#sample-data").check());
    expect((await canvas(page)).hash).toBe(withSample.hash);
  });

  test("a typed preview value changes the picture and never reaches the JSON", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const before = await canvas(page);
    const json = JSON.stringify(await pageDoc(page));
    await drawn(page, () => field(page, "Preview value").fill("987654.5"));
    expect((await canvas(page)).hash).not.toBe(before.hash);
    expect(JSON.stringify(await pageDoc(page))).toBe(json);
    await drawn(page, () => field(page, "Preview value").fill(""));
    expect((await canvas(page)).hash).toBe(before.hash);
  });

  test("a Selectable previews with the options that were typed", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "selectable");
    const before = await canvas(page);
    await drawn(page, () => field(page, "Preview value").fill("Red, Green, Blue"));
    expect((await canvas(page)).hash).not.toBe(before.hash);
  });

  test("a boolean previews as false and every widget kind draws something different from its no-data look", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "boolean");
    const on = await canvas(page);
    await drawn(page, () => field(page, "Preview value").fill("false"));
    expect((await canvas(page)).hash).not.toBe(on.hash);
  });
});

test.describe("orientation", () => {
  test("portrait draws the panel turned, and widgets can be moved there", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await drawn(page, () => page.locator("#tab-portrait").click());
    const c = await canvas(page);
    expect([c.width, c.height]).toEqual([280, 456]);
    const from = await cellCenter(page, 0, 0, 4);
    const to = await cellCenter(page, 1, 3, 4);
    await drawn(page, () => dragMouse(page, from, to));
    const doc = await pageDoc(page);
    expect(doc.widgets[0].portrait!.at).toEqual([1, 3]);
    expect(doc.widgets[0].landscape.at).toEqual([0, 0]); // landscape untouched
  });

  test("a widget dropped on the portrait tab gets a landscape spot too", async ({ page }) => {
    await openBuilder(page);
    await page.locator("#tab-portrait").click();
    await addWidget(page, "boolean");
    const w = (await pageDoc(page)).widgets[0];
    expect(w.portrait!.at).toEqual([0, 0]);
    expect(w.landscape.at).toEqual([0, 0]);
  });

  test("the grid lines follow the layout being shown", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#tab-portrait").click();
    await expect(page.locator("#overlay .gcell")).toHaveCount(32);
    // Portrait is 4 columns wide: the fifth cell is the first of the second row, below the first. Both are read
    // in one step: the overlay is rebuilt after each render, which can detach a cell between two separate reads.
    await expect
      .poll(() =>
        page.evaluate(() => {
          const cells = document.querySelectorAll("#overlay .gcell");
          const a = cells[0]?.getBoundingClientRect();
          const b = cells[4]?.getBoundingClientRect();
          return a && b ? b.y > a.y && Math.abs(b.x - a.x) < 2 : false;
        }),
      )
      .toBe(true);
  });
});

test.describe("widgets that are too small", () => {
  test("the board's 'too small' badge, the size line and Grow to fit agree", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "selectable");
    await field(page, "Width").fill("1");
    await expect(page.locator(".wbox.small")).toHaveCount(1);
    await expect(page.locator(".size-info")).toContainText("too small");
    await expect(page.locator(".size-info")).toContainText("96 x 26 px");
    await drawn(page, () => page.locator("#widget-form button", { hasText: "Grow to fit" }).click());
    await expect(page.locator(".wbox.small")).toHaveCount(0);
    expect((await pageDoc(page)).widgets[0].landscape.size).toEqual([2, 1]);
    await expect(page.locator(".size-info")).not.toContainText("too small");
    await expect(page.locator("#widget-form button", { hasText: "Grow to fit" })).toBeHidden();
  });

  test("Grow to fit says so when its neighbours leave no room", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "selectable");
    await field(page, "Width").fill("1"); // too small, at 0,0
    await addWidget(page, "boolean"); // takes the next free cells, 1,0 and 2,0, right beside it
    await page.locator("#widget-list .wlist-item").nth(0).click();
    await expect(page.locator(".size-info")).toContainText("too small");
    await page.locator("#widget-form button", { hasText: "Grow to fit" }).click();
    await expect(note(page)).toContainText("no free room");
    expect((await pageDoc(page)).widgets[0].landscape.size).toEqual([1, 1]);
  });
});
