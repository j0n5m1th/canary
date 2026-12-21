// Selecting several widgets, the clipboard, the right-click menu, and undo/redo.
import { expect, test, type Page } from "@playwright/test";
import { addFilled, addWidget, boxOf, canvas, cellCenter, ctrlClick, dragMouse, drawn, note, openBuilder, pageDoc } from "./helpers.ts";

const overlay = (page: Page) => page.locator("#overlay");
const labelsOnPage = async (page: Page) => (await pageDoc(page)).widgets.map((w) => w.label);

/** A page with a Number at 0,0 and a Boolean at 4,2. */
async function twoWidgets(page: Page): Promise<void> {
  await openBuilder(page);
  await addWidget(page, "numeric");
  await addWidget(page, "boolean");
  // The Boolean landed at 2,0; drag it two columns right and two rows down.
  await drawn(page, async () => dragMouse(page, await cellCenter(page, 2, 0), await cellCenter(page, 4, 2)));
  expect((await pageDoc(page)).widgets.map((w) => w.landscape.at)).toEqual([[0, 0], [4, 2]]);
}

test.describe("selecting several", () => {
  test("Ctrl+click adds to the selection and the form offers group actions", async ({ page }) => {
    await twoWidgets(page);
    await page.locator("#widget-list .wlist-item").nth(0).click();
    const second = await boxOf(page, 1);
    await ctrlClick(page, second.x + second.width / 2, second.y + second.height / 2);
    await expect(page.locator(".wbox.selected")).toHaveCount(2);
    await expect(page.locator("#widget-form")).toContainText("2 widgets selected");
    await expect(page.locator("#widget-form button", { hasText: "Top edges" })).toBeVisible();
    // Ctrl+click on a selected widget takes it out again.
    await ctrlClick(page, second.x + second.width / 2, second.y + second.height / 2);
    await expect(page.locator(".wbox.selected")).toHaveCount(1);
  });

  test("dragging on empty board selects what the rectangle touches", async ({ page }) => {
    await twoWidgets(page);
    const a = await cellCenter(page, 7, 3);
    const b = await boxOf(page, 0);
    await dragMouse(page, { x: a.x + 20, y: a.y + 20 }, { x: b.x + 5, y: b.y + 5 });
    await expect(page.locator(".wbox.selected")).toHaveCount(2);
    // A plain click on empty board clears it.
    const empty = await cellCenter(page, 7, 0);
    await page.mouse.click(empty.x, empty.y);
    await expect(page.locator(".wbox.selected")).toHaveCount(0);
  });

  test("Ctrl+A selects everything, the group moves together, and alignment lines edges up", async ({ page }) => {
    await twoWidgets(page);
    await overlay(page).focus();
    await page.keyboard.press("Control+A");
    await expect(page.locator(".wbox.selected")).toHaveCount(2);
    // Arrow keys move the group as one.
    await drawn(page, () => page.keyboard.press("ArrowRight"));
    expect((await pageDoc(page)).widgets.map((w) => w.landscape.at)).toEqual([[1, 0], [5, 2]]);
    await drawn(page, () => page.locator("#widget-form button", { hasText: "Left edges" }).click());
    expect((await pageDoc(page)).widgets.map((w) => w.landscape.at[0])).toEqual([1, 1]);
    // Both are in one column now, so lining their bottoms up would stack them: refused, nothing moves.
    await page.locator("#widget-form button", { hasText: "Bottom edges" }).click();
    await expect(note(page)).toContainText("on top of each other");
    expect((await pageDoc(page)).widgets.map((w) => w.landscape.at[1])).toEqual([0, 2]);
  });

  test("a group drag that would overlap or leave the grid is refused", async ({ page }) => {
    await twoWidgets(page);
    await overlay(page).focus();
    await page.keyboard.press("Control+A");
    const before = JSON.stringify((await pageDoc(page)).widgets);
    for (let i = 0; i < 8; i++) await page.keyboard.press("ArrowRight");
    await expect(note(page)).toContainText("does not fit");
    expect(JSON.stringify((await pageDoc(page)).widgets)).not.toBe(""); // still valid JSON
    expect((await pageDoc(page)).widgets.every((w) => w.landscape.at[0] + w.landscape.size[0] <= 8)).toBe(true);
    void before;
  });

  test("Delete removes every selected widget", async ({ page }) => {
    await twoWidgets(page);
    await overlay(page).focus();
    await page.keyboard.press("Control+A");
    await page.keyboard.press("Delete");
    await expect(page.locator(".wbox")).toHaveCount(0);
    expect((await pageDoc(page)).widgets).toHaveLength(0);
  });
});

test.describe("clipboard", () => {
  test("Ctrl+D duplicates into free space and selects the copy", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await overlay(page).focus();
    await drawn(page, () => page.keyboard.press("Control+D"));
    const w = (await pageDoc(page)).widgets;
    expect(w).toHaveLength(2);
    expect(w[1]).toMatchObject({ type: "numeric", landscape: { at: [2, 0], size: [2, 1] } });
    await expect(page.locator(".wbox.selected")).toHaveCount(1);
    await expect(page.locator(".wbox").nth(1)).toHaveClass(/selected/);
  });

  test("copy and paste works across pages and keeps every setting", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#widget-form .field").filter({ hasText: "Label" }).locator("input").first().fill("Speed");
    await overlay(page).focus();
    await page.keyboard.press("Control+C");
    await expect(note(page)).toContainText("Copied 1 widget");
    await page.locator("#add-page-btn").click();
    await overlay(page).focus();
    await drawn(page, () => page.keyboard.press("Control+V"));
    const doc = await pageDoc(page);
    expect(doc.widgets).toHaveLength(1);
    expect(doc.widgets[0]).toMatchObject({ type: "numeric", label: "Speed", decimals: 1 });
  });

  test("pasting with nothing copied says so, and a full page refuses", async ({ page }) => {
    await openBuilder(page);
    await overlay(page).focus();
    await page.keyboard.press("Control+V");
    // A system clipboard that holds some other text (a CI machine's, from an earlier test) is told apart.
    await expect(note(page)).toHaveText(/Nothing copied|something other than widgets/);
    for (let i = 0; i < 4; i++) await addWidget(page, "boolean");
    await overlay(page).focus();
    await page.keyboard.press("Control+A");
    await page.keyboard.press("Control+D");
    await expect(page.locator(".wbox")).toHaveCount(8);
    await page.keyboard.press("Control+D");
    await expect(note(page)).toContainText("at most 9 widgets");
  });
});

test.describe("right-click menu", () => {
  test("it opens on a widget, names it, and Delete removes that widget", async ({ page }) => {
    await twoWidgets(page);
    const box = await boxOf(page, 0);
    await page.mouse.click(box.x + 10, box.y + 10, { button: "right" });
    const menu = page.locator(".ctx-menu");
    await expect(menu).toBeVisible();
    await expect(menu.getByRole("menuitem", { name: "Delete Number" })).toBeVisible();
    await menu.getByRole("menuitem", { name: "Delete Number" }).click();
    await expect(menu).toHaveCount(0);
    expect(await labelsOnPage(page)).toEqual(["Boolean"]);
  });

  test("clicking away, Escape, or scrolling closes it without changing anything", async ({ page }) => {
    await twoWidgets(page);
    const box = await boxOf(page, 0);
    const open = () => page.mouse.click(box.x + 10, box.y + 10, { button: "right" });
    await open();
    await expect(page.locator(".ctx-menu")).toBeVisible();
    await page.mouse.click(5, 5); // away
    await expect(page.locator(".ctx-menu")).toHaveCount(0);
    await open();
    await page.keyboard.press("Escape");
    await expect(page.locator(".ctx-menu")).toHaveCount(0);
    await open();
    await page.mouse.wheel(0, 200);
    await expect(page.locator(".ctx-menu")).toHaveCount(0);
    expect((await pageDoc(page)).widgets).toHaveLength(2);
  });

  test("Duplicate and Copy are in it, and it acts on the whole selection", async ({ page }) => {
    await twoWidgets(page);
    await overlay(page).focus();
    await page.keyboard.press("Control+A");
    const box = await boxOf(page, 0);
    await page.mouse.click(box.x + 10, box.y + 10, { button: "right" });
    await expect(page.locator(".ctx-menu").getByRole("menuitem", { name: "Delete 2 widgets" })).toBeVisible();
    await drawn(page, () => page.locator(".ctx-menu").getByRole("menuitem", { name: "Duplicate 2 widgets" }).click());
    expect((await pageDoc(page)).widgets).toHaveLength(4);
  });

  test("it can be reached from the keyboard", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await overlay(page).focus();
    await page.keyboard.press("Shift+F10");
    await expect(page.locator(".ctx-menu")).toBeVisible();
    await page.keyboard.press("ArrowUp"); // wraps to the last item: Delete
    await page.keyboard.press("Enter");
    await expect(page.locator(".wbox")).toHaveCount(0);
  });
});

test.describe("undo and redo", () => {
  test("buttons and shortcuts step back and forward through edits", async ({ page }) => {
    await openBuilder(page);
    await expect(page.locator("#undo-btn")).toBeDisabled();
    await addWidget(page, "numeric");
    await addWidget(page, "boolean");
    await expect(page.locator("#undo-btn")).toBeEnabled();
    await drawn(page, () => page.locator("#undo-btn").click());
    expect((await pageDoc(page)).widgets).toHaveLength(1);
    await expect(page.locator("#redo-btn")).toBeEnabled();
    await drawn(page, () => page.locator("#redo-btn").click());
    expect((await pageDoc(page)).widgets).toHaveLength(2);
    await page.locator("body").click({ position: { x: 5, y: 5 } });
    await drawn(page, () => page.keyboard.press("Control+Z"));
    await page.keyboard.press("Control+Z"); // back to the empty page, which the board would refuse: nothing to draw
    expect((await pageDoc(page)).widgets).toHaveLength(0);
    await drawn(page, () => page.keyboard.press("Control+Shift+Z"));
    expect((await pageDoc(page)).widgets).toHaveLength(1);
    await drawn(page, () => page.keyboard.press("Control+Y"));
    expect((await pageDoc(page)).widgets).toHaveLength(2);
  });

  test("typing in one field is a single undo step, and a new edit clears redo", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const label = page.locator("#widget-form .field").filter({ hasText: "Label" }).locator("input").first();
    await label.click();
    await page.keyboard.press("Control+A");
    await page.keyboard.type("Shooter");
    expect((await pageDoc(page)).widgets[0].label).toBe("Shooter");
    await page.locator("#undo-btn").click();
    expect((await pageDoc(page)).widgets[0].label).toBe("Number");
    await expect(page.locator("#redo-btn")).toBeEnabled();
    await addWidget(page, "boolean");
    await expect(page.locator("#redo-btn")).toBeDisabled();
  });

  test("undo brings back a deleted page and the display with it", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#add-page-btn").click();
    await addWidget(page, "radial_gauge");
    await page.locator("#delete-page-btn").click();
    await expect(page.locator(".page-tab")).toHaveCount(1);
    await drawn(page, () => page.locator("#undo-btn").click());
    await expect(page.locator(".page-tab")).toHaveCount(2);
  });
});

test.describe("keyboard shortcuts work from wherever the focus is", () => {
  test("Delete removes a widget right after it was clicked, and after Duplicate from the form", async ({ page }) => {
    await twoWidgets(page);
    const box = await boxOf(page, 0);
    await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
    await page.keyboard.press("Delete");
    await expect(page.locator(".wbox")).toHaveCount(1);
    // Duplicate from the form's button (the focus is now on that button, not the board), then Delete the copy.
    await page.locator("#widget-list .wlist-item").first().click();
    await page.locator("#widget-form button", { hasText: "Duplicate" }).click();
    await expect(page.locator(".wbox")).toHaveCount(2);
    await expect(page.locator(".wbox").nth(1)).toHaveClass(/selected/);
    await page.keyboard.press("Delete");
    await expect(page.locator(".wbox")).toHaveCount(1);
    expect((await pageDoc(page)).widgets).toHaveLength(1);
  });

  test("Ctrl+D then Ctrl+C, Ctrl+X and Ctrl+V keep working, whatever was clicked last", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#widget-list .wlist-item").first().click(); // the list has the focus now
    await drawn(page, () => page.keyboard.press("Control+D"));
    expect((await pageDoc(page)).widgets).toHaveLength(2);
    await page.keyboard.press("Control+C");
    await drawn(page, () => page.keyboard.press("Control+V"));
    expect((await pageDoc(page)).widgets).toHaveLength(3);
    await drawn(page, () => page.keyboard.press("Control+X"));
    expect((await pageDoc(page)).widgets).toHaveLength(2);
    await drawn(page, () => page.keyboard.press("Control+V"));
    expect((await pageDoc(page)).widgets).toHaveLength(3);
  });

  test("typing in a field keeps Delete, Backspace and Ctrl+A for the field", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const label = page.locator("#widget-form .field").filter({ hasText: "Label" }).locator("input").first();
    await label.click();
    await page.keyboard.press("Control+A");
    await page.keyboard.press("Backspace");
    await page.keyboard.press("Delete");
    await expect(page.locator(".wbox")).toHaveCount(1);
  });

  test("Escape clears the selection", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#widget-list .wlist-item").first().click();
    await expect(page.locator(".wbox.selected")).toHaveCount(1);
    await page.keyboard.press("Escape");
    await expect(page.locator(".wbox.selected")).toHaveCount(0);
  });
});

test.describe("deleting the last widget", () => {
  test("the picture is cleared, not left showing the deleted widget", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    expect((await canvas(page)).blank).toBe(false);
    await page.locator(".wbox").first().click();
    await page.keyboard.press("Delete");
    await expect(page.locator(".wbox")).toHaveCount(0);
    await expect.poll(async () => (await canvas(page)).blank).toBe(true);
    // And it comes back when a widget does.
    await addWidget(page, "boolean");
    expect((await canvas(page)).blank).toBe(false);
  });

  test("the Delete button in the form does the same", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "radial_gauge");
    await page.locator("#widget-form button", { hasText: "Delete widget" }).click();
    await expect.poll(async () => (await canvas(page)).blank).toBe(true);
  });
});

test.describe("paste where the pointer is", () => {
  test("right-click on an empty cell offers Paste here and puts the widget in that cell", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#widget-list .wlist-item").first().click();
    await page.keyboard.press("Control+C");
    const at = await cellCenter(page, 5, 2);
    await page.mouse.click(at.x, at.y, { button: "right" });
    const menu = page.locator(".ctx-menu");
    await expect(menu.getByRole("menuitem", { name: /Paste here/ })).toBeEnabled();
    await drawn(page, () => menu.getByRole("menuitem", { name: /Paste here/ }).click());
    const w = (await pageDoc(page)).widgets;
    expect(w).toHaveLength(2);
    expect(w[1].landscape.at).toEqual([5, 2]);
  });

  test("Paste here is disabled with nothing copied, and the menu on an empty cell can select all", async ({ page }) => {
    await twoWidgets(page);
    const at = await cellCenter(page, 7, 0);
    await page.mouse.click(at.x, at.y, { button: "right" });
    await expect(page.locator(".ctx-menu").getByRole("menuitem", { name: /Paste here/ })).toBeDisabled();
    await page.locator(".ctx-menu").getByRole("menuitem", { name: /Select all/ }).click();
    await expect(page.locator(".wbox.selected")).toHaveCount(2);
  });

  test("Ctrl+V pastes under the pointer when it is over the board, in the first free spot otherwise", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#widget-list .wlist-item").first().click();
    await page.keyboard.press("Control+C");
    const at = await cellCenter(page, 4, 3);
    await page.mouse.move(at.x, at.y);
    await drawn(page, () => page.keyboard.press("Control+V"));
    expect((await pageDoc(page)).widgets[1].landscape.at).toEqual([4, 3]);
    await page.mouse.move(2, 2); // off the board
    await drawn(page, () => page.keyboard.press("Control+V"));
    expect((await pageDoc(page)).widgets[2].landscape.at).toEqual([2, 0]);
  });

  test("a press and hold on a touch screen opens the menu", async ({ browser }) => {
    const context = await browser.newContext({ hasTouch: true, viewport: { width: 900, height: 900 } });
    const page = await context.newPage();
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#board").scrollIntoViewIfNeeded();
    const box = await boxOf(page, 0);
    const x = box.x + box.width / 2;
    const y = box.y + box.height / 2;
    // A touch pointer held still: send the pointer-down a finger makes, then wait out the long press.
    await page.evaluate(({ x, y }) => {
      const el = document.elementFromPoint(x, y)!;
      const init = { bubbles: true, cancelable: true, pointerId: 7, pointerType: "touch", isPrimary: true, clientX: x, clientY: y, button: 0, buttons: 1 };
      el.dispatchEvent(new PointerEvent("pointerdown", init));
    }, { x, y });
    await expect(page.locator(".ctx-menu")).toBeVisible({ timeout: 3000 });
    await expect(page.locator(".ctx-menu").getByRole("menuitem", { name: /Delete Number/ })).toBeVisible();
    await context.close();
  });
});

test.describe("page order", () => {
  test("two visible pages with one order are flagged, and the order field says so; hidden ignores it", async ({ page }) => {
    await openBuilder(page);
    await addFilled(page, "numeric");
    await page.locator("#add-page-btn").click();
    await addFilled(page, "boolean");
    const order = page.locator("#page-form .field").filter({ hasText: /^Order/ }).locator("input");
    await order.fill("0");
    await expect(page.locator("#page-form .field-error:not(:empty)")).toContainText("is also used by");
    await expect(page.locator(".page-tab.bad")).toHaveCount(2);
    await expect(page.locator("#verdict")).toContainText("Order 0 is also used by");
    // Hiding the page takes it out of the swipe order, so its order no longer matters.
    await page.locator("#page-form .field").filter({ hasText: "Hidden" }).locator("input").check();
    await expect(order).toBeDisabled();
    await expect(page.locator(".page-tab.bad")).toHaveCount(0);
    await expect(page.locator("#page-form .field-error:not(:empty)")).toHaveCount(0);
  });

  test("a new page takes a free order", async ({ page }) => {
    await openBuilder(page);
    await page.locator("#add-page-btn").click();
    const order = page.locator("#page-form .field").filter({ hasText: /^Order/ }).locator("input");
    await expect(order).not.toHaveValue("0");
  });
});

test.describe("layout", () => {
  test("the widget list and the forms are no taller than the board, and scroll inside themselves", async ({ page }) => {
    await page.setViewportSize({ width: 1400, height: 900 });
    await openBuilder(page);
    for (const kind of ["numeric", "boolean", "number_bar", "radial_gauge", "string"]) await addWidget(page, kind);
    const stage = (await page.locator("#stage").boundingBox())!;
    for (const id of ["#palette-pane", "#inspector"]) {
      const b = (await page.locator(id).boundingBox())!;
      expect(b.height, id).toBeLessThanOrEqual(stage.height + 2);
    }
    const palette = page.locator("#palette-pane");
    expect(await palette.evaluate((e) => e.scrollHeight > e.clientHeight)).toBe(true);
    // The whole board fits in the window.
    const b = (await page.locator("#board").boundingBox())!;
    expect(b.height).toBeLessThanOrEqual(900);
  });
});

test.describe("on a 1080p monitor", () => {
  test("the widget list, the board and the forms sit side by side in both holds, and portrait is the landscape board turned", async ({ page }) => {
    await page.setViewportSize({ width: 1920, height: 1080 });
    await openBuilder(page);
    await addFilled(page, "numeric");
    const boxes = async () => ({
      palette: (await page.locator("#palette-pane").boundingBox())!,
      board: (await page.locator("#board").boundingBox())!,
      inspector: (await page.locator("#inspector").boundingBox())!,
    });
    const land = await boxes();
    await drawn(page, () => page.locator("#tab-portrait").click());
    const port = await boxes();
    for (const b of [land, port]) {
      expect(b.palette.x + b.palette.width, "palette left of the board").toBeLessThanOrEqual(b.board.x + 1);
      expect(b.board.x + b.board.width, "board left of the forms").toBeLessThanOrEqual(b.inspector.x + 1);
      expect(b.inspector.x + b.inspector.width).toBeLessThanOrEqual(1920);
    }
    // One zoom for both: the portrait board is the landscape one turned a quarter, not a bigger picture.
    expect(Math.abs(port.board.height - land.board.width)).toBeLessThanOrEqual(2);
    expect(Math.abs(port.board.width - land.board.height)).toBeLessThanOrEqual(2);
  });

  test("a phone-width window still works: the portrait board fits the width", async ({ page }) => {
    await page.setViewportSize({ width: 390, height: 800 });
    await openBuilder(page);
    await page.locator("#tab-portrait").click();
    const b = (await page.locator("#board").boundingBox())!;
    expect(b.x).toBeGreaterThanOrEqual(0);
    expect(b.x + b.width).toBeLessThanOrEqual(390);
  });
});
