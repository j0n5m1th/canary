// Where grid cells sit on the panel, in panel pixels. The page container pads every edge by the safe-area
// inset and lays its cells out as equal tracks with the same 4 px gap between rows and between columns
// (page_manager.cpp, PAGE_MANAGER_GRID_GAP_PX). The editor uses this for the grid lines and for
// turning a pointer position into a cell; the widgets themselves are positioned from LVGL's own coordinates
// (WidgetRect), and a test keeps this within a pixel of those.
import type { Cell, Grid } from "./model.ts";

export const GAP_COLUMN_PX = 4;
export const GAP_ROW_PX = 4;

export interface Size { w: number; h: number }
export interface Rect { x: number; y: number; w: number; h: number }

const track = (total: number, n: number, gap: number): number => (total - gap * (n - 1)) / n;

export function cellRect(panel: Size, inset: number, grid: Grid, cell: Cell): Rect {
  const tw = track(panel.w - 2 * inset, grid.cols, GAP_COLUMN_PX);
  const th = track(panel.h - 2 * inset, grid.rows, GAP_ROW_PX);
  return {
    x: inset + cell.col * (tw + GAP_COLUMN_PX),
    y: inset + cell.row * (th + GAP_ROW_PX),
    w: cell.cols * tw + (cell.cols - 1) * GAP_COLUMN_PX,
    h: cell.rows * th + (cell.rows - 1) * GAP_ROW_PX,
  };
}

/** Distance in pixels between the starts of neighboring columns / rows. */
export function stride(panel: Size, inset: number, grid: Grid): { x: number; y: number } {
  return {
    x: track(panel.w - 2 * inset, grid.cols, GAP_COLUMN_PX) + GAP_COLUMN_PX,
    y: track(panel.h - 2 * inset, grid.rows, GAP_ROW_PX) + GAP_ROW_PX,
  };
}

/** The cell under a panel-pixel point, clamped onto the grid (a point in the margin picks the edge cell). */
export function pointToCell(panel: Size, inset: number, grid: Grid, px: number, py: number): { col: number; row: number } {
  const s = stride(panel, inset, grid);
  const clamp = (v: number, n: number) => Math.max(0, Math.min(n - 1, v));
  return { col: clamp(Math.floor((px - inset) / s.x), grid.cols), row: clamp(Math.floor((py - inset) / s.y), grid.rows) };
}
