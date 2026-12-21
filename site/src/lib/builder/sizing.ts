// Widget sizes in pixels, and the smallest span a kind needs. The board draws a "too small" placeholder
// below a kind's minimum (widget_min_sizes.h, reported per kind by KindInfo.min); this is that same rule
// so the editor can say how big a widget is, what it needs, and grow a widget to fit.
import type { KindInfo } from "./engine.ts";
import { cellRect, type Size } from "./geometry.ts";
import { canPlace, gridOf, type Cell, type Layout, type Page } from "./model.ts";

/** widget_too_small(): [min_w, min_h, min_long, alt_w, alt_h]; a widget is big enough if it meets the main
 * minimum (including the floor on its longer side) or the alternate rectangle. */
export function tooSmall(min: KindInfo["min"], w: number, h: number): boolean {
  const [minW, minH, minLong, altW, altH] = min;
  if (minW === 0 && minH === 0) return false; // a kind with no minimum
  if (w >= minW && h >= minH && Math.max(w, h) >= minLong) return false;
  return !(altW > 0 && w >= altW && h >= altH);
}

/** A sentence for the inspector: what the widget needs. */
export function minimumText(min: KindInfo["min"]): string {
  const [minW, minH, minLong, altW, altH] = min;
  if (minW === 0 && minH === 0) return "no minimum size";
  const main = `${minW} x ${minH} px${minLong > 0 ? ` (and ${minLong} px on its longer side)` : ""}`;
  return altW > 0 ? `${main}, or ${altW} x ${altH} px` : main;
}

/** The smallest growth of a widget's span (keeping its top-left cell) that is big enough, or null. */
export function growToMinimum(page: Page, layout: Layout, id: number, info: KindInfo, panel: Size, inset: number, current: Cell): Cell | null {
  const grid = gridOf(page, layout);
  let best: { cell: Cell; area: number } | null = null;
  for (let rows = current.rows; rows <= grid.rows - current.row; rows++) {
    for (let cols = current.cols; cols <= grid.cols - current.col; cols++) {
      const cell = { ...current, cols, rows };
      const r = cellRect(panel, inset, grid, cell);
      if (tooSmall(info.min, r.w, r.h) || !canPlace(page, layout, cell, id)) continue;
      if (!best || cols * rows < best.area) best = { cell, area: cols * rows };
    }
  }
  return best?.cell ?? null;
}
