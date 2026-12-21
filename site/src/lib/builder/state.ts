// What the builder's parts share: the state the controller owns and the actions the parts call back into.
// No DOM, no logic -- main.ts implements Actions; view.ts, palette.ts and inspector.ts only read State.
import type { Limits, RenderResult, ValidateResult } from "./engine.ts";
import type { AlignMode, Cell, Layout, Page, Project, WidgetPatch } from "./model.ts";

export type Picture = Extract<RenderResult, { ok: true }>;

/** The parser's verdict on one page, and whether its key is usable. */
export interface PageCheck {
  verdict: ValidateResult;
  keyProblem: string | null;
}

export interface AppState {
  /** Every page of the project; `project.pages[active]` is `page`. */
  project: Project;
  active: number;
  /** The page being edited. */
  page: Page;
  /** The primary selected widget id (the one the form shows), or null. */
  selected: number | null;
  /** Every selected widget id, including the primary one (empty when nothing is selected). */
  multi: number[];
  /** The hold being edited / shown. */
  layout: Layout;
  /** The firmware parser's verdict on the current page. */
  verdict: ValidateResult;
  /** Why the current page's key is unusable, or null. */
  keyProblem: string | null;
  /** The same check for every page of the project, in order. */
  checks: PageCheck[];
  /** Why the current page's `order` clashes with another visible page, or null. */
  orderProblem: string | null;
  /** Whether the preview gives every widget a stand-in value instead of the board's "--". */
  sample: boolean;
  /** The last successful render, with the layout it was drawn for. */
  picture: { layout: Layout; image: Picture } | null;
}

/** A refused edit comes back as the sentence to show; accepted edits return null. */
export type Refusal = string | null;

export interface Actions {
  /** Selects a widget (or clears with null). `toggle` adds it to or removes it from the selection. */
  select(id: number | null, toggle?: boolean): void;
  /** Replaces the selection (a rubber-band or select all). */
  selectMany(ids: number[]): void;
  setLayout(layout: Layout): void;
  setCell(id: number, layout: Layout, cell: Cell): Refusal;
  /** Moves several widgets at once (a group drag or the arrow keys). */
  setCells(layout: Layout, cells: ReadonlyMap<number, Cell>): Refusal;
  addWidget(kind: string, layout: Layout, at: { col: number; row: number } | null): Refusal;
  removeWidgets(ids: readonly number[]): void;
  duplicate(ids: readonly number[]): Refusal;
  copy(ids: readonly number[]): void;
  /** Copy, then delete. */
  cut(ids: readonly number[]): void;
  /** Pastes what was copied, with its top-left corner on `at` (a cell of the layout shown) when given. */
  paste(at?: { col: number; row: number } | null): Refusal;
  /** Whether there is anything to paste. */
  canPaste(): boolean;
  selectAll(): void;
  align(mode: AlignMode): Refusal;
  /** Grows the widget's span until the board draws it at least as big as its kind needs. */
  growToFit(id: number): Refusal;
  patchWidget(id: number, patch: WidgetPatch): void;
  changeKind(id: number, kind: string): void;
  patchPage(patch: { key?: string; order?: number; hidden?: boolean }): void;
  /** A short message for the status line under the board. */
  note(text: string): void;
}

export interface Env {
  limits: Limits;
}
