// The page builder's document model and the commands that edit it. Pure data and functions: no DOM,
// no WebAssembly. Every command returns a new Page (or null when the edit would break a layout rule),
// so the UI can try an edit while dragging and keep the old page when it is refused.
//
// What counts as a valid page is the firmware parser's call (page_def_json.c, run in WebAssembly by
// engine.ts); this file only keeps the layout rules the editor itself needs to place things: cells
// stay inside the grid and widgets never overlap within one layout.
//
// The builder always uses the standard grids, so a cell is about the same shape on the panel in either
// hold (the firmware itself accepts other grids; that is only a restriction of this editor):
// landscape 8 columns x 4 rows, portrait 4 columns x 8 rows, each with its own cells.

export type Layout = "landscape" | "portrait";

export interface Grid { cols: number; rows: number }
export interface Cell { col: number; row: number; cols: number; rows: number }

export const GRIDS: Readonly<Record<Layout, Grid>> = {
  landscape: { cols: 8, rows: 4 },
  portrait: { cols: 4, rows: 8 },
};

export interface Widget {
  /** Editor-only identity (selection, drag); never serialized. */
  id: number;
  kind: string;
  topic: string;
  label: string;
  unit: string;
  decimals: number;
  min: number;
  max: number;
  invert: boolean;
  /** Editor only, never serialized: what the preview shows this widget with ("" = the default sample). */
  sample: string;
  landscape: Cell;
  portrait: Cell;
}

export interface Page {
  key: string;
  order: number;
  hidden: boolean;
  widgets: Widget[];
  nextId: number;
}

/** A project is the set of pages for one robot. */
export interface Project { pages: Page[] }

export const blankPage = (): Page => ({ key: "MyPage", order: 0, hidden: false, widgets: [], nextId: 1 });

export const blankProject = (): Project => ({ pages: [blankPage()] });

export const gridOf = (_page: Page, layout: Layout): Grid => GRIDS[layout];

export const cellOf = (_page: Page, w: Widget, layout: Layout): Cell => w[layout];

const other = (layout: Layout): Layout => (layout === "landscape" ? "portrait" : "landscape");

const inside = (cell: Cell, grid: Grid): boolean =>
  cell.col >= 0 && cell.row >= 0 && cell.cols >= 1 && cell.rows >= 1 &&
  cell.col + cell.cols <= grid.cols && cell.row + cell.rows <= grid.rows;

const overlaps = (a: Cell, b: Cell): boolean =>
  a.col < b.col + b.cols && b.col < a.col + a.cols && a.row < b.row + b.rows && b.row < a.row + a.rows;

/** Whether `cell` fits the layout's grid and touches no widget other than `ignoreId`. */
export function canPlace(page: Page, layout: Layout, cell: Cell, ignoreId?: number): boolean {
  if (!inside(cell, gridOf(page, layout))) return false;
  return !page.widgets.some((w) => w.id !== ignoreId && overlaps(cellOf(page, w, layout), cell));
}

/** The first free spot (row-major) for a `cols` x `rows` widget, or null when none is left. */
export function findFreeSpot(page: Page, layout: Layout, cols: number, rows: number, ignoreId?: number): Cell | null {
  const grid = gridOf(page, layout);
  for (let row = 0; row + rows <= grid.rows; row++) {
    for (let col = 0; col + cols <= grid.cols; col++) {
      const cell = { col, row, cols, rows };
      if (canPlace(page, layout, cell, ignoreId)) return cell;
    }
  }
  return null;
}

/** A free spot for a widget of (about) this span in `layout`: too wide or tall a span is cut to the grid,
 * and shrunk a cell at a time when nothing that big is free. */
function findSpotFitting(page: Page, layout: Layout, cols: number, rows: number): Cell | null {
  const grid = gridOf(page, layout);
  let c = Math.min(cols, grid.cols);
  let r = Math.min(rows, grid.rows);
  for (;;) {
    const spot = findFreeSpot(page, layout, c, r);
    if (spot) return spot;
    if (c <= 1 && r <= 1) return null;
    if (c >= r && c > 1) c--;
    else r--;
  }
}

const withWidgets = (page: Page, widgets: Widget[]): Page => ({ ...page, widgets });
const mapWidget = (page: Page, id: number, f: (w: Widget) => Widget): Page =>
  withWidgets(page, page.widgets.map((w) => (w.id === id ? f(w) : w)));

export interface NewWidget {
  kind: string;
  topic: string;
  label: string;
  unit: string;
  decimals: number;
  min: number;
  max: number;
  invert: boolean;
  cols: number;
  rows: number;
}

/**
 * Adds a widget, at `at` in `layout` when that spot is free, else at the first free spot; in the other
 * layout it takes the first free spot. Returns null when the page is full (the firmware allows
 * `maxWidgets`) or there is no room.
 */
export function addWidget(page: Page, spec: NewWidget, layout: Layout, at: { col: number; row: number } | null, maxWidgets: number): Page | null {
  if (page.widgets.length >= maxWidgets) return null;
  let here: Cell | null = null;
  if (at) {
    const cell = { ...at, cols: spec.cols, rows: spec.rows };
    if (canPlace(page, layout, cell)) here = cell;
  }
  here ??= findFreeSpot(page, layout, spec.cols, spec.rows);
  if (!here) return null;
  const there = findSpotFitting(page, other(layout), spec.cols, spec.rows);
  if (!there) return null;
  const cells = layout === "landscape" ? { landscape: here, portrait: there } : { landscape: there, portrait: here };
  const widget: Widget = {
    id: page.nextId, kind: spec.kind, topic: spec.topic, label: spec.label, unit: spec.unit, decimals: spec.decimals,
    min: spec.min, max: spec.max, invert: spec.invert, sample: "", ...cells,
  };
  return { ...withWidgets(page, [...page.widgets, widget]), nextId: page.nextId + 1 };
}

export const removeWidget = (page: Page, id: number): Page => withWidgets(page, page.widgets.filter((w) => w.id !== id));

/** Moves and/or resizes a widget in one layout. Null when the new cell leaves the grid or overlaps. */
export function setCell(page: Page, id: number, layout: Layout, cell: Cell): Page | null {
  if (!canPlace(page, layout, cell, id)) return null;
  return mapWidget(page, id, (w) => ({ ...w, [layout]: cell }));
}

export type WidgetPatch = Partial<Omit<Widget, "id" | "landscape" | "portrait">>;
export const patchWidget = (page: Page, id: number, patch: WidgetPatch): Page => mapWidget(page, id, (w) => ({ ...w, ...patch }));

export type PagePatch = Partial<Pick<Page, "key" | "order" | "hidden">>;
export const patchPage = (page: Page, patch: PagePatch): Page => ({ ...page, ...patch });

// ---- several widgets at once ----

/** Replaces the cells of several widgets in one layout. Null unless every final cell fits and none overlap. */
export function setCells(page: Page, layout: Layout, cells: ReadonlyMap<number, Cell>): Page | null {
  const finals = page.widgets.map((w) => ({ w, cell: cells.get(w.id) ?? cellOf(page, w, layout) }));
  const grid = gridOf(page, layout);
  if (!finals.every((f) => inside(f.cell, grid))) return null;
  for (let i = 0; i < finals.length; i++) {
    for (let j = i + 1; j < finals.length; j++) if (overlaps(finals[i].cell, finals[j].cell)) return null;
  }
  return withWidgets(page, page.widgets.map((w) => (cells.has(w.id) ? { ...w, [layout]: cells.get(w.id)! } : w)));
}

export type AlignMode = "left" | "right" | "top" | "bottom" | "hcenter" | "vcenter";

/** Aligns the given widgets' edges (or centers) in one layout; null when the result would overlap. */
export function alignWidgets(page: Page, layout: Layout, ids: readonly number[], mode: AlignMode): Page | null {
  const picked = page.widgets.filter((w) => ids.includes(w.id));
  if (picked.length < 2) return null;
  const cells = picked.map((w) => ({ id: w.id, c: cellOf(page, w, layout) }));
  const left = Math.min(...cells.map((x) => x.c.col));
  const top = Math.min(...cells.map((x) => x.c.row));
  const right = Math.max(...cells.map((x) => x.c.col + x.c.cols));
  const bottom = Math.max(...cells.map((x) => x.c.row + x.c.rows));
  const next = new Map<number, Cell>();
  for (const { id, c } of cells) {
    switch (mode) {
      case "left": next.set(id, { ...c, col: left }); break;
      case "right": next.set(id, { ...c, col: right - c.cols }); break;
      case "top": next.set(id, { ...c, row: top }); break;
      case "bottom": next.set(id, { ...c, row: bottom - c.rows }); break;
      case "hcenter": next.set(id, { ...c, col: Math.round(left + (right - left - c.cols) / 2) }); break;
      case "vcenter": next.set(id, { ...c, row: Math.round(top + (bottom - top - c.rows) / 2) }); break;
    }
  }
  return setCells(page, layout, next);
}

/**
 * Adds a copy of a widget (from this page or another) at the first free spot in both layouts. Null when
 * the page is full or has no room.
 */
export function addCopy(page: Page, source: Widget, maxWidgets: number): Page | null {
  return pasteWidgets(page, [source], "landscape", null, maxWidgets)?.page ?? null;
}

export interface Pasted { page: Page; added: number[]; /** false when the anchor was not free and they went to the first free spots. */ placed: boolean }

/**
 * Pastes copies of `sources`. With an `anchor` cell the group's top-left corner goes there in `layout`
 * (pulled in so it still fits the grid) and keeps its shape; when that spot is not free, or there is no
 * anchor, each copy takes the first free spot instead. The other layout always uses first free spots.
 * Null when the page cannot take them all.
 */
export function pasteWidgets(page: Page, sources: readonly Widget[], layout: Layout, anchor: { col: number; row: number } | null, maxWidgets: number): Pasted | null {
  if (sources.length === 0 || page.widgets.length + sources.length > maxWidgets) return null;
  const added: number[] = [];
  const add = (p: Page, source: Widget, cell: Cell | null): Page | null => {
    const mine = cell ?? findFreeSpot(p, layout, source[layout].cols, source[layout].rows);
    const theirs = findFreeSpot(p, other(layout), source[other(layout)].cols, source[other(layout)].rows);
    if (!mine || !theirs) return null;
    const copy: Widget = { ...source, id: p.nextId, [layout]: mine, [other(layout)]: theirs };
    added.push(copy.id);
    return { ...withWidgets(p, [...p.widgets, copy]), nextId: p.nextId + 1 };
  };

  if (anchor) {
    const cells = sources.map((s) => s[layout]);
    const left = Math.min(...cells.map((c) => c.col));
    const top = Math.min(...cells.map((c) => c.row));
    const w = Math.max(...cells.map((c) => c.col + c.cols)) - left;
    const h = Math.max(...cells.map((c) => c.row + c.rows)) - top;
    const grid = gridOf(page, layout);
    if (w <= grid.cols && h <= grid.rows) {
      const dc = Math.min(Math.max(0, anchor.col), grid.cols - w) - left;
      const dr = Math.min(Math.max(0, anchor.row), grid.rows - h) - top;
      let p: Page | null = page;
      for (const s of sources) {
        const c = s[layout];
        const cell = { ...c, col: c.col + dc, row: c.row + dr };
        p = p && canPlace(p, layout, cell) ? add(p, s, cell) : null;
        if (!p) break;
      }
      if (p) return { page: p, added, placed: true };
      added.length = 0;
    }
  }
  let p: Page | null = page;
  for (const s of sources) {
    p = p && add(p, s, null);
    if (!p) return null;
  }
  return { page: p, added, placed: anchor === null };
}

// ---- the clipboard ----

const CLIPBOARD_TAG = "pagebuilder-widgets";

/** The text put on the system clipboard, so a paste works in another tab or window of the builder too. */
export const clipboardText = (widgets: readonly Widget[]): string => JSON.stringify({ [CLIPBOARD_TAG]: 1, widgets });

/** The widgets in clipboard text from `clipboardText`, or null for anything else. */
export function widgetsFromClipboard(text: string): Widget[] | null {
  try {
    const v = JSON.parse(text) as { [CLIPBOARD_TAG]?: unknown; widgets?: unknown };
    if (!v || v[CLIPBOARD_TAG] !== 1 || !Array.isArray(v.widgets)) return null;
    const probe = asPage({ key: "x", order: 0, hidden: false, nextId: 1, widgets: v.widgets });
    return probe && probe.widgets.length > 0 ? probe.widgets : null;
  } catch {
    return null;
  }
}

// ---- opening a document ----

/** Cells cut to the grid and laid out again, first free spot each, in reading order (row, then column). */
export function flowCells(cells: readonly Cell[], grid: Grid): Cell[] {
  const placed: Cell[] = [];
  const out = new Array<Cell>(cells.length);
  const order = cells.map((_, i) => i).sort((a, b) => cells[a].row - cells[b].row || cells[a].col - cells[b].col);
  for (const i of order) {
    let c = Math.min(cells[i].cols, grid.cols);
    let r = Math.min(cells[i].rows, grid.rows);
    let spot: Cell | null = null;
    for (;;) {
      for (let row = 0; row + r <= grid.rows && !spot; row++) {
        for (let col = 0; col + c <= grid.cols && !spot; col++) {
          const cell = { col, row, cols: c, rows: r };
          if (!placed.some((p) => overlaps(p, cell))) spot = cell;
        }
      }
      if (spot || (c <= 1 && r <= 1)) break;
      if (c >= r && c > 1) c--;
      else r--;
    }
    out[i] = spot ?? { col: 0, row: 0, cols: 1, rows: 1 };
    placed.push(out[i]);
  }
  return out;
}

const sameGrid = (a: Grid, b: Grid): boolean => a.cols === b.cols && a.rows === b.rows;

/** The cells of a layout drawn on grid `from`, redrawn on grid `to` in proportion; laid out again when that
 * would push one out or onto another. */
export function scaleCells(cells: readonly Cell[], from: Grid, to: Grid): Cell[] {
  if (sameGrid(from, to)) return cells.map((c) => ({ ...c }));
  const scaled = cells.map((c) => {
    const col = Math.min(to.cols - 1, Math.floor((c.col * to.cols) / from.cols));
    const row = Math.min(to.rows - 1, Math.floor((c.row * to.rows) / from.rows));
    const cols = Math.min(to.cols - col, Math.max(1, Math.round(((c.col + c.cols) * to.cols) / from.cols) - col));
    const rows = Math.min(to.rows - row, Math.max(1, Math.round(((c.row + c.rows) * to.rows) / from.rows) - row));
    return { col, row, cols, rows };
  });
  const clash = scaled.some((a, i) => scaled.some((b, j) => j > i && overlaps(a, b)));
  return clash ? flowCells(cells, to) : scaled;
}

export interface Layouts {
  landscape: Cell[];
  landscapeGrid: Grid;
  /** null when the source had no layout of its own for portrait (`"portrait": "same"`). */
  portrait: Cell[] | null;
  portraitGrid: Grid | null;
}

/** Puts any pair of layouts on the standard grids. `converted` says whether anything had to move. */
export function standardCells(src: Layouts): { landscape: Cell[]; portrait: Cell[]; converted: boolean } {
  const landscape = scaleCells(src.landscape, src.landscapeGrid, GRIDS.landscape);
  const ownPortrait = src.portrait !== null && src.portraitGrid !== null;
  const portrait = ownPortrait ? scaleCells(src.portrait!, src.portraitGrid!, GRIDS.portrait) : flowCells(landscape, GRIDS.portrait);
  const converted = !sameGrid(src.landscapeGrid, GRIDS.landscape) || !ownPortrait || !sameGrid(src.portraitGrid!, GRIDS.portrait);
  return { landscape, portrait, converted };
}

type ParsedPage = {
  order: number; hidden: boolean; landscape: [number, number]; portraitSame: boolean; portrait: [number, number];
  widgets: Array<{ type: string; topic: string; label: string; unit: string; hasRange: boolean; min: number; max: number; decimals: number;
    invert: boolean; landscape: Cell; portrait: Cell }>;
};

const layoutsOf = (parsed: ParsedPage): Layouts => ({
  landscape: parsed.widgets.map((w) => w.landscape),
  landscapeGrid: { cols: parsed.landscape[0], rows: parsed.landscape[1] },
  portrait: parsed.portraitSame ? null : parsed.widgets.map((w) => w.portrait),
  portraitGrid: parsed.portraitSame ? null : { cols: parsed.portrait[0], rows: parsed.portrait[1] },
});

/** Whether opening this document changes its layout (it is not on the standard grids, or has no portrait layout of its own). */
export const needsConversion = (parsed: ParsedPage): boolean => standardCells(layoutsOf(parsed)).converted;

/** What a parsed page document contains, as the editor's model. `key` comes from the file name or the project. */
export function pageFromParsed(parsed: ParsedPage, key: string): Page {
  const cells = standardCells(layoutsOf(parsed));
  const widgets: Widget[] = parsed.widgets.map((w, i) => ({
    id: i + 1, kind: w.type, topic: w.topic, label: w.label, unit: w.unit, decimals: w.decimals < 0 ? 0 : w.decimals,
    min: w.hasRange ? w.min : 0, max: w.hasRange ? w.max : 100, invert: w.invert, sample: "",
    landscape: cells.landscape[i], portrait: cells.portrait[i],
  }));
  return { key, order: parsed.order, hidden: parsed.hidden, widgets, nextId: widgets.length + 1 };
}

// ---- trusting stored pages ----

/**
 * A page from storage, a project file or the clipboard must have the right shape before it is trusted.
 * Older saves lack `sample`, and saves from the builder that had other grids and a shared portrait layout
 * carry `landscape`/`portrait` grids and `portraitSame`: those are moved onto the standard grids.
 */
export function asPage(v: unknown): Page | null {
  const p = v as Page & { landscape?: Grid; portrait?: Grid; portraitSame?: boolean };
  const cell = (c: unknown) => !!c && ["col", "row", "cols", "rows"].every((k) => Number.isInteger((c as Record<string, number>)[k]));
  const grid = (g: unknown): g is Grid => !!g && Number.isInteger((g as Grid).cols) && Number.isInteger((g as Grid).rows);
  const ok = !!p && typeof p.key === "string" && Number.isInteger(p.order) && typeof p.hidden === "boolean" &&
    Number.isInteger(p.nextId) && Array.isArray(p.widgets) &&
    p.widgets.every((w) => Number.isInteger(w.id) && typeof w.kind === "string" && typeof w.topic === "string" && typeof w.label === "string" &&
      typeof w.unit === "string" && typeof w.decimals === "number" && typeof w.min === "number" && typeof w.max === "number" &&
      typeof w.invert === "boolean" && cell(w.landscape) && cell(w.portrait));
  if (!ok) return null;
  const page: Page = { key: p.key, order: p.order, hidden: p.hidden, nextId: p.nextId, widgets: p.widgets.map((w) => ({ ...w, sample: typeof w.sample === "string" ? w.sample : "" })) };
  if (grid(p.landscape) && grid(p.portrait) && typeof p.portraitSame === "boolean") {
    const cells = standardCells({
      landscape: page.widgets.map((w) => w.landscape), landscapeGrid: p.landscape,
      portrait: p.portraitSame ? null : page.widgets.map((w) => w.portrait), portraitGrid: p.portraitSame ? null : p.portrait,
    });
    page.widgets = page.widgets.map((w, i) => ({ ...w, landscape: cells.landscape[i], portrait: cells.portrait[i] }));
  }
  return page;
}
