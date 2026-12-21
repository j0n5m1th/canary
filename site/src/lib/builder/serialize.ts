// Page model -> the JSON a robot program publishes to /Canary/Pages/<key> (docs/nt4-api.md "Custom pages").
// Writes only the members a widget kind uses (the firmware's own table, see catalog.ts): required ones
// always, optional ones only when set, never a forbidden one -- the parser rejects those.
import { GRIDS, type Cell, type Page, type Widget } from "./model.ts";
import type { KindInfo } from "./engine.ts";

type Json = string | number | boolean | Json[] | { [k: string]: Json };

function cellJson(c: Cell): Json {
  return { at: [c.col, c.row], size: [c.cols, c.rows] };
}

/** Pretty-prints with objects spread over lines and every array/cell on one line, like the examples. */
function write(v: Json, indent: string): string {
  if (Array.isArray(v)) {
    if (!v.some((x) => typeof x === "object")) return "[" + v.map((x) => write(x, indent)).join(", ") + "]";
    const inner = indent + "  ";
    return "[\n" + v.map((x) => inner + write(x, inner)).join(",\n") + `\n${indent}]`;
  }
  if (typeof v !== "object") return JSON.stringify(v);
  const entries = Object.entries(v);
  // A one-line object only when it holds nothing but plain values and short arrays (a cell, a grid).
  const flat = entries.every(([, x]) => typeof x !== "object" || Array.isArray(x));
  if (flat && entries.length <= 2) return "{ " + entries.map(([k, x]) => `${JSON.stringify(k)}: ${write(x, indent)}`).join(", ") + " }";
  const inner = indent + "  ";
  return "{\n" + entries.map(([k, x]) => `${inner}${JSON.stringify(k)}: ${write(x, inner)}`).join(",\n") + `\n${indent}}`;
}

/** What stands in for a widget's empty topic in the preview picture (a page with an empty topic is not valid). */
export const PREVIEW_TOPIC = "/Preview/Unset";

export function widgetJson(w: Widget, kinds: ReadonlyMap<string, KindInfo>, preview = false): Json {
  const use = kinds.get(w.kind)?.use;
  const out: { [k: string]: Json } = { type: w.kind };
  if (use && use.topic > 0) out.topic = preview && w.topic === "" ? PREVIEW_TOPIC : w.topic;
  // A label is required of the generic kinds; a preset has a default of its own, written only when changed.
  if (!use || use.label === 2 || (w.label !== "" && w.label !== kinds.get(w.kind)?.defaultLabel)) out.label = w.label;
  if (use && use.min > 0) { out.min = w.min; out.max = w.max; }
  if (use && use.decimals > 0) out.decimals = w.decimals;
  if (use && use.unit > 0 && w.unit !== "") out.unit = w.unit;
  if (use && use.invert > 0 && w.invert) out.invert = true;
  out.landscape = cellJson(w.landscape);
  out.portrait = cellJson(w.portrait);
  return out;
}

export function pageJson(page: Page, kinds: ReadonlyMap<string, KindInfo>, preview = false): Json {
  const out: { [k: string]: Json } = { version: 1, order: page.order };
  if (page.hidden) out.hidden = true;
  out.landscape = { grid: [GRIDS.landscape.cols, GRIDS.landscape.rows] };
  out.portrait = { grid: [GRIDS.portrait.cols, GRIDS.portrait.rows] };
  out.widgets = page.widgets.map((w) => widgetJson(w, kinds, preview));
  return out;
}

/** `preview`: the document the picture is drawn from, with a stand-in topic where one is still empty. */
export function serializePage(page: Page, kinds: ReadonlyMap<string, KindInfo>, preview = false): string {
  return write(pageJson(page, kinds, preview), "") + "\n";
}
