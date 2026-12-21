import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { PALETTE, newWidget } from "../src/lib/builder/catalog.ts";
import {
  GRIDS, addWidget, blankPage, canPlace, cellOf, findFreeSpot, gridOf, patchWidget, setCell, type Page,
} from "../src/lib/builder/model.ts";
import { cellRect, pointToCell } from "../src/lib/builder/geometry.ts";
import { serializePage } from "../src/lib/builder/serialize.ts";
import { loadEngine, skipWasm } from "./pagebuilder_node.ts";

const repo = fileURLToPath(new URL("../..", import.meta.url));
const spec = (kind: string) => newWidget(PALETTE.find((p) => p.kind === kind)!);
const must = <T>(v: T | null): T => { assert.ok(v, "expected the edit to be accepted"); return v; };
const bigPage = (): Page => blankPage();

// ---- the model (pure) ----

test("model: a dropped widget lands where asked when free, else at the first free spot", () => {
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 3, row: 2 }, 8));
  assert.deepEqual(page.widgets[0].landscape, { col: 3, row: 2, cols: 2, rows: 1 });
  page = must(addWidget(page, spec("numeric"), "landscape", { col: 3, row: 2 }, 8)); // occupied
  assert.deepEqual(page.widgets[1].landscape, { col: 0, row: 0, cols: 2, rows: 1 });
});

test("model: moves and resizes are refused when they leave the grid or overlap", () => {
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 0, row: 0 }, 8));
  page = must(addWidget(page, spec("numeric"), "landscape", { col: 4, row: 0 }, 8));
  const [a, b] = page.widgets;
  assert.equal(setCell(page, a.id, "landscape", { col: 3, row: 0, cols: 2, rows: 1 }), null); // 3..4 runs into b at 4
  assert.equal(setCell(page, a.id, "landscape", { col: 7, row: 0, cols: 2, rows: 1 }), null); // off the right edge
  assert.ok(setCell(page, a.id, "landscape", { col: 0, row: 0, cols: 4, rows: 4 }));
  assert.equal(setCell(page, b.id, "landscape", { col: 0, row: 0, cols: 2, rows: 1 }), null);
});

test("model: the page holds at most the firmware's widget count", () => {
  let page = bigPage();
  for (let i = 0; i < 8; i++) page = must(addWidget(page, spec("boolean"), "landscape", null, 8));
  assert.equal(addWidget(page, spec("boolean"), "landscape", null, 8), null);
});

test("model: the grids are always the standard ones, 8 x 4 landscape and 4 x 8 portrait", () => {
  const page = blankPage();
  assert.deepEqual(gridOf(page, "landscape"), { cols: 8, rows: 4 });
  assert.deepEqual(gridOf(page, "portrait"), { cols: 4, rows: 8 });
  assert.deepEqual(GRIDS, { landscape: { cols: 8, rows: 4 }, portrait: { cols: 4, rows: 8 } });
  assert.equal(canPlace(page, "landscape", { col: 0, row: 0, cols: 8, rows: 5 }), false, "landscape has 4 rows");
  assert.equal(canPlace(page, "portrait", { col: 0, row: 0, cols: 5, rows: 1 }), false, "portrait has 4 columns");
  assert.ok(canPlace(page, "portrait", { col: 0, row: 0, cols: 4, rows: 8 }));
});

test("model: a widget gets a spot in both layouts, which are edited on their own", () => {
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", { col: 1, row: 2 }, 8));
  assert.deepEqual(page.widgets[0].landscape, { col: 1, row: 2, cols: 2, rows: 1 });
  assert.deepEqual(page.widgets[0].portrait, { col: 0, row: 0, cols: 2, rows: 1 }, "portrait takes its first free spot");
  page = must(addWidget(page, spec("numeric"), "portrait", { col: 2, row: 5 }, 8)); // dropped on the portrait tab
  assert.deepEqual(page.widgets[1].portrait, { col: 2, row: 5, cols: 2, rows: 1 });
  assert.deepEqual(page.widgets[1].landscape, { col: 0, row: 0, cols: 2, rows: 1 });
  const moved = must(setCell(page, page.widgets[0].id, "portrait", { col: 0, row: 7, cols: 2, rows: 1 }));
  assert.deepEqual(cellOf(moved, moved.widgets[0], "portrait"), { col: 0, row: 7, cols: 2, rows: 1 });
  assert.deepEqual(cellOf(moved, moved.widgets[0], "landscape"), { col: 1, row: 2, cols: 2, rows: 1 }, "landscape did not move");
});

test("model: a span wider than the other layout's grid is cut to fit there", () => {
  const page = must(addWidget(blankPage(), { ...spec("string"), cols: 8, rows: 1 }, "landscape", null, 8));
  assert.deepEqual(page.widgets[0].landscape, { col: 0, row: 0, cols: 8, rows: 1 });
  assert.deepEqual(page.widgets[0].portrait, { col: 0, row: 0, cols: 4, rows: 1 });
});

test("model: findFreeSpot and canPlace agree", () => {
  const page = must(addWidget(blankPage(), spec("radial_gauge"), "landscape", { col: 0, row: 0 }, 8));
  const spot = must(findFreeSpot(page, "landscape", 2, 2));
  assert.ok(canPlace(page, "landscape", spot));
  assert.equal(canPlace(page, "landscape", { col: 1, row: 1, cols: 2, rows: 2 }), false);
});

// ---- the firmware's parser and page code, in WebAssembly ----

test("wasm: the parser's limits and per-kind member table come from the firmware", { skip: skipWasm }, async () => {
  const { limits, kinds } = await loadEngine();
  assert.equal(limits.maxBytes, 8000);
  assert.equal(limits.maxWidgets, 9);
  assert.equal(limits.kinds.length, 51);
  assert.deepEqual(limits.landscape, [456, 280]);
  assert.equal(kinds.get("can_status")!.use.topic, 0);
  assert.equal(kinds.get("numeric")!.use.decimals, 2);
  assert.equal(kinds.get("boolean")!.use.invert, 1);
  assert.equal(kinds.get("number_slider")!.use.min, 2);
  for (const p of PALETTE) assert.ok(kinds.has(p.kind), `palette kind ${p.kind} is not a firmware kind`);
  assert.equal(PALETTE.length, limits.kinds.length);
});

test("wasm: the validator agrees with the firmware's test corpus", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const base = join(repo, "tests", "data", "pages");
  let valid = 0;
  let invalid = 0;
  for (const f of readdirSync(join(base, "valid")).filter((n) => n.endsWith(".json"))) {
    const r = engine.validate(readFileSync(join(base, "valid", f)));
    assert.ok(r.ok, `${f}: ${r.ok ? "" : r.text}`);
    valid++;
  }
  for (const f of readdirSync(join(base, "invalid")).filter((n) => n.endsWith(".json"))) {
    const [code, path = ""] = readFileSync(join(base, "invalid", f.replace(/\.json$/, ".expect")), "utf8").trim().split(/\s+/, 2);
    const r = engine.validate(readFileSync(join(base, "invalid", f)));
    assert.ok(!r.ok, `${f} should be rejected`);
    if (!r.ok) {
      assert.equal(r.code, code, f);
      if (path !== "*") assert.equal(r.path, path === "(root)" ? "" : path, f); // "*": any path
    }
    invalid++;
  }
  assert.ok(valid > 20 && invalid > 100, `corpus too small? ${valid}/${invalid}`);
});

test("wasm: every palette kind, dropped with its defaults, serializes to a page the firmware accepts", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  for (const entry of PALETTE) {
    const page = must(addWidget(blankPage(), newWidget(entry), "landscape", null, 8));
    const r = engine.validate(serializePage(page, engine.kinds, true));
    assert.ok(r.ok, `${entry.kind}: ${r.ok ? "" : r.text}`);
  }
});

test("wasm: a page with several kinds, both layouts, a unit and invert validates", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  let page = bigPage();
  for (const kind of ["numeric", "boolean", "number_bar", "radial_gauge", "number_slider", "can_status"]) {
    page = must(addWidget(page, spec(kind), "landscape", null, 8));
  }
  page = patchWidget(page, page.widgets[0].id, { unit: "m/s", decimals: 3 });
  page = patchWidget(page, page.widgets[1].id, { invert: true });
  const json = serializePage(page, engine.kinds, true);
  const r = engine.validate(json);
  assert.ok(r.ok, r.ok ? "" : r.text);
  assert.ok(json.includes('"invert": true') && json.includes('"unit": "m/s"') && json.includes('"portrait": { "at"'));
  assert.ok(!json.includes('"hidden"'), "hidden:false is left out");
});

test("wasm: the validator names the offending widget by path", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  let page = must(addWidget(blankPage(), spec("numeric"), "landscape", null, 8));
  page = patchWidget(page, page.widgets[0].id, { label: "" });
  const r = engine.validate(serializePage(page, engine.kinds, true));
  assert.ok(!r.ok);
  if (!r.ok) {
    assert.equal(r.code, "bad_length");
    assert.equal(r.path, "widgets[0].label");
  }
});

test("wasm: render draws the real page in both holds and reports where each widget landed", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const json = readFileSync(join(repo, "examples", "pages", "DriveTelemetry.json"), "utf8");
  const land = await engine.render(json, false);
  const port = await engine.render(json, true);
  assert.ok(land.ok && port.ok);
  if (!land.ok || !port.ok) return;
  assert.deepEqual([land.width, land.height, port.width, port.height], [456, 280, 280, 456]);
  assert.equal(land.rgba.length, 456 * 280 * 4);
  assert.equal(land.widgets.length, 8);
  assert.deepEqual(land.widgets[0], { x: 10, y: 10, w: 216, h: 62, tooSmall: false });
  assert.ok(new Set(land.rgba.filter((_, i) => i % 4 === 0)).size > 4, "the picture has more than a flat color");
  assert.notDeepEqual(land.widgets, port.widgets);
});

test("wasm: a widget below its kind's minimum is flagged tooSmall", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const page = must(addWidget(bigPage(), { ...spec("selectable"), cols: 1, rows: 1 }, "landscape", null, 8));
  const r = await engine.render(serializePage(page, engine.kinds, true), false);
  assert.ok(r.ok);
  if (r.ok) assert.equal(r.widgets[0].tooSmall, true);
});

test("wasm: render reports the loader's refusal for an invalid page", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const r = await engine.render('{"version":1}', false);
  assert.ok(!r.ok);
});

test("wasm: the editor's cell geometry matches LVGL's widget positions to within a pixel, in both holds", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  const { landscape, safeAreaInset } = engine.limits;
  for (const layout of ["landscape", "portrait"] as const) {
    const grid = GRIDS[layout];
    let page = must(addWidget(blankPage(), { ...spec("numeric"), cols: 1, rows: 1 }, layout, { col: grid.cols - 1, row: grid.rows - 1 }, 8));
    page = must(addWidget(page, { ...spec("numeric"), cols: 1, rows: 1 }, layout, { col: 0, row: 0 }, 8));
    page = must(addWidget(page, { ...spec("numeric"), cols: 2, rows: 2 }, layout, { col: 1, row: 1 }, 8));
    const r = await engine.render(serializePage(page, engine.kinds, true), layout === "portrait");
    assert.ok(r.ok);
    if (!r.ok) continue;
    const panel = layout === "portrait" ? { w: landscape[1], h: landscape[0] } : { w: landscape[0], h: landscape[1] };
    page.widgets.forEach((w, i) => {
      const want = cellRect(panel, safeAreaInset, grid, w[layout]);
      const got = r.widgets[i];
      for (const k of ["x", "y", "w", "h"] as const) {
        assert.ok(Math.abs(want[k] - got[k]) <= 1.01, `${layout} widget ${i} ${k}: ${want[k]} vs ${got[k]}`);
      }
    });
  }
});

test("geometry: a cell is about the same shape on the panel in either hold", () => {
  const [lw, lh] = [456, 280];
  const inset = 10;
  const land = cellRect({ w: lw, h: lh }, inset, GRIDS.landscape, { col: 0, row: 0, cols: 1, rows: 1 });
  const port = cellRect({ w: lh, h: lw }, inset, GRIDS.portrait, { col: 0, row: 0, cols: 1, rows: 1 });
  // Turned a quarter, portrait's cell is landscape's within a few pixels, and both are near square.
  assert.ok(Math.abs(land.w - port.h) < 8 && Math.abs(land.h - port.w) < 12, `${land.w}x${land.h} vs ${port.w}x${port.h}`);
  for (const r of [land, port]) assert.ok(Math.max(r.w, r.h) / Math.min(r.w, r.h) < 1.3, `${r.w}x${r.h} is not near square`);
});

test("geometry: a point maps to the cell it is in, and the margin to the edge cell", () => {
  const panel = { w: 456, h: 280 };
  const grid = { cols: 8, rows: 4 };
  assert.deepEqual(pointToCell(panel, 10, grid, 11, 11), { col: 0, row: 0 });
  assert.deepEqual(pointToCell(panel, 10, grid, 2, 2), { col: 0, row: 0 });
  assert.deepEqual(pointToCell(panel, 10, grid, 454, 278), { col: 7, row: 3 });
  assert.deepEqual(pointToCell(panel, 10, grid, 230, 100), { col: 4, row: 1 });
});

test("wasm: sample data fills the widgets in instead of the board's --, for every kind", { skip: skipWasm }, async () => {
  const engine = await loadEngine();
  // Presets whose providers show the same text with and without sample data have nothing to fill in.
  const alwaysSame = new Set(["eth0_ip", "wifi_ip", "team_number", "radio_ssid", "alert_count"]); // alert_count: one digit, a few pixels
  for (const group of [PALETTE.slice(0, 8), PALETTE.slice(8, 16), PALETTE.slice(16, 24), PALETTE.slice(24, 32), PALETTE.slice(32, 40), PALETTE.slice(40, 48), PALETTE.slice(48)]) {
  let page = bigPage();
  for (const entry of group) page = must(addWidget(page, { ...newWidget(entry), cols: 2, rows: 2 }, "landscape", null, 9));
  const json = serializePage(page, engine.kinds, true);
  const without = await engine.render(json, false, false);
  const withSample = await engine.render(json, false, true);
  assert.ok(without.ok && withSample.ok);
  if (!without.ok || !withSample.ok) return;
  // Every widget's area differs once it has a value: nothing is left showing the pending state.
  for (let i = 0; i < page.widgets.length; i++) {
    const r = withSample.widgets[i];
    let differs = 0;
    for (let y = r.y; y < r.y + r.h; y++) {
      for (let x = r.x; x < r.x + r.w; x++) {
        const o = (y * withSample.width + x) * 4;
        if (without.rgba[o] !== withSample.rgba[o] || without.rgba[o + 1] !== withSample.rgba[o + 1] || without.rgba[o + 2] !== withSample.rgba[o + 2]) differs++;
      }
    }
    // A command button reads "idle" whether or not it has a value, so it has nothing to fill in.
    if (page.widgets[i].kind === "command_button" || alwaysSame.has(page.widgets[i].kind)) continue;
    assert.ok(differs > 20, `widget ${i + 1} (${page.widgets[i].kind}) looks the same with sample data`);
  }
}
});
