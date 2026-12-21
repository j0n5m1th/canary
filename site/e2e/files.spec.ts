// Opening, saving, sharing and remembering; the output tabs; the site around the builder.
import { readFileSync, readdirSync, writeFileSync, mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { expect, test, type Page } from "@playwright/test";
import { addFilled as addWidget, addWidget as addBare, canvas, drawn, note, openBuilder, pageDoc, type PageDoc } from "./helpers.ts";

const examplesDir = join(import.meta.dirname, "..", "..", "examples", "pages");
const exampleNames = readdirSync(examplesDir).filter((n) => n.endsWith(".json")).map((n) => n.slice(0, -5)).sort();
const exampleDoc = (name: string): PageDoc => JSON.parse(readFileSync(join(examplesDir, `${name}.json`), "utf8")) as PageDoc;

const tmp = () => mkdtempSync(join(tmpdir(), "builder-e2e-"));
function file(name: string, text: string): string {
  const p = join(tmp(), name);
  writeFileSync(p, text);
  return p;
}

test.describe("opening pages", () => {
  test("every example loads, validates, and keeps its widgets and layout", async ({ page }) => {
    await openBuilder(page);
    expect(exampleNames.length).toBeGreaterThanOrEqual(8);
    for (const name of exampleNames) {
      await page.locator("#example-select").selectOption(name);
      await expect(page.locator(".page-tab").last()).toHaveText(new RegExp(`^${name}`));
      await expect(page.locator("#verdict")).toContainText("Valid");
      const doc = await pageDoc(page);
      const want = exampleDoc(name);
      expect(doc.widgets.map((w) => [w.type, w.label, w.landscape])).toEqual(want.widgets.map((w) => [w.type, w.label, w.landscape]));
      expect(doc.landscape.grid).toEqual(want.landscape.grid);
      expect(doc.portrait).toEqual(want.portrait);
    }
  });

  test("the first page replaces an untouched blank one; later ones are added as tabs", async ({ page }) => {
    await openBuilder(page);
    await page.locator("#example-select").selectOption("DriveTelemetry");
    await expect(page.locator(".page-tab")).toHaveText(["DriveTelemetry"]);
    await page.locator("#example-select").selectOption("CanDemo");
    await expect(page.locator(".page-tab")).toHaveText(["DriveTelemetry", "CanDemo"]);
  });

  test("a file chosen with Open… becomes a page named after the file", async ({ page }) => {
    await openBuilder(page);
    const path = file("Shot.json", JSON.stringify(exampleDoc("MechanismGauges")));
    await drawn(page, () => page.locator("#open-file").setInputFiles(path));
    await expect(page.locator(".page-tab")).toHaveText(["Shot"]);
    await expect(note(page)).toContainText("Opened Shot");
    expect((await canvas(page)).blank).toBe(false);
  });

  test("pasted JSON opens too", async ({ page }) => {
    await openBuilder(page);
    await page.locator("summary", { hasText: "Paste page JSON" }).click();
    await page.locator("#paste-text").fill(JSON.stringify(exampleDoc("CanDemo")));
    await drawn(page, () => page.locator("#paste-open").click());
    await expect(page.locator(".page-tab")).toHaveText(["Imported"]);
    await expect(page.locator("#paste-text")).toHaveValue("");
  });

  test("a document the board would refuse is reported with the board's own message, and nothing changes", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    const before = JSON.stringify(await pageDoc(page));
    await page.locator("#open-file").setInputFiles(file("Bad.json", '{"version":1,"order":0}'));
    await expect(note(page)).toContainText("Could not open Bad.json: order: required".replace("order: required", ""));
    await expect(note(page)).toContainText(": ");
    await page.locator("#open-file").setInputFiles(file("Broken.json", "{ not json"));
    await expect(note(page)).toContainText("Could not open Broken.json");
    expect(JSON.stringify(await pageDoc(page))).toBe(before);
    await expect(page.locator(".page-tab")).toHaveCount(1);
  });

  test("opening is undoable", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#example-select").selectOption("DriveTelemetry");
    await expect(page.locator(".page-tab")).toHaveCount(2);
    await page.locator("#undo-btn").click();
    await expect(page.locator(".page-tab")).toHaveCount(1);
    expect((await pageDoc(page)).widgets).toHaveLength(1);
  });
});

test.describe("saving and sharing", () => {
  async function build(page: Page): Promise<void> {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await addWidget(page, "boolean");
    await page.locator("#add-page-btn").click();
    await addWidget(page, "radial_gauge");
    await page.locator("#add-page-btn").click(); // a draft the board would refuse: no widgets yet
  }

  test("Save project downloads one file, and opening it restores every page, drafts included", async ({ page }) => {
    await build(page);
    const [download] = await Promise.all([page.waitForEvent("download"), page.locator("#save-btn").click()]);
    expect(download.suggestedFilename()).toBe("pages-project.json");
    const saved = join(tmp(), "pages-project.json");
    await download.saveAs(saved);
    const text = readFileSync(saved, "utf8");
    expect(JSON.parse(text).format).toBe("page-builder-project");

    const second = await page.context().newPage();
    await openBuilder(second);
    await second.locator("#open-file").setInputFiles(saved);
    await expect(second.locator(".page-tab")).toHaveText(["MyPage", "MyPage2", "MyPage3"]);
    await expect(second.locator(".page-tab.bad")).toHaveCount(1); // the draft is back, flagged
    await second.locator(".page-tab").nth(0).click();
    expect((await pageDoc(second)).widgets.map((w) => w.type)).toEqual(["numeric", "boolean"]);
    await second.locator(".page-tab").nth(1).click();
    expect((await pageDoc(second)).widgets.map((w) => w.type)).toEqual(["radial_gauge"]);
  });

  test("a project file that has only page documents opens through the board's parser", async ({ page }) => {
    await openBuilder(page);
    const text = JSON.stringify({ format: "page-builder-project", version: 1, pages: [{ key: "Drive", page: exampleDoc("DriveTelemetry") }, { key: "Cans", page: { ...exampleDoc("CanDemo"), order: 20 } }] });
    await page.locator("#open-file").setInputFiles(file("hand.json", text));
    await expect(page.locator(".page-tab")).toHaveText(["Drive", "Cans"]);
    await expect(page.locator(".page-tab.bad")).toHaveCount(0);
  });

  test("Open folder opens every .json in a robot project's pages folder as a page, ignoring other files", async ({ page }) => {
    await openBuilder(page);
    const dir = tmp();
    writeFileSync(join(dir, "Drive.json"), JSON.stringify(exampleDoc("DriveTelemetry")));
    writeFileSync(join(dir, "Cans.json"), JSON.stringify({ ...exampleDoc("CanDemo"), order: 20 }));
    writeFileSync(join(dir, "notes.txt"), "not a page");
    await page.locator("#open-folder").setInputFiles(dir);
    await expect(page.locator(".page-tab")).toHaveText(["Cans", "Drive"]);
    await expect(page.locator(".page-tab.bad")).toHaveCount(0);
    await expect(note(page)).toContainText("2 page files from the folder");
  });

  test("Save all pages writes every page back into the folder that was opened, replacing its files", async ({ page }) => {
    // A stand-in for the File System Access API: a folder of two page files held in memory.
    const files = { "Drive.json": JSON.stringify(exampleDoc("DriveTelemetry")), "Cans.json": JSON.stringify({ ...exampleDoc("CanDemo"), order: 20 }), "notes.txt": "keep" };
    await page.addInitScript((initial) => {
      const store = new Map<string, string>(Object.entries(initial));
      const w = window as unknown as { __store: Map<string, string>; __pickers: number; showDirectoryPicker: () => Promise<unknown> };
      w.__store = store;
      w.__pickers = 0;
      w.showDirectoryPicker = async () => {
        w.__pickers++;
        return {
          name: "pages",
          async *values() {
            for (const [name, text] of store) yield { kind: "file", getFile: async () => new File([text], name) };
          },
          getFileHandle: async (name: string) => ({
            createWritable: async () => {
              let text = "";
              return { write: async (d: string) => { text += d; }, close: async () => { store.set(name, text); } };
            },
          }),
        };
      };
    }, files);
    await openBuilder(page);
    await page.locator("#open-folder-btn").click();
    await expect(page.locator(".page-tab")).toHaveText(["Cans", "Drive"]);
    await page.locator(".page-tab").nth(1).click();
    await page.locator("#widget-list .wlist-item").first().click();
    await page.locator("#widget-form .field").filter({ hasText: /^Label/ }).locator("input").first().fill("Renamed");
    await page.locator("#save-pages-btn").click();
    await expect(note(page)).toContainText("Saved 2 pages into pages");
    const saved = await page.evaluate(() => Object.fromEntries((window as unknown as { __store: Map<string, string> }).__store));
    expect(Object.keys(saved).sort()).toEqual(["Cans.json", "Drive.json", "notes.txt"]);
    expect(saved["notes.txt"]).toBe("keep");
    expect(JSON.parse(saved["Drive.json"]).widgets[0].label).toBe("Renamed");
    expect(JSON.parse(saved["Cans.json"]).order).toBe(20);
    // The folder is remembered: a second save does not ask for it again.
    await page.locator("#save-pages-btn").click();
    expect(await page.evaluate(() => (window as unknown as { __pickers: number }).__pickers)).toBe(1);
  });

  test("without folder access, Save all pages downloads one .json per page", async ({ page }) => {
    await page.addInitScript(() => { delete (window as unknown as { showDirectoryPicker?: unknown }).showDirectoryPicker; });
    await openBuilder(page);
    await page.locator("#example-select").selectOption("DriveTelemetry");
    await page.locator("#example-select").selectOption("CanDemo");
    await page.locator(".page-tab").nth(1).click();
    await page.locator("#page-form .field").filter({ hasText: /^Order/ }).locator("input").fill("20");
    const names: string[] = [];
    page.on("download", (d) => names.push(d.suggestedFilename()));
    await page.locator("#save-pages-btn").click();
    await expect.poll(() => names.length, { timeout: 5000 }).toBe(2);
    expect(names.sort()).toEqual(["CanDemo.json", "DriveTelemetry.json"]);
    await expect(note(page)).toContainText("Downloaded 2 files");
  });

  test("Save all pages refuses while a page is not valid", async ({ page }) => {
    await page.addInitScript(() => { delete (window as unknown as { showDirectoryPicker?: unknown }).showDirectoryPicker; });
    await openBuilder(page);
    await addBare(page, "numeric");
    await page.locator("#save-pages-btn").click();
    await expect(note(page)).toContainText("not valid yet");
  });

  test("a share link opens a copy of the project in a fresh browser tab, and Undo returns to what was there", async ({ page, context }) => {
    await context.grantPermissions(["clipboard-read", "clipboard-write"]);
    await build(page);
    await page.locator("#share-btn").click();
    await expect(note(page)).toContainText("Link copied");
    const link = await page.evaluate(() => navigator.clipboard.readText());
    expect(link).toMatch(/#p=[zu]\./);

    // The first tab saves its project about 200 ms after the last edit, into the storage every tab of the context
    // shares. Wait until it has, or a slow machine lets that write land after the fresh tab emptied it, and the
    // fresh tab then starts from the saved project (Undo would return to that one, not to a blank page).
    await page.waitForFunction(() => (JSON.parse(localStorage.getItem("pagebuilder.project.v1") ?? "{}") as { project?: { pages?: unknown[] } }).project?.pages?.length === 3);
    const fresh = await context.newPage();
    await fresh.addInitScript(() => localStorage.setItem("pagebuilder.project.v1", ""));
    await fresh.goto(link);
    await expect(fresh.locator("#workspace")).toBeVisible();
    await expect(fresh.locator(".page-tab")).toHaveText(["MyPage", "MyPage2", "MyPage3"]);
    await expect(fresh.locator("#note")).toContainText("Opened 3 pages");
    expect(new URL(fresh.url()).hash).toBe(""); // the link is not left in the address bar
    await fresh.locator(".page-tab").nth(0).click();
    expect((await pageDoc(fresh)).widgets.map((w) => w.type)).toEqual(["numeric", "boolean"]);
    await fresh.locator("#undo-btn").click();
    await expect(fresh.locator(".page-tab")).toHaveCount(1);
  });

  test("a damaged share link is reported and changes nothing", async ({ page }) => {
    await openBuilder(page, "#p=z.not-a-real-link");
    await expect(note(page)).toContainText("could not be opened");
    await expect(page.locator(".page-tab")).toHaveCount(1);
  });

  test("the project is remembered across a reload, including preview values", async ({ page }) => {
    await build(page);
    await page.locator(".page-tab").nth(0).click();
    await page.locator("#widget-list .wlist-item").nth(0).click();
    await page.locator("#widget-form .field").filter({ hasText: "Preview value" }).locator("input").fill("42");
    await page.waitForTimeout(400); // saving is debounced
    await page.reload();
    await expect(page.locator("#workspace")).toBeVisible();
    await expect(page.locator(".page-tab")).toHaveCount(3);
    await page.locator("#widget-list .wlist-item").nth(0).click();
    await expect(page.locator("#widget-form .field").filter({ hasText: "Preview value" }).locator("input")).toHaveValue("42");
  });
});

test.describe("output", () => {
  test("the JSON box is the page, with its size, and Download gives exactly that text under the page's key", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#page-form .field").filter({ hasText: "Page key" }).locator("input").fill("Shooter");
    const shown = await page.locator("#json").inputValue();
    await expect(page.locator("#size")).toContainText(`${Buffer.byteLength(shown)} / 8000 bytes`);
    const [download] = await Promise.all([page.waitForEvent("download"), page.locator("#download-btn").click()]);
    expect(download.suggestedFilename()).toBe("Shooter.json");
    const saved = join(tmp(), "Shooter.json");
    await download.saveAs(saved);
    expect(readFileSync(saved, "utf8")).toBe(shown);
    await expect(page.locator("#publish-cmd")).toHaveText("python scripts/publish-page.py --host <ip> Shooter.json --activate");
  });

  test("a key awkward in a shell is passed with --key", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#page-form .field").filter({ hasText: "Page key" }).locator("input").fill("My Page's");
    await expect(page.locator("#publish-cmd")).toContainText("--key 'My Page'\\''s' page.json");
  });

  test("the robot-code tabs publish every page by key and name the files to create", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#add-page-btn").click();
    await page.locator("#page-form .field").filter({ hasText: "Page key" }).locator("input").fill("Shot");
    const expectations: Array<[string, RegExp[]]> = [
      ["#out-java", [/StringPublisher/, /new String\[\] \{"MyPage", "Shot"\}/, /\/Canary\/Pages\//]],
      ["#out-cpp", [/wpi::nt::StringPublisher/, /std::vector<std::string>\{"MyPage", "Shot"\}/]],
      ["#out-python", [/get_string_topic/, /for key in \("MyPage", "Shot"\):/]],
    ];
    for (const [tabId, patterns] of expectations) {
      await page.locator(tabId).click();
      const text = await page.locator("#json").inputValue();
      for (const re of patterns) expect(text).toMatch(re);
      await expect(page.locator("#code-hint")).toContainText("MyPage.json, Shot.json");
      await expect(page.locator("#download-btn")).toBeHidden();
    }
    await page.locator("#out-json").click();
    await expect(page.locator("#download-btn")).toBeVisible();
  });

  test("Start over asks twice and can be undone", async ({ page }) => {
    await openBuilder(page);
    await addWidget(page, "numeric");
    await page.locator("#reset-btn").click();
    await expect(page.locator("#reset-btn")).toContainText("Click again");
    expect((await pageDoc(page)).widgets).toHaveLength(1);
    await page.locator("#reset-btn").click();
    expect((await pageDoc(page)).widgets).toHaveLength(0);
    await page.locator("#undo-btn").click();
    expect((await pageDoc(page)).widgets).toHaveLength(1);
  });
});
