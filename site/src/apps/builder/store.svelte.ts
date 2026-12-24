// The page builder's controller. It owns the project and everything derived from it, applies edits (with
// undo), asks the firmware's parser (WebAssembly) whether each page is valid, and re-renders the picture
// with the firmware's own page code. The Svelte components only read it and call its `actions`; this file
// has no markup.
import { newWidget, paletteEntry } from "../../lib/builder/catalog.ts";
import { PageBuilderEngine, type CreateModule, type Limits } from "../../lib/builder/engine.ts";
import { History } from "../../lib/builder/history.ts";
import { watchPackageAlerts, type PackageAlert } from "../../lib/builder/hub_alerts.ts";
import {
  addCopy, addWidget, alignWidgets, asPage, blankProject, cellOf, clipboardText, needsConversion, pageFromParsed, pasteWidgets, patchPage,
  patchWidget, setCell, setCells, widgetsFromClipboard, type Cell, type Layout, type Page, type Project, type Widget,
} from "../../lib/builder/model.ts";
import { addPage, classifyFile, decodeShare, duplicateKeys, encodeShare, orderClashes, projectFileText, removePage, replacePage, uniqueKey } from "../../lib/builder/project.ts";
import { serializePage } from "../../lib/builder/serialize.ts";
import { growToMinimum } from "../../lib/builder/sizing.ts";
import { SYSTEMCORE } from "../../lib/target.ts";
import { send } from "../../lib/telemetry/client.ts";
import { robotSnippet, type Language } from "../../lib/builder/snippets.ts";
import type { Actions, AppState, PageCheck, Picture } from "../../lib/builder/state.ts";

/** The part of the File System Access API used to open and save a folder of pages. */
interface DirHandle {
  name: string;
  values(): AsyncIterable<{ kind: string; getFile(): Promise<File> }>;
  getFileHandle(name: string, options?: { create?: boolean }): Promise<{ createWritable(): Promise<{ write(data: string): Promise<void>; close(): Promise<void> }> }>;
}
declare global {
  interface Window { showDirectoryPicker?: (options?: { mode?: "read" | "readwrite" }) => Promise<DirHandle> }
}

const STORAGE_KEY = "pagebuilder.project.v1";
const OLD_STORAGE_KEY = "pagebuilder.page.v1";
const RENDER_DEBOUNCE_MS = 60;
const CONVERTED = "Its layout was moved onto the builder's standard grids (landscape 8 x 4, portrait 4 x 8).";

export interface Doc { project: Project; active: number }
export type OutputTab = "json" | Language;
export interface CellPos { col: number; row: number }
export interface Ghost { cell: Cell; ok: boolean }

/** What the board component offers the controller (the pointer and canvas details live there). */
export interface BoardApi {
  hoverCell(): CellPos | null;
  cancelDrag(): boolean;
  cellAtClient(x: number, y: number): CellPos | null;
}

export const MOD = typeof navigator !== "undefined" && /Mac|iPhone|iPad/i.test(navigator.platform || navigator.userAgent) ? "⌘" : "Ctrl+";

function loadSaved(): Doc | null {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) {
      const d = JSON.parse(raw) as { project?: { pages?: unknown[] }; active?: number };
      const pages = (d.project?.pages ?? []).map(asPage);
      if (pages.length > 0 && pages.every((p) => p !== null)) return { project: { pages: pages as Page[] }, active: Math.min(Math.max(0, d.active ?? 0), pages.length - 1) };
    }
    const old = localStorage.getItem(OLD_STORAGE_KEY); // the single-page builder's save
    const page = old ? asPage(JSON.parse(old)) : null;
    return page ? { project: { pages: [page] }, active: 0 } : null;
  } catch {
    return null;
  }
}

function save(doc: Doc): void {
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify(doc));
  } catch {
    // Private windows and blocked site data: the builder just doesn't remember.
  }
}

/** Loads the firmware's page code (built by scripts/build-pagebuilder-wasm.py into /pagebuilder/). */
export async function loadEngine(): Promise<PageBuilderEngine> {
  const base = new URL("/pagebuilder/", location.href);
  const glueUrl = new URL("pagebuilder.js", base).href;
  const glue = (await import(/* @vite-ignore */ glueUrl)) as { default: CreateModule };
  const compiled = await WebAssembly.compileStreaming(fetch(new URL("pagebuilder.wasm", base)));
  return PageBuilderEngine.create(glue.default, compiled);
}

export function download(name: string, text: string, type = "application/json"): void {
  const url = URL.createObjectURL(new Blob([text], { type }));
  const a = document.createElement("a");
  a.href = url;
  a.download = name;
  document.body.appendChild(a);
  a.click();
  a.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 10000);
}

export async function copyText(text: string, fallbackFrom?: HTMLTextAreaElement): Promise<void> {
  try {
    await navigator.clipboard.writeText(text);
  } catch {
    if (fallbackFrom) {
      fallbackFrom.select();
      document.execCommand("copy");
    }
  }
}

export interface PackageInfo { link: string; sums: string; sig: string; sha: string; version: string }

export class BuilderStore implements AppState {
  readonly engine: PageBuilderEngine;
  readonly limits: Limits;

  // ---- AppState (every field is replaced, never mutated, so raw state is enough) ----
  project = $state.raw<Project>(blankProject());
  active = $state.raw(0);
  page = $state.raw<Page>(blankProject().pages[0]);
  selected = $state.raw<number | null>(null);
  multi = $state.raw<number[]>([]);
  layout = $state.raw<Layout>("landscape");
  verdict = $state.raw<AppState["verdict"]>({ ok: true, widgets: 0 });
  keyProblem = $state.raw<string | null>(null);
  checks = $state.raw<PageCheck[]>([]);
  orderProblem = $state.raw<string | null>(null);
  sample = $state.raw(true);
  picture = $state.raw<{ layout: Layout; image: Picture } | null>(null);

  // ---- what the panels show ----
  outputTab = $state.raw<OutputTab>("json");
  json = $state.raw("");
  noteText = $state.raw("");
  /** Page index -> why its order clashes, from the last recheck(). */
  clashes = $state.raw(new Map<number, string>());
  /** Bumped by every change the board must react to by closing its context menu. */
  rev = $state.raw(0);
  canUndo = $state.raw(false);
  canRedo = $state.raw(false);
  ghosts = $state.raw<Ghost[]>([]);
  alerts = $state.raw<PackageAlert[]>([]);
  pkg = $state.raw<PackageInfo | null>(null);
  examples = $state.raw<string[]>([]);
  board: BoardApi | null = null;

  /** The preview's source JSON: an empty topic stands in for a placeholder so a widget just added draws. */
  private previewJson = "";
  private previewOk = false;
  private readonly undoLog = new History<Doc>();
  private clipboard: Widget[] = [];
  private renderTimer: number | undefined;
  private renderToken = 0;
  private noteTimer: number | undefined;
  private saveTimer: number | undefined;
  private folder: DirHandle | null = null;

  constructor(engine: PageBuilderEngine) {
    this.engine = engine;
    this.limits = engine.limits;
    const initial: Doc = loadSaved() ?? { project: blankProject(), active: 0 };
    this.project = initial.project;
    this.active = initial.active;
    this.page = initial.project.pages[initial.active];
    this.recheck();
    this.scheduleRender();
  }

  /** True in the Systemcore package build: no share link there (it would point at the board's own address). */
  get systemcoreTarget(): boolean {
    return SYSTEMCORE;
  }

  // ---- notes ----

  note = (text: string): void => {
    this.noteText = text;
    window.clearTimeout(this.noteTimer);
    if (text) this.noteTimer = window.setTimeout(() => { this.noteText = ""; }, 6000);
  };

  /** Shows a refusal (if any) in the status line. */
  say = (refusal: string | null): void => {
    if (refusal) this.note(refusal);
  };

  private snapshot(): Doc {
    return { project: this.project, active: this.active };
  }

  // ---- checking ----

  /** The parser's verdict on every page, and the JSON of the one being edited. */
  private recheck(): void {
    const engine = this.engine;
    this.checks = this.project.pages.map((p): PageCheck => {
      const key = engine.checkKey(p.key);
      return { verdict: engine.validate(serializePage(p, engine.kinds)), keyProblem: key.ok ? null : key.detail };
    });
    this.page = this.project.pages[this.active];
    this.json = serializePage(this.page, engine.kinds);
    this.previewJson = serializePage(this.page, engine.kinds, true);
    this.verdict = this.checks[this.active].verdict;
    this.previewOk = this.previewJson === this.json ? this.verdict.ok : engine.validate(this.previewJson).ok;
    this.keyProblem = this.checks[this.active].keyProblem;
    this.clashes = orderClashes(this.project);
    this.orderProblem = this.clashes.get(this.active) ?? null;
  }

  private changed(): void {
    this.rev++;
    this.canUndo = this.undoLog.canUndo;
    this.canRedo = this.undoLog.canRedo;
  }

  /** Once a different page is showing the picture is wrong: drop it and discard any render in flight. */
  private forgetPicture(): void {
    this.picture = null;
    this.renderToken++;
  }

  /** Applies a new document. `key` lets a run of keystrokes in one field be a single undo step. */
  apply(project: Project, active: number, opts: { multi?: number[]; key?: string | null } = {}): void {
    this.undoLog.record(this.snapshot(), opts.key ?? null);
    if (active !== this.active || project.pages.length !== this.project.pages.length) this.forgetPicture();
    this.project = project;
    this.active = active;
    this.recheck();
    const ids = new Set(this.page.widgets.map((w) => w.id));
    this.multi = (opts.multi ?? this.multi).filter((id) => ids.has(id));
    this.selected = this.multi.includes(this.selected ?? -1) ? this.selected : (this.multi[this.multi.length - 1] ?? null);
    window.clearTimeout(this.saveTimer);
    this.saveTimer = window.setTimeout(() => save(this.snapshot()), 200);
    this.changed();
    this.scheduleRender();
  }

  private commit(page: Page, opts: { multi?: number[]; key?: string | null } = {}): void {
    this.apply(replacePage(this.project, this.active, page), this.active, opts);
  }

  private widgetsById(ids: readonly number[]): Widget[] {
    return this.page.widgets.filter((w) => ids.includes(w.id));
  }

  private readonly noFit = "That does not fit: widgets stay inside the grid and never overlap.";
  private full(): string {
    return `A page holds at most ${this.limits.maxWidgets} widgets.`;
  }

  actions: Actions = {
    select: (id, toggle = false) => {
      if (id === null) this.multi = [];
      else if (toggle) this.multi = this.multi.includes(id) ? this.multi.filter((x) => x !== id) : [...this.multi, id];
      else this.multi = [id];
      this.selected = this.multi[this.multi.length - 1] ?? null;
      this.changed();
    },
    selectMany: (ids) => {
      this.multi = ids;
      this.selected = ids[ids.length - 1] ?? null;
      this.changed();
    },
    setLayout: (layout) => {
      this.layout = layout;
      this.changed();
      this.scheduleRender();
    },
    setCell: (id, layout, cell) => {
      const next = setCell(this.page, id, layout, cell);
      if (!next) return this.noFit;
      this.commit(next, { multi: [id] });
      return null;
    },
    setCells: (layout, cells) => {
      const next = setCells(this.page, layout, cells);
      if (!next) return this.noFit;
      this.commit(next);
      return null;
    },
    addWidget: (kind, layout, at) => {
      const entry = paletteEntry(kind)!;
      const next = addWidget(this.page, newWidget(entry), layout, at, this.limits.maxWidgets);
      if (!next) return this.page.widgets.length >= this.limits.maxWidgets ? this.full() : "There is no free room for it. Move something or delete a widget.";
      this.commit(next, { multi: [next.nextId - 1] });
      return null;
    },
    removeWidgets: (ids) => {
      this.commit({ ...this.page, widgets: this.page.widgets.filter((w) => !ids.includes(w.id)) }, { multi: [] });
    },
    duplicate: (ids) => {
      let page = this.page;
      const added: number[] = [];
      for (const w of this.widgetsById(ids)) {
        const next = addCopy(page, w, this.limits.maxWidgets);
        if (!next) return page.widgets.length >= this.limits.maxWidgets ? this.full() : "There is no free room for a copy.";
        added.push(next.nextId - 1);
        page = next;
      }
      this.commit(page, { multi: added });
      return null;
    },
    copy: (ids) => {
      this.clipboard = this.widgetsById(ids).map((w) => ({ ...w }));
      if (this.clipboard.length === 0) return;
      void navigator.clipboard?.writeText(clipboardText(this.clipboard)).catch(() => undefined); // best effort; paste also works without it
      this.note(`Copied ${this.clipboard.length} widget${this.clipboard.length === 1 ? "" : "s"}. Paste with ${MOD}V or right-click a cell, here or on another page.`);
    },
    cut: (ids) => {
      this.actions.copy(ids);
      if (this.clipboard.length > 0) this.actions.removeWidgets(ids);
    },
    canPaste: () => this.clipboard.length > 0,
    selectAll: () => {
      this.actions.selectMany(this.page.widgets.map((w) => w.id));
    },
    paste: (at = null) => {
      if (this.clipboard.length === 0) return `Nothing copied yet: select a widget and press ${MOD}C.`;
      const result = pasteWidgets(this.page, this.clipboard, this.layout, at, this.limits.maxWidgets);
      if (!result) return this.page.widgets.length + this.clipboard.length > this.limits.maxWidgets ? this.full() : "There is no free room to paste into.";
      this.commit(result.page, { multi: result.added });
      if (!result.placed) this.note("That spot is not free, so the paste went to the first free spots.");
      return null;
    },
    align: (mode) => {
      const next = alignWidgets(this.page, this.layout, this.multi, mode);
      if (!next) return "Aligning would put widgets on top of each other: move them apart first.";
      this.commit(next);
      return null;
    },
    growToFit: (id) => {
      const w = this.page.widgets.find((x) => x.id === id);
      const info = this.limits.kinds.find((k) => k.name === w?.kind);
      if (!w || !info) return null;
      const [pw, ph] = this.limits.landscape;
      const panel = this.layout === "portrait" ? { w: ph, h: pw } : { w: pw, h: ph };
      const cell = growToMinimum(this.page, this.layout, id, info, panel, this.limits.safeAreaInset, cellOf(this.page, w, this.layout));
      if (!cell) return "There is no free room to make it that big. Move the widgets next to it or make the grid bigger.";
      return this.actions.setCell(id, this.layout, cell);
    },
    patchWidget: (id, patch) => {
      this.commit(patchWidget(this.page, id, patch), { key: `w:${id}:${Object.keys(patch).join(",")}` });
    },
    changeKind: (id, kind) => {
      const entry = paletteEntry(kind);
      const w = this.page.widgets.find((x) => x.id === id);
      if (!entry || !w) return;
      const topic = w.topic; // empty stays empty: a generic kind asks for one, a preset takes none
      // A label still the old kind's own name follows the change; one the user wrote stays.
      const before = paletteEntry(w.kind);
      const label = w.label === (before?.label ?? before?.title) ? (entry.label ?? entry.title) : w.label;
      this.commit(patchWidget(this.page, id, { kind, topic, label, sample: "" }));
    },
    patchPage: (patch) => {
      this.commit(patchPage(this.page, patch), { key: `p:${Object.keys(patch).join(",")}` });
    },
    note: this.note,
  };

  // ---- pages and layout ----

  switchPage(i: number): void {
    if (i === this.active) return;
    this.active = i;
    this.selected = null;
    this.multi = [];
    this.forgetPicture();
    this.recheck();
    save(this.snapshot());
    this.changed();
    this.scheduleRender();
  }

  addBlankPage(): void {
    this.layout = "landscape";
    const project = addPage(this.project);
    this.apply(project, project.pages.length - 1, { multi: [] });
  }

  duplicatePage(): void {
    const copy: Page = { ...this.page, key: uniqueKey(this.project, this.page.key) };
    const project = addPage(this.project, copy); // takes a free order if the copy's is used
    this.apply(project, project.pages.length - 1, { multi: [] });
  }

  deletePage(): void {
    if (this.project.pages.length <= 1) return;
    const i = this.active;
    this.layout = "landscape";
    this.apply(removePage(this.project, i), Math.min(i, this.project.pages.length - 2), { multi: [] });
    this.note(`Deleted the page. Undo (${MOD}Z) brings it back.`);
  }

  startOver(): void {
    this.layout = "landscape";
    this.apply(blankProject(), 0, { multi: [] });
    this.note(`Cleared. Undo (${MOD}Z) brings it back.`);
  }

  private restore(doc: Doc): void {
    this.forgetPicture();
    this.layout = "landscape";
    this.project = doc.project;
    this.active = doc.active;
    this.multi = [];
    this.selected = null;
    this.recheck();
    save(this.snapshot());
    this.changed();
    this.scheduleRender();
  }
  undo = (): void => { const prev = this.undoLog.undo(this.snapshot()); if (prev) this.restore(prev); };
  redo = (): void => { const next = this.undoLog.redo(this.snapshot()); if (next) this.restore(next); };

  setSample(on: boolean): void {
    this.sample = on;
    this.scheduleRender();
  }

  /** Issues with the project as a whole, shown under the page tabs. */
  get projectIssues(): string[] {
    const dup = duplicateKeys(this.project);
    const issues: string[] = [];
    for (const k of dup) issues.push(`Two pages use the key "${k}": the board keeps only one of them.`);
    for (const [i, why] of this.clashes) if (i !== this.active) issues.push(`${this.project.pages[i].key}: ${why}`);
    if (this.project.pages.length > this.limits.maxPages) issues.push(`The board holds ${this.limits.maxPages} custom pages at once; this project has ${this.project.pages.length}.`);
    this.project.pages.forEach((p, i) => {
      const c = this.checks[i];
      if (!c || i === this.active) return;
      if (!c.verdict.ok) issues.push(`${p.key}: ${c.verdict.text}`);
      else if (c.keyProblem) issues.push(`${p.key}: the key ${c.keyProblem}`);
    });
    return issues;
  }

  /** Whether a page's tab is marked: parser refusal, bad key, duplicate key or order clash. */
  pageIsBad(i: number): boolean {
    const c = this.checks[i];
    if (!c) return false;
    return !c.verdict.ok || c.keyProblem !== null || duplicateKeys(this.project).has(this.project.pages[i].key) || this.clashes.has(i);
  }

  /** The code shown in the output box for the current tab. */
  get outputText(): string {
    return this.outputTab === "json" ? this.json : robotSnippet(this.outputTab, this.project.pages.map((p) => p.key));
  }

  // ---- rendering ----

  private scheduleRender(): void {
    window.clearTimeout(this.renderTimer);
    this.renderTimer = window.setTimeout(() => void this.renderNow(), RENDER_DEBOUNCE_MS);
  }

  private async renderNow(): Promise<void> {
    if (this.page.widgets.length === 0) {
      // An empty page is not one the board accepts, and nothing is left to draw: blank the screen.
      this.forgetPicture();
      return;
    }
    if (!this.previewOk) return; // keep the last good picture; the verdict says what is wrong
    const token = ++this.renderToken;
    const layout = this.layout;
    const result = await this.engine.render(this.previewJson, layout === "portrait", this.sample, this.page.widgets.map((w) => w.sample));
    if (token !== this.renderToken) return;
    if (!result.ok) {
      this.note(`The board refused the page: ${result.status}`);
      return;
    }
    this.picture = { layout, image: result };
  }

  // ---- opening and saving ----

  private isBlank = (p: Page): boolean => p.widgets.length === 0 && p.key === "MyPage";

  private keyFromName(name: string | undefined): string {
    const stem = (name ?? "").replace(/\.[^.]*$/, "").replace(/[^\w .-]/g, "");
    return stem !== "" && this.engine.checkKey(stem).ok ? stem : "Imported";
  }

  /** Opens a page document or a project file (text), or says why it cannot. Undoable. */
  openText(text: string, name?: string): boolean {
    const engine = this.engine;
    const opened = classifyFile(text);
    if (opened.kind === "error") {
      this.note(opened.message);
      return false;
    }
    const fail = (where: string, r: { text: string }) => {
      this.note(`Could not open ${where}: ${r.text}`);
      return false;
    };
    if (opened.kind === "page") {
      const parsed = engine.parse(opened.json);
      if (!parsed.ok) return fail(name ?? "that JSON", parsed);
      const page = pageFromParsed(parsed, this.keyFromName(name));
      const replaceBlank = this.project.pages.length === 1 && this.isBlank(this.project.pages[0]);
      const project = replaceBlank ? { pages: [page] } : addPage(this.project, page);
      this.layout = "landscape";
      this.apply(project, project.pages.length - 1, { multi: [] });
      const moved = needsConversion(parsed) ? ` ${CONVERTED}` : "";
      this.note(`Opened ${page.key} (${page.widgets.length} widgets).${moved} Undo (${MOD}Z) brings your previous work back.`);
      return true;
    }
    const pages: Page[] = [];
    let converted = false;
    for (const p of opened.pages) {
      // A saved project keeps each page as it was being edited (even a draft the board would refuse), so
      // opening it brings back exactly that; only a file without it is read through the strict parser.
      if (p.model) {
        pages.push({ ...p.model, key: p.key });
        continue;
      }
      const parsed = engine.parse(p.json);
      if (!parsed.ok) return fail(`page "${p.key}"`, parsed);
      pages.push(pageFromParsed(parsed, p.key));
      converted ||= needsConversion(parsed);
    }
    this.layout = "landscape";
    this.apply({ pages }, 0, { multi: [] });
    this.note(`Opened ${pages.length} page${pages.length === 1 ? "" : "s"}.${converted ? ` ${CONVERTED}` : ""} Undo (${MOD}Z) brings your previous work back.`);
    return true;
  }

  async openFile(file: File): Promise<void> {
    this.openText(await file.text(), file.name);
  }

  /** Opens every .json among `files` (a robot project's pages folder), one undoable step per page. */
  async openPageFiles(files: File[]): Promise<void> {
    files = files.filter((f) => f.name.toLowerCase().endsWith(".json")).sort((a, b) => a.name.localeCompare(b.name));
    if (files.length === 0) {
      this.note("That folder has no .json page files.");
      return;
    }
    for (const f of files) await this.openFile(f);
    this.note(`Opened ${files.length} page file${files.length === 1 ? "" : "s"} from the folder. Undo (${MOD}Z) steps back one page at a time.`);
  }

  /** "Open folder": the File System Access API where there is one (the folder is remembered for saving), else `fallback`. */
  async openFolder(fallback: () => void): Promise<void> {
    if (!window.showDirectoryPicker) {
      fallback();
      return;
    }
    try {
      const dir = await window.showDirectoryPicker({ mode: "readwrite" });
      const files: File[] = [];
      for await (const entry of dir.values()) if (entry.kind === "file") files.push(await entry.getFile());
      this.folder = dir;
      await this.openPageFiles(files);
    } catch (e) {
      if ((e as Error).name !== "AbortError") this.note(`Could not open that folder: ${(e as Error).message}`);
    }
  }

  async savePages(): Promise<void> {
    const bad = this.checks.findIndex((c) => !c.verdict.ok || c.keyProblem !== null);
    if (bad >= 0) {
      this.note(`${this.project.pages[bad].key} is not valid yet, so the board would refuse it. Fix it first: its tab is marked.`);
      return;
    }
    const files = this.project.pages.map((p) => ({ name: `${p.key}.json`, text: serializePage(p, this.engine.kinds) }));
    if (window.showDirectoryPicker) {
      try {
        this.folder ??= await window.showDirectoryPicker({ mode: "readwrite" });
        for (const f of files) {
          const w = await (await this.folder.getFileHandle(f.name, { create: true })).createWritable();
          await w.write(f.text);
          await w.close();
        }
        void send({ type: "download" });
        this.note(`Saved ${files.length} page${files.length === 1 ? "" : "s"} into ${this.folder.name}, replacing the files of the same names. Pages removed or renamed here are not deleted there.`);
      } catch (e) {
        if ((e as Error).name !== "AbortError") this.note(`Could not save into the folder: ${(e as Error).message}`);
      }
      return;
    }
    // No folder access: one download per page (a browser may ask once to allow several).
    for (const f of files) {
      download(f.name, f.text);
      await new Promise((r) => window.setTimeout(r, 250));
    }
    void send({ type: "download" });
    this.note(`Downloaded ${files.length} file${files.length === 1 ? "" : "s"}: copy them into the robot project's src/main/deploy/pages folder, replacing the old ones.`);
  }

  saveProject(): void {
    download("pages-project.json", projectFileText(this.project, this.engine.kinds));
  }

  async share(): Promise<void> {
    const link = `${location.origin}${location.pathname}#p=${await encodeShare(projectFileText(this.project, this.engine.kinds))}`;
    await copyText(link);
    this.note(`Link copied (${link.length} characters): anyone who opens it gets a copy of this project.`);
  }

  downloadCurrent(): void {
    download(`${this.page.key || "page"}.json`, this.json);
    void send({ type: "download" });
  }

  async loadExample(name: string): Promise<void> {
    const res = await fetch(`examples/${encodeURIComponent(name)}.json`);
    if (res.ok) this.openText(await res.text(), `${name}.json`);
    else this.note(`Could not load the example ${name}.`);
  }

  // ---- startup extras ----

  /** Fetches the examples list and the Systemcore package description, and opens a shared link. Once. */
  startup(): void {
    void (async () => {
      try {
        const r = await fetch("examples/index.json");
        if (r.ok) this.examples = (await r.json()) as string[];
      } catch {
        // No examples on this copy of the site.
      }
    })();
    // The Systemcore package is offered only where the site holds it. builder/systemcore-package.json always exists:
    // the build ships {"available": false} (which is also what the copy running on a Systemcore says), and
    // stage-site rewrites it when it stages the package. Asking for the package itself would log a 404 elsewhere.
    void (async () => {
      try {
        const r = await fetch("systemcore-package.json");
        if (!r.ok) return;
        const info = (await r.json()) as { available?: boolean; onSystemcore?: boolean; version?: string; file?: string; sha256?: string };
        // The copy running from the Systemcore package says so: it shows the board's version-mismatch alert.
        if (info.onSystemcore === true) watchPackageAlerts((alerts) => { this.alerts = alerts; });
        if (info.available !== true || !info.file || !/^[0-9A-Za-z._-]+$/.test(info.file)) return;
        const base = `../releases/latest/${info.file}`;
        this.pkg = { link: base, sums: `${base}.sha256`, sig: `${base}.sha256.sig`, sha: info.sha256 ?? "", version: info.version ? `(version ${info.version})` : "" };
      } catch {
        // No such file or not JSON: no link.
      }
    })();
    // A shared link opens as a new, undoable step.
    if (location.hash.startsWith("#p=")) {
      const encoded = location.hash.slice(3);
      window.history.replaceState(null, "", location.pathname + location.search);
      void decodeShare(encoded).then((text) => {
        if (text === null) this.note("That link could not be opened: it is damaged or from a newer version.");
        else this.openText(text, "shared project");
      });
    }
  }

  // ---- keyboard and clipboard shortcuts (document-level: the focus is rarely on the board) ----

  /** Installs the page-wide handlers; returns the function that removes them. */
  attachGlobalHandlers(): () => void {
    const typingIn = (t: EventTarget | null): boolean =>
      t instanceof HTMLElement && (t.isContentEditable || t instanceof HTMLTextAreaElement || t instanceof HTMLSelectElement ||
        (t instanceof HTMLInputElement && !["checkbox", "radio", "button", "submit", "reset", "file", "range"].includes(t.type)));
    const inMenu = (t: EventTarget | null): boolean => t instanceof HTMLElement && t.closest(".ctx-menu") !== null;
    const selectedText = (): boolean => (window.getSelection()?.toString() ?? "") !== "";
    const a = this.actions;

    const onKey = (e: KeyboardEvent) => {
      if (e.defaultPrevented || typingIn(e.target) || inMenu(e.target)) return;
      const mod = e.ctrlKey || e.metaKey;
      const k = e.key.toLowerCase();
      const ids = this.multi.slice();
      if (mod && !e.altKey) {
        if (k === "z" && !e.shiftKey) this.undo();
        else if (k === "y" || (k === "z" && e.shiftKey)) this.redo();
        else if (k === "a" && !selectedText()) a.selectAll();
        else if (k === "d" && ids.length > 0) this.say(a.duplicate(ids));
        else return;
        e.preventDefault();
        return;
      }
      if (mod || e.altKey) return;
      if (e.key === "Escape") {
        if (!this.board?.cancelDrag()) a.select(null);
      } else if ((e.key === "Delete" || e.key === "Backspace") && ids.length > 0) {
        a.removeWidgets(ids);
        e.preventDefault();
      }
    };
    const onCopy = (e: ClipboardEvent) => {
      if (typingIn(e.target) || inMenu(e.target) || selectedText() || this.multi.length === 0) return;
      a.copy(this.multi);
      e.clipboardData?.setData("text/plain", clipboardText(this.clipboard));
      e.preventDefault();
    };
    const onCut = (e: ClipboardEvent) => {
      if (typingIn(e.target) || inMenu(e.target) || selectedText() || this.multi.length === 0) return;
      a.cut(this.multi);
      e.clipboardData?.setData("text/plain", clipboardText(this.clipboard));
      e.preventDefault();
    };
    const onPaste = (e: ClipboardEvent) => {
      if (typingIn(e.target) || inMenu(e.target)) return;
      // What is on the system clipboard wins when it is widgets (another page, another tab); a clipboard with
      // something else on it is not ours to paste; an empty or unreadable one falls back to the last copy.
      const text = e.clipboardData?.getData("text/plain") ?? "";
      const fromSystem = text === "" ? null : widgetsFromClipboard(text);
      if (text !== "" && fromSystem === null) {
        this.note("The clipboard holds something other than widgets.");
        return;
      }
      if (fromSystem) this.clipboard = fromSystem;
      this.say(a.paste(this.board?.hoverCell() ?? null));
      e.preventDefault();
    };
    // Dropping a file anywhere on the page opens it (and keeps the browser from navigating to it).
    const onDragOver = (e: DragEvent) => { if (e.dataTransfer?.types.includes("Files")) e.preventDefault(); };
    const onDrop = async (e: DragEvent) => {
      if (!e.dataTransfer?.files.length) return;
      e.preventDefault();
      for (const f of Array.from(e.dataTransfer.files)) await this.openFile(f);
    };
    document.addEventListener("keydown", onKey);
    document.addEventListener("copy", onCopy);
    document.addEventListener("cut", onCut);
    document.addEventListener("paste", onPaste);
    window.addEventListener("dragover", onDragOver);
    window.addEventListener("drop", onDrop);
    return () => {
      document.removeEventListener("keydown", onKey);
      document.removeEventListener("copy", onCopy);
      document.removeEventListener("cut", onCut);
      document.removeEventListener("paste", onPaste);
      window.removeEventListener("dragover", onDragOver);
      window.removeEventListener("drop", onDrop);
    };
  }
}
