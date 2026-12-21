// The page builder, driven in a real browser the way a person uses it. What these check is what the person
// sees and what the page produces: the board's canvas (drawn by the firmware's own code in WebAssembly),
// the JSON output, the forms, and the messages.
import { expect, test, type Page } from "@playwright/test";
import { addFilled, addWidget, boxOf, canvas, cellCenter, dragMouse, drawn, note, openBuilder, pageDoc } from "./helpers.ts";

const field = (page: Page, label: string) =>
  page.locator("#widget-form .field").filter({ has: page.locator(".field-label", { hasText: new RegExp(`^${label}`) }) }).locator("input, select").first();
const pageField = (page: Page, label: string) =>
  page.locator("#page-form .field").filter({ has: page.locator(".field-label", { hasText: new RegExp(`^${label}`) }) }).locator("input, select").first();
const tab = (page: Page, key: string) => page.locator(".page-tab", { hasText: new RegExp(`^${key}`) });
const verdict = (page: Page) => page.locator("#verdict");

test.beforeEach(async ({ page }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(String(e)));
  page.on("console", (m) => { if (m.type() === "error") errors.push(m.text()); });
  (page as Page & { __errors: string[] }).__errors = errors;
});
test.afterEach(async ({ page }) => {
  expect((page as Page & { __errors: string[] }).__errors, "no console or page errors").toEqual([]);
});

test.describe("starting out", () => {
  test("a blank page is not valid yet and says why", async ({ page }) => {
    await openBuilder(page);
    await expect(page.locator("#empty-hint")).toBeVisible();
    await expect(verdict(page)).toContainText("widgets");
    await expect(page.locator("#verdict")).toHaveAttribute("data-kind", "error");
    await expect(page.locator(".page-tab")).toHaveCount(1);
  });

  test("adding a widget gives valid JSON and a picture drawn by the firmware", async ({ page }) => {
    await openBuilder(page);
    await addFilled(page, "numeric");
    const doc = await pageDoc(page);
    expect(doc.widgets).toHaveLength(1);
    expect(doc.widgets[0]).toMatchObject({ type: "numeric", landscape: { at: [0, 0], size: [2, 1] }, decimals: 1 });
    await expect(verdict(page)).toContainText("Valid");
    const c = await canvas(page);
    expect(c.blank).toBe(false);
    expect([c.width, c.height]).toEqual([456, 280]);
  });

  test("every kind in the list can be added to a page the firmware accepts", async ({ page }) => {
    await openBuilder(page);
    const kinds = await page.locator(".pal").evaluateAll((els) => els.map((e) => (e as HTMLElement).dataset.kind!));
    expect(kinds).toHaveLength(51);
    // A page holds 9 widgets at most and 32 cells: the big readout widgets leave room for about five, so use a
    // few pages' worth of five.
    const pages = Array.from({ length: Math.ceil(kinds.length / 5) }, (_, i) => kinds.slice(i * 5, i * 5 + 5));
    for (const group of pages) {
      await page.locator("#reset-btn").click();
      await page.locator("#reset-btn").click();
      for (const k of group) await addFilled(page, k);
      await expect(verdict(page)).toContainText("Valid");
      expect((await pageDoc(page)).widgets.map((w) => w.type)).toEqual(group);
    }
  });
});

test.describe("pages", () => {
  test("switching pages redraws the display with that page's widgets", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const first = await canvas(page);

    // A second page starts blank (the board would refuse it): the display must not keep showing page 1.
    await page.locator("#add-page-btn").click();
    await expect.poll(async () => (await canvas(page)).blank).toBe(true);
    await addWidget(page, "radial_gauge");
    const second = await canvas(page);
    expect(second.hash).not.toBe(first.hash);

    await drawn(page, () => tab(page, "MyPage").first().click());
    expect((await canvas(page)).hash).toBe(first.hash);
    await drawn(page, () => page.locator(".page-tab").nth(1).click());
    expect((await canvas(page)).hash).toBe(second.hash);
  });

  test("switching to a page the board would refuse blanks the display instead of keeping the old picture", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    expect((await canvas(page)).blank).toBe(false);
    await page.locator("#add-page-btn").click(); // a new, empty page is now showing
    await expect(page.locator(".page-tab").nth(1)).toHaveAttribute("aria-selected", "true");
    await expect.poll(async () => (await canvas(page)).blank).toBe(true);
    await drawn(page, () => page.locator(".page-tab").nth(0).click());
    expect((await canvas(page)).blank).toBe(false);
  });

  test("rapid switching ends on the page that was last chosen", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const first = await canvas(page);
    await page.locator("#add-page-btn").click();
    await addWidget(page, "radial_gauge");
    const second = await canvas(page);
    const t1 = page.locator(".page-tab").nth(0);
    const t2 = page.locator(".page-tab").nth(1);
    for (let i = 0; i < 4; i++) { await t1.click(); await t2.click(); }
    await t1.click();
    await expect.poll(async () => (await canvas(page)).hash).toBe(first.hash);
    await t2.click();
    await expect.poll(async () => (await canvas(page)).hash).toBe(second.hash);
  });

  test("tabs flag a page with a problem and the project note names it", async ({ page }) => {
    await openBuilder(page);
    await addFilled(page, "numeric");
    await page.locator("#add-page-btn").click();
    await expect(page.locator(".page-tab.bad")).toHaveCount(1);
    // The page on screen says what is wrong with it in the verdict; the project note covers the others.
    await expect(page.locator("#project-note")).toBeHidden();
    await page.locator(".page-tab").nth(0).click();
    await expect(page.locator("#project-note")).toContainText("MyPage2");
    await page.locator(".page-tab").nth(1).click();
    // Two pages with one key.
    await pageField(page, "Page key").fill("MyPage");
    await expect(page.locator("#project-note")).toContainText('Two pages use the key "MyPage"');
    await pageField(page, "Page key").fill("Shooter");
    await expect(page.locator("#project-note")).not.toContainText("Two pages");
    await expect(tab(page, "Shooter")).toBeVisible();
  });

  test("duplicate and delete page", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#dup-page-btn").click();
    await expect(page.locator(".page-tab")).toHaveText(["MyPage", "MyPage2"]);
    expect((await pageDoc(page)).widgets).toHaveLength(1);
    await page.locator("#delete-page-btn").click();
    await expect(page.locator(".page-tab")).toHaveCount(1);
    await expect(page.locator("#delete-page-btn")).toBeDisabled();
  });
});

test.describe("placing and editing widgets", () => {
  test("dragging from the list drops the widget on the cell under the pointer", async ({ page }) => {
    await openBuilder(page);
    const item = await page.locator('.pal[data-kind="numeric"]').boundingBox();
    const target = await cellCenter(page, 5, 2);
    await drawn(page, () => dragMouse(page, { x: item!.x + 40, y: item!.y + 15 }, target));
    expect((await pageDoc(page)).widgets[0].landscape).toEqual({ at: [5, 2], size: [2, 1] });
  });

  test("dropping on a taken or impossible spot adds nothing", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const item = await page.locator('.pal[data-kind="boolean"]').boundingBox();
    await dragMouse(page, { x: item!.x + 40, y: item!.y + 15 }, await cellCenter(page, 1, 0));
    await expect(note(page)).toContainText("no room");
    expect((await pageDoc(page)).widgets).toHaveLength(1);
  });

  test("dragging a widget moves it by whole cells", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const from = await cellCenter(page, 0, 0);
    const to = await cellCenter(page, 3, 2);
    await drawn(page, () => dragMouse(page, from, to));
    expect((await pageDoc(page)).widgets[0].landscape.at).toEqual([3, 2]);
  });

  test("a move onto another widget or off the grid is refused and the widget stays put", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await addWidget(page, "boolean");
    const before = JSON.stringify((await pageDoc(page)).widgets);
    const boolBox = await boxOf(page, 1);
    const numberBox = await boxOf(page, 0);
    await dragMouse(page, { x: boolBox.x + boolBox.width / 2, y: boolBox.y + boolBox.height / 2 }, { x: numberBox.x + 10, y: numberBox.y + 10 });
    await expect(note(page)).toContainText("does not fit");
    expect(JSON.stringify((await pageDoc(page)).widgets)).toBe(before);
  });

  test("the corner and edge handles resize, and the left and top edges move the origin", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric"); // 2x1 at 0,0
    const stride = (await cellCenter(page, 1, 0)).x - (await cellCenter(page, 0, 0)).x;
    const se = await page.locator(".wbox.selected .handle-se").boundingBox();
    const sc = { x: se!.x + se!.width / 2, y: se!.y + se!.height / 2 };
    await drawn(page, () => dragMouse(page, sc, { x: sc.x + stride, y: sc.y }));
    expect((await pageDoc(page)).widgets[0].landscape).toEqual({ at: [0, 0], size: [3, 1] });

    const e = await page.locator(".wbox.selected .handle-e").boundingBox();
    const ec = { x: e!.x + e!.width / 2, y: e!.y + e!.height / 2 };
    await drawn(page, () => dragMouse(page, ec, { x: ec.x - stride, y: ec.y }));
    expect((await pageDoc(page)).widgets[0].landscape.size).toEqual([2, 1]);

    const w = await page.locator(".wbox.selected .handle-w").boundingBox();
    const wc = { x: w!.x + w!.width / 2, y: w!.y + w!.height / 2 };
    await drawn(page, () => dragMouse(page, wc, { x: wc.x + stride, y: wc.y }));
    expect((await pageDoc(page)).widgets[0].landscape).toEqual({ at: [1, 0], size: [1, 1] });
  });

  test("arrow keys move the selection and Shift+arrows resize it", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#overlay").focus();
    await drawn(page, () => page.keyboard.press("ArrowRight"));
    await drawn(page, () => page.keyboard.press("ArrowDown"));
    expect((await pageDoc(page)).widgets[0].landscape.at).toEqual([1, 1]);
    await page.locator("#overlay").focus();
    await drawn(page, () => page.keyboard.press("Shift+ArrowRight"));
    expect((await pageDoc(page)).widgets[0].landscape.size).toEqual([3, 1]);
    // Off the edge: refused.
    for (let i = 0; i < 6; i++) await page.keyboard.press("ArrowRight");
    expect((await pageDoc(page)).widgets[0].landscape.at[0]).toBeLessThanOrEqual(5);
  });

  test("form edits go into the JSON and a bad value is named by path until it is fixed", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await field(page, "Label").fill("Shooter RPM");
    await field(page, "Source").fill("/Shooter/Speed");
    await field(page, "Unit").fill("rpm");
    await field(page, "Decimals").selectOption("3");
    let w = (await pageDoc(page)).widgets[0];
    expect(w).toMatchObject({ label: "Shooter RPM", topic: "/Shooter/Speed", unit: "rpm", decimals: 3 });

    await field(page, "Label").fill("");
    await expect(verdict(page)).toContainText("widgets[0].label");
    await expect(page.locator("#widget-form .field-error:not(:empty)").first()).toContainText("at least 1 byte");
    await expect(page.locator(".wbox.invalid")).toHaveCount(1);
    await expect(page.locator(".wlist-item.invalid")).toHaveCount(1);
    await field(page, "Label").fill("Speed");
    await expect(verdict(page)).toContainText("Valid");
    w = (await pageDoc(page)).widgets[0];
    expect(w.label).toBe("Speed");
  });

  test("only the fields a kind takes are offered, and changing the type changes them", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "boolean");
    await expect(field(page, "Invert")).toBeVisible();
    await expect(field(page, "Decimals")).toHaveCount(0);
    await field(page, "Type").selectOption("number_bar");
    await expect(field(page, "Minimum")).toBeVisible();
    await expect(field(page, "Invert")).toHaveCount(0);
    expect((await pageDoc(page)).widgets[0]).toMatchObject({ type: "number_bar", min: 0, max: 100, decimals: 0 });
    await field(page, "Type").selectOption("can_status");
    await expect(field(page, "Source")).toHaveCount(0);
    expect((await pageDoc(page)).widgets[0].topic).toBeUndefined();
    await expect(verdict(page)).toContainText("Valid");
  });

  test("a topic over the kind's limit is reported and counted", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "command_button");
    await field(page, "Source").fill("/" + "a".repeat(60));
    await expect(verdict(page)).toContainText("widgets[0].topic");
    await expect(page.locator("#widget-form .counter.over")).toHaveCount(1);
  });

  test("the grids are fixed: 8 x 4 landscape and 4 x 8 portrait, with no way to change them", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await expect(page.locator("#page-form select")).toHaveCount(0);
    await expect(page.locator("#page-form input[type=number]")).toHaveCount(1); // the page's order, nothing else
    const doc = await pageDoc(page);
    expect(doc.landscape.grid).toEqual([8, 4]);
    expect(doc.portrait).toEqual({ grid: [4, 8] });
    expect(doc.widgets[0].portrait).toBeDefined();
    await expect(page.locator("#overlay .gcell")).toHaveCount(32);
    await page.locator("#tab-portrait").click();
    await expect(page.locator("#overlay .gcell")).toHaveCount(32);
  });

  test("the cells are about the same shape in both holds", async ({ page }) => {
    await openBuilder(page);
    const shape = async () => {
      const b = await page.locator("#overlay .gcell").first().boundingBox();
      return { w: b!.width, h: b!.height };
    };
    const land = await shape();
    await drawn(page, () => page.locator("#tab-portrait").click().then(() => addWidget(page, "numeric")));
    const port = await shape();
    // Landscape's cell turned a quarter is portrait's, give or take the gaps; both are close to square.
    expect(Math.abs(land.w / land.h - port.h / port.w)).toBeLessThan(0.25);
    for (const c of [land, port]) expect(Math.max(c.w, c.h) / Math.min(c.w, c.h)).toBeLessThan(1.4);
  });
});
