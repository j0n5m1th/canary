import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { PALETTE, newWidget } from "../src/lib/builder/catalog.ts";
import { History } from "../src/lib/builder/history.ts";
import {
  GRIDS, addCopy, addWidget, alignWidgets, asPage, blankPage, blankProject, cellOf, clipboardText, flowCells, needsConversion, pageFromParsed,
  pasteWidgets, scaleCells, setCell, setCells, standardCells, widgetsFromClipboard, type Cell, type Page,
} from "../src/lib/builder/model.ts";
import {
  ORDER_LAST, addPage, classifyFile, decodeShare, duplicateKeys, encodeShare, nextOrder, orderClashes, projectFileText, removePage, uniqueKey,
} from "../src/lib/builder/project.ts";
import { serializePage } from "../src/lib/builder/serialize.ts";
import { growToMinimum, minimumText, tooSmall } from "../src/lib/builder/sizing.ts";
import { robotSnippet } from "../src/lib/builder/snippets.ts";
import { loadEngine, skipWasm } from "./pagebuilder_node.ts";

const repo = fileURLToPath(new URL("../..", import.meta.url));
const spec = (kind: string) => newWidget(PALETTE.find((p) => p.kind === kind)!);
const must = <T>(v: T | null): T => { assert.ok(v, "expected the edit to be accepted"); return v; };
const bigPage = (): Page => blankPage();

// ---- history ----

test("history: undo and redo walk the recorded states, and a new change clears redo", () => {
  const h = new History<number>();
  h.record(1); h.record(2);
  assert.equal(h.undo(3), 2);
  assert.equal(h.undo(2), 1);
  assert.equal(h.undo(1), null);
  assert.equal(h.redo(1), 2);
  h.record(2);
  assert.equal(h.canRedo, false);
});

test("history: quick edits with one key are one step; a pause or another key starts a new one", () => {
  let now = 0;
  const h = new History<string>(200, 1000, () => now);
  h.record("a", "label:1");
  now = 300; h.record("ab", "label:1");
  now = 600; h.record("abc", "label:1");
  assert.equal(h.undo("abcd"), "a", "three keystrokes undo as one");
  assert.equal(h.undo("a"), null);
  h.clear();
  h.record("x", "label:1");
  now = 5000; h.record("y", "label:1"); // the window passed
  assert.equal(h.undo("z"), "y");
  assert.equal(h.undo("y"), "x");
  h.clear();
  h.record("p", "label:1"); h.record("q", "topic:1");
  assert.equal(h.undo("r"), "q");
});

test("history: it keeps at most its limit", () => {
  const h = new History<number>(3);
  for (let i = 0; i < 10; i++) h.record(i);
  let n = 0; let cur = 99;
  for (let v = h.undo(cur); v !== null; v = h.undo(cur)) { cur = v; n++; }
  assert.equal(n, 3);
});

// ---- several widgets, copies, align ----

test("model: addCopy puts a copy at the first free spot in both layouts, and refuses when full", () => {
  const page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  const copied = must(addCopy(page, page.widgets[0], 8));
  assert.equal(copied.widgets.length, 2);
  assert.notEqual(copied.widgets[1].id, copied.widgets[0].id);
  assert.deepEqual(copied.widgets[1].landscape, { col: 2, row: 0, cols: 2, rows: 1 });
  assert.notDeepEqual(copied.widgets[1].portrait, copied.widgets[0].portrait);
  let full = bigPage();
  for (let i = 0; i < 8; i++) full = must(addWidget(full, spec("boolean"), "landscape", null, 8));
  assert.equal(addCopy(full, full.widgets[0], 8), null);
});

test("model: setCells moves a group together and refuses overlaps and the grid edge", () => {
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  page = must(addWidget(page, spec("numeric"), "landscape", { col: 2, row: 0 }, 8));
  const [a, b] = page.widgets;
  const shifted = must(setCells(page, "landscape", new Map([[a.id, { col: 1, row: 1, cols: 2, rows: 1 }], [b.id, { col: 3, row: 1, cols: 2, rows: 1 }]])));
  assert.deepEqual(cellOf(shifted, shifted.widgets[1], "landscape"), { col: 3, row: 1, cols: 2, rows: 1 });
  assert.equal(setCells(page, "landscape", new Map([[a.id, { col: 2, row: 0, cols: 2, rows: 1 }]])), null, "onto b");
  assert.equal(setCells(page, "landscape", new Map([[b.id, { col: 7, row: 0, cols: 2, rows: 1 }]])), null, "off the grid");
});

test("model: align lines widgets up on an edge or a center", () => {
  let page = must(addWidget(bigPage(), spec("numeric"), "landscape", { col: 1, row: 0 }, 8));
  page = must(addWidget(page, spec("numeric"), "landscape", { col: 4, row: 3 }, 8));
  const ids = page.widgets.map((w) => w.id);
  const left = must(alignWidgets(page, "landscape", ids, "left"));
  assert.deepEqual(left.widgets.map((w) => w.landscape.col), [1, 1]);
  const bottom = must(alignWidgets(page, "landscape", ids, "bottom"));
  assert.deepEqual(bottom.widgets.map((w) => w.landscape.row), [3, 3]);
  const right = must(alignWidgets(page, "landscape", ids, "right"));
  assert.deepEqual(right.widgets.map((w) => w.landscape.col), [4, 4]);
  assert.equal(alignWidgets(page, "landscape", [ids[0]], "left"), null, "needs two widgets");
  // Aligning that would stack two widgets on one cell is refused.
  const stacked = must(addWidget(bigPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  const two = must(addWidget(stacked, spec("numeric"), "landscape", { col: 0, row: 2 }, 8));
  assert.ok(alignWidgets(two, "landscape", two.widgets.map((w) => w.id), "left"));
  const side = must(addWidget(bigPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  const side2 = must(addWidget(side, spec("numeric"), "landscape", { col: 3, row: 0 }, 8));
  assert.equal(alignWidgets(side2, "landscape", side2.widgets.map((w) => w.id), "left"), null);
});

// ---- projects ----

test("project: keys stay unique, duplicates are found, pages can be added and removed", () => {
  let project = blankProject();
  project = addPage(project);
  project = addPage(project);
  assert.deepEqual(project.pages.map((p) => p.key), ["MyPage", "MyPage2", "MyPage3"]);
  assert.equal(uniqueKey(project, "MyPage2", 1), "MyPage2", "its own key is not a clash");
  assert.equal(removePage(project, 1).pages.length, 2);
  const clash = { pages: [{ ...project.pages[0] }, { ...project.pages[1], key: "MyPage" }] };
  assert.deepEqual([...duplicateKeys(clash)], ["MyPage"]);
});

test("project: the file text and share link round-trip, and a page document is told from a project", async () => {
  const kinds = new Map(PALETTE.map((p) => [p.kind, { name: p.kind, use: { topic: p.kind === "can_status" || p.kind === "canivore" ? 0 : 2, label: 2, min: 0, max: 0, decimals: 0, unit: 0, invert: 0 }, min: [0, 0, 0, 0, 0] as [number, number, number, number, number] }]));
  const project = { pages: [must(addWidget(blankPage(), spec("numeric"), "landscape", null, 8))] };
  const text = projectFileText(project, kinds as never);
  const opened = classifyFile(text);
  assert.equal(opened.kind, "project");
  if (opened.kind === "project") {
    assert.equal(opened.pages[0].key, "MyPage");
    assert.equal(JSON.parse(opened.pages[0].json).widgets[0].type, "numeric");
  }
  assert.equal(classifyFile('{"version":1}').kind, "page");
  assert.equal(classifyFile("not json").kind, "page");
  assert.equal(classifyFile('{"format":"page-builder-project","pages":[]}').kind, "error");
  const shared = await encodeShare(text);
  assert.match(shared, /^[zu]\.[A-Za-z0-9_-]+$/);
  assert.equal(await decodeShare(shared), text);
  assert.equal(await decodeShare("z.@@@"), null);
  assert.equal(await decodeShare("garbage"), null);
});

// ---- robot code ----

test("snippets: every language publishes every key from the deploy folder", () => {
  for (const lang of ["java", "cpp", "python"] as const) {
    const code = robotSnippet(lang, ["Drive", "Shot"]);
    assert.ok(code.includes('"Drive"') && code.includes('"Shot"'), lang);
    assert.ok(code.includes("/Canary/Pages/"), lang);
    assert.ok(code.includes("pages/"), lang);
    assert.ok(!/limelight/i.test(code), `${lang}: the vendor's name stays off the site`);
    assert.ok(!/edu\.wpi|frc::|frc\/|robotInit|RobotInit/.test(code), `${lang}: WPILib 2027 names only`);
  }
  assert.match(robotSnippet("python", ["Solo"]), /get_string_topic/, "RobotPy 2027 is snake_case");
  assert.match(robotSnippet("python", ["Solo"]), /for key in \("Solo",\):/);
});

// ---- sizing ----

test("sizing: tooSmall follows the board's rule and growToMinimum finds the smallest span that fits", async () => {
  assert.equal(tooSmall([96, 26, 0, 0, 0], 95, 40), true);
  assert.equal(tooSmall([96, 26, 0, 0, 0], 96, 26), false);
  assert.equal(tooSmall([64, 52, 0, 160, 26], 170, 30), false, "the alternate rectangle");
  assert.equal(tooSmall([20, 20, 62, 0, 0], 40, 30), true, "longer-side floor");
  assert.equal(tooSmall([0, 0, 0, 0, 0], 1, 1), false);
  assert.match(minimumText([64, 52, 0, 160, 26]), /64 x 52 px, or 160 x 26 px/);
  const info = { name: "selectable", defaultLabel: "", use: {} as never, min: [96, 26, 0, 0, 0] as [number, number, number, number, number] };
  const page = must(addWidget(bigPage(), { ...spec("selectable"), cols: 1, rows: 1 }, "landscape", { col: 0, row: 0 }, 8));
  const grown = must(growToMinimum(page, "landscape", page.widgets[0].id, info, { w: 456, h: 280 }, 10, page.widgets[0].landscape));
  assert.deepEqual([grown.cols, grown.rows], [2, 1]);
  void setCell;
});

test("sizing: tooSmall agrees with the firmware's own flag for every kind and widget size", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  for (const entry of PALETTE) {
    for (const [cols, rows] of [[1, 1], [2, 1], [1, 2], [3, 1], [2, 2], [4, 1], [1, 3]]) {
      const page = must(addWidget(bigPage(), { ...newWidget(entry), cols, rows }, "landscape", { col: 0, row: 0 }, 8));
      const r = await engine.render(serializePage(page, engine.kinds, true), false);
      assert.ok(r.ok);
      if (!r.ok) continue;
      const min = engine.kinds.get(entry.kind)!.min;
      assert.equal(tooSmall(min, r.widgets[0].w, r.widgets[0].h), r.widgets[0].tooSmall, `${entry.kind} ${cols}x${rows} (${r.widgets[0].w}x${r.widgets[0].h})`);
    }
  }
});

// ---- opening files through the firmware parser ----

test("import: every example page opens, and saving it again gives a document the parser reads the same", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const dir = join(repo, "examples", "pages");
  const names = readdirSync(dir).filter((n) => n.endsWith(".json"));
  assert.ok(names.length >= 8);
  for (const name of names) {
    const text = readFileSync(join(dir, name), "utf8");
    const parsed = engine.parse(text);
    assert.ok(parsed.ok, `${name}: ${parsed.ok ? "" : parsed.text}`);
    if (!parsed.ok) continue;
    const page = pageFromParsed(parsed, name.replace(/\.json$/, ""));
    const again = engine.parse(serializePage(page, engine.kinds));
    assert.ok(again.ok, `${name} re-saved: ${again.ok ? "" : again.text}`);
    if (!again.ok) continue;
    assert.deepEqual(again, parsed, `${name} changes when saved again`);
  }
});

test("import: a document the parser rejects comes back as the parser's own complaint", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const r = engine.parse('{"version":1,"order":0}');
  assert.ok(!r.ok);
  if (!r.ok) assert.equal(r.code, "missing");
  const bad = engine.parse("{");
  assert.ok(!bad.ok);
});

test("sample overrides: a typed value changes the picture, and so does a chooser's option list", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const page = must(addWidget(bigPage(), { ...spec("numeric"), cols: 4, rows: 2 }, "landscape", { col: 0, row: 0 }, 8));
  const json = serializePage(page, engine.kinds, true);
  const plain = await engine.render(json, false, true);
  const typed = await engine.render(json, false, true, ["987654.5"]);
  const flag = await engine.render(json, false, true, [""]);
  assert.ok(plain.ok && typed.ok && flag.ok);
  if (!plain.ok || !typed.ok || !flag.ok) return;
  assert.deepEqual(plain.rgba, flag.rgba, "an empty override is the default");
  assert.notDeepEqual(plain.rgba, typed.rgba);
  const sel = must(addWidget(bigPage(), { ...spec("selectable"), cols: 4, rows: 2 }, "landscape", { col: 0, row: 0 }, 8));
  const sj = serializePage(sel, engine.kinds, true);
  const a = await engine.render(sj, false, true);
  const b = await engine.render(sj, false, true, ["Red, Green, Blue"]);
  assert.ok(a.ok && b.ok);
  if (a.ok && b.ok) assert.notDeepEqual(a.rgba, b.rgba);
});

test("limits: the board's page count is reported", { skip: skipWasm }, async () => {
  assert.equal((await loadEngine()).limits.maxPages, 8);
});

test("project: a draft the board would refuse (no widgets yet) still survives save, open and share", async () => {
  const kinds = new Map(PALETTE.map((p) => [p.kind, { name: p.kind, use: { topic: 2, label: 2, min: 0, max: 0, decimals: 0, unit: 0, invert: 0 }, min: [0, 0, 0, 0, 0] as [number, number, number, number, number] }]));
  const draft = { ...blankPage(), key: "Draft" };
  const text = projectFileText({ pages: [draft] }, kinds as never);
  const opened = classifyFile(text);
  assert.equal(opened.kind, "project");
  if (opened.kind === "project") assert.deepEqual(opened.pages[0].model, draft);
  assert.equal(await decodeShare(await encodeShare(text)), text);
  // A file that has only the document (written by hand) still opens through the strict parser.
  const handWritten = classifyFile(JSON.stringify({ format: "page-builder-project", version: 1, pages: [{ key: "A", page: { version: 1 } }] }));
  assert.equal(handWritten.kind === "project" && handWritten.pages[0].model, null);
});

// ---- pages from other grids ----

test("standard grids: other grids are scaled over, or laid out again when scaling would collide", () => {
  const cell = (col: number, row: number, cols: number, rows: number): Cell => ({ col, row, cols, rows });
  assert.deepEqual(scaleCells([cell(0, 0, 4, 2)], GRIDS.landscape, GRIDS.landscape), [cell(0, 0, 4, 2)], "already standard: untouched");
  // A 4 x 2 grid doubled across: the right half stays the right half.
  assert.deepEqual(scaleCells([cell(2, 1, 2, 1)], { cols: 4, rows: 2 }, GRIDS.landscape), [cell(4, 2, 4, 2)]);
  // Four neighbors from a 16-wide grid cannot all keep a column on 8: they are laid out again, none overlapping.
  const crowd = [0, 1, 2, 3].map((c) => cell(c, 0, 1, 1));
  const scaled = scaleCells(crowd, { cols: 16, rows: 4 }, GRIDS.landscape);
  assert.equal(scaled.length, 4);
  for (let i = 0; i < scaled.length; i++) {
    for (let j = i + 1; j < scaled.length; j++) {
      const a = scaled[i];
      const b = scaled[j];
      assert.ok(!(a.col < b.col + b.cols && b.col < a.col + a.cols && a.row < b.row + b.rows && b.row < a.row + a.rows), "overlap");
    }
  }
  const flowed = flowCells([cell(0, 0, 8, 1), cell(0, 1, 8, 1), cell(0, 2, 2, 2)], GRIDS.portrait);
  assert.deepEqual(flowed, [cell(0, 0, 4, 1), cell(0, 1, 4, 1), cell(0, 2, 2, 2)], "too wide spans are cut to the 4 columns, in reading order");
});

test("standard grids: a page with 'same' portrait gets a portrait layout of its own; standard pages are unchanged", () => {
  const same = standardCells({ landscape: [{ col: 0, row: 0, cols: 4, rows: 1 }, { col: 4, row: 0, cols: 4, rows: 1 }], landscapeGrid: GRIDS.landscape, portrait: null, portraitGrid: null });
  assert.equal(same.converted, true);
  assert.deepEqual(same.portrait, [{ col: 0, row: 0, cols: 4, rows: 1 }, { col: 0, row: 1, cols: 4, rows: 1 }]);
  const own = standardCells({ landscape: [{ col: 0, row: 0, cols: 2, rows: 1 }], landscapeGrid: GRIDS.landscape, portrait: [{ col: 1, row: 5, cols: 2, rows: 1 }], portraitGrid: GRIDS.portrait });
  assert.equal(own.converted, false);
  assert.deepEqual(own.portrait, [{ col: 1, row: 5, cols: 2, rows: 1 }]);
});

test("standard grids: a stored page from the older builder (own grids, shared portrait) is moved over when read", () => {
  const w = { id: 1, kind: "numeric", topic: "/a", label: "A", unit: "", decimals: 1, min: 0, max: 100, invert: false,
    landscape: { col: 2, row: 1, cols: 2, rows: 1 }, portrait: { col: 2, row: 1, cols: 2, rows: 1 } };
  const old = { key: "Old", order: 3, hidden: false, nextId: 2, landscape: { cols: 4, rows: 2 }, portrait: { cols: 4, rows: 2 }, portraitSame: true, widgets: [w] };
  const page = asPage(old)!;
  assert.deepEqual(page.widgets[0].landscape, { col: 4, row: 2, cols: 4, rows: 2 }, "4 x 2 doubled onto 8 x 4");
  assert.ok(page.widgets[0].portrait.col + page.widgets[0].portrait.cols <= 4 && page.widgets[0].portrait.row + page.widgets[0].portrait.rows <= 8);
  assert.equal("portraitSame" in page, false);
  // Today's shape reads back as it is.
  const now = must(addWidget(blankPage(), spec("numeric"), "landscape", null, 8));
  assert.deepEqual(asPage(JSON.parse(JSON.stringify(now))), now);
  assert.equal(asPage({ key: 1 }), null);
});

test("import: a page document is converted through the parsed form, and says so", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const text = JSON.stringify({ version: 1, order: 4, landscape: { grid: [4, 2] }, portrait: "same",
    widgets: [{ type: "numeric", topic: "/a", label: "A", decimals: 1, landscape: { at: [2, 1], size: [2, 1] } }] });
  const parsed = engine.parse(text);
  assert.ok(parsed.ok);
  if (!parsed.ok) return;
  assert.equal(needsConversion(parsed), true);
  const page = pageFromParsed(parsed, "P");
  assert.deepEqual(page.widgets[0].landscape, { col: 4, row: 2, cols: 4, rows: 2 });
  const again = engine.validate(serializePage(page, engine.kinds));
  assert.ok(again.ok, again.ok ? "" : again.text);
});

// ---- clipboard and paste ----

test("paste: the group lands with its top-left corner on the clicked cell and keeps its shape", () => {
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  page = must(addWidget(page, spec("numeric"), "landscape", { col: 2, row: 1 }, 8));
  const sources = page.widgets.map((w) => ({ ...w }));
  const r = must(pasteWidgets(page, sources, "landscape", { col: 4, row: 2 }, 8));
  assert.equal(r.placed, true);
  assert.equal(r.page.widgets.length, 4);
  assert.deepEqual(r.page.widgets[2].landscape, { col: 4, row: 2, cols: 2, rows: 1 });
  assert.deepEqual(r.page.widgets[3].landscape, { col: 6, row: 3, cols: 2, rows: 1 }, "the second keeps its offset");
  assert.deepEqual(r.added, [r.page.widgets[2].id, r.page.widgets[3].id]);
  assert.equal(new Set(r.page.widgets.map((w) => w.id)).size, 4, "fresh ids");
});

test("paste: an anchor too near the edge pulls the group in; a taken spot falls back to the first free ones", () => {
  const page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  const one = [{ ...page.widgets[0] }];
  const edge = must(pasteWidgets(blankPage(), one, "landscape", { col: 7, row: 3 }, 8));
  assert.deepEqual(edge.page.widgets[0].landscape, { col: 6, row: 3, cols: 2, rows: 1 });
  const taken = must(pasteWidgets(page, one, "landscape", { col: 0, row: 0 }, 8));
  assert.equal(taken.placed, false);
  assert.deepEqual(taken.page.widgets[1].landscape, { col: 2, row: 0, cols: 2, rows: 1 });
  const portrait = must(pasteWidgets(blankPage(), one, "portrait", { col: 1, row: 4 }, 8));
  assert.deepEqual(portrait.page.widgets[0].portrait, { col: 1, row: 4, cols: 2, rows: 1 });
  assert.equal(pasteWidgets(page, one, "landscape", null, 1), null, "no room under the widget limit");
  assert.equal(pasteWidgets(page, [], "landscape", null, 8), null);
});

test("clipboard: widgets survive the system clipboard text, and anything else is not widgets", () => {
  const page = must(addWidget(blankPage(), spec("selectable"), "landscape", null, 8));
  const text = clipboardText(page.widgets);
  assert.deepEqual(widgetsFromClipboard(text), page.widgets);
  assert.equal(widgetsFromClipboard("hello"), null);
  assert.equal(widgetsFromClipboard('{"widgets":[]}'), null);
  assert.equal(widgetsFromClipboard(JSON.stringify({ "pagebuilder-widgets": 1, widgets: [{ kind: 1 }] })), null);
  assert.equal(widgetsFromClipboard(JSON.stringify({ "pagebuilder-widgets": 1, widgets: [] })), null);
});

// ---- page order ----

test("order: visible pages need their own; hidden pages never clash; new pages take a free order", () => {
  const p = (key: string, order: number, hidden = false): Page => ({ ...blankPage(), key, order, hidden });
  assert.equal(orderClashes({ pages: [p("A", 1), p("B", 2)] }).size, 0);
  const clash = orderClashes({ pages: [p("A", 5), p("B", 5), p("C", 5, true), p("D", 6)] });
  assert.deepEqual([...clash.keys()], [0, 1], "both pages involved are flagged, not the hidden one or the unique one");
  assert.match(clash.get(0)!, /Order 5 is also used by "B"/);
  assert.equal(orderClashes({ pages: [p("A", 5), p("H", 5, true)] }).size, 0, "hidden: order ignored");
  assert.equal(nextOrder({ pages: [p("A", 0), p("B", 3), p("H", 7, true)] }), 4, "a hidden page's order is not counted");
  assert.equal(nextOrder({ pages: [p("A", 7), p("B", 0), p("C", 1)] }), 2, "past 7, the lowest free one");
  assert.equal(nextOrder({ pages: [p("A", 1000)] }), 0, "an order out of range does not push the next one out too");
  // Adding or duplicating a page whose order is taken moves it to a free one; hidden or unique ones keep theirs.
  const project = { pages: [p("A", 10)] };
  assert.equal(addPage({ pages: [p("A", 0)] }).pages[1].order, 1, "a blank page (order 0) next to a page with order 0");
  assert.equal(addPage(project).pages[1].order, 0, "a blank page next to a different order keeps 0");
  assert.equal(addPage(project, p("B", 10)).pages[1].order, 11 > 7 ? 0 : 11, "taken: moved into 0 to 7");
  assert.equal(addPage(project, p("B", 11)).pages[1].order, 11, "unique: kept as it is");
  assert.equal(addPage(project, p("B", 10, true)).pages[1].order, 10);
});

test("order: the editor's range is the firmware's", { skip: skipWasm }, async () => {
  const { limits } = await loadEngine();
  assert.deepEqual([limits.orderMin, limits.orderMax], [-1000, 1000]);
  assert.equal(ORDER_LAST, limits.maxPages - 1, "the builder offers one order per page the board holds");
});

// ---- defaults and wording ----

test("palette: generic widgets start with no topic, so the page is not valid until one is entered", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  for (const entry of PALETTE.filter((p) => !p.preset)) {
    assert.equal(newWidget(entry).topic, "", entry.kind);
    const page = must(addWidget(blankPage(), newWidget(entry), "landscape", null, 8));
    const r = engine.validate(serializePage(page, engine.kinds));
    assert.ok(!r.ok && r.path === "widgets[0].topic", `${entry.kind}: ${r.ok ? "accepted" : r.path}`);
    // The picture still draws it, with a stand-in topic.
    assert.ok(engine.validate(serializePage(page, engine.kinds, true)).ok, entry.kind);
  }
});

test("presets: each takes no topic, writes no label unless changed, and matches the firmware's default label", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const presets = PALETTE.filter((p) => p.preset && p.kind !== "can_status" && p.kind !== "canivore");
  assert.equal(presets.length, 35, "battery, eth0, wifi, team, radio ssid, code running, ds, fms, alerts, usb, rsl, io, i2c, display, imu, io/usb/i2c status, and the 17 hub readouts");
  for (const entry of presets) {
    assert.equal(engine.kinds.get(entry.kind)!.defaultLabel, entry.label, entry.kind);
    assert.equal(engine.kinds.get(entry.kind)!.use.topic, 0, `${entry.kind} takes no topic`);
    const page = must(addWidget(blankPage(), newWidget(entry), "landscape", null, 8));
    const json = serializePage(page, engine.kinds);
    assert.ok(!json.includes('"topic"') && !json.includes('"label"'), `${entry.kind} writes only its type and cells`);
    assert.ok(engine.validate(json).ok, entry.kind);
    const parsed = engine.parse(json);
    assert.ok(parsed.ok);
    if (parsed.ok) assert.equal(pageFromParsed(parsed, "P").widgets[0].label, entry.label, "the parser's default comes back as the label");
    // A label of one's own is written.
    const renamed = { ...page, widgets: [{ ...page.widgets[0], label: "Mine" }] };
    assert.ok(serializePage(renamed, engine.kinds).includes('"label": "Mine"'));
  }
  // The battery preset is the Systemcore's, not a topic the page names.
  assert.equal(PALETTE.find((p) => p.kind === "battery")!.hint.includes("Systemcore"), true);
});

test("palette: the word Chooser is not used; the widget is a Selectable", () => {
  for (const p of PALETTE) assert.ok(!/chooser/i.test(`${p.title} ${p.hint} ${p.topic}`), p.kind);
  assert.equal(PALETTE.find((p) => p.kind === "selectable")!.title, "Selectable");
});
