// The firmware's page code, run in WebAssembly (tools/pagebuilder/, built by
// scripts/build-pagebuilder-wasm.py): the strict page parser (page_def_json.c) for validation and the
// real page_manager + LVGL widgets for the picture. No DOM here, so Node can drive it in tests.
//
// page_manager and the widgets keep file-scope state, so one module instance renders ONE picture. The
// engine therefore keeps one long-lived instance for validate()/limits and builds a fresh instance from
// the same compiled WebAssembly.Module for every render() (about 10 ms).

export type MemberUse = 0 | 1 | 2; // 0 = forbidden, 1 = optional, 2 = required

export interface KindInfo {
  name: string;
  /** A preset's label when the page gives none ("" for every other kind). */
  defaultLabel: string;
  use: { topic: MemberUse; label: MemberUse; min: MemberUse; max: MemberUse; decimals: MemberUse; unit: MemberUse; invert: MemberUse };
  /** Smallest widget in pixels: [width, height, longer side, alt width, alt height] (0 = none). */
  min: [number, number, number, number, number];
}

export interface Limits {
  version: number;
  maxBytes: number;
  /** Custom pages the board holds at once. */
  maxPages: number;
  maxWidgets: number;
  gridMax: number;
  orderMin: number;
  orderMax: number;
  keyMax: number;
  topicMax: number;
  labelMax: number;
  unitMax: number;
  decimalsMax: number;
  commandBaseMax: number;
  selectableBaseMax: number;
  cameraKeyPrefix: string;
  /** The panel in landscape, in pixels. */
  landscape: [number, number];
  safeAreaInset: number;
  kinds: KindInfo[];
  errorCodes: string[];
}

export type ValidateResult =
  | { ok: true; widgets: number }
  | { ok: false; code: string; path: string; detail: string; text: string };

/** A page document as the parser read it: what a file contains, in the editor's terms. */
export interface ParsedPage {
  ok: true;
  order: number;
  hidden: boolean;
  landscape: [number, number];
  portraitSame: boolean;
  portrait: [number, number];
  widgets: Array<{
    type: string;
    topic: string;
    label: string;
    unit: string;
    hasRange: boolean;
    min: number;
    max: number;
    /** -1 when the kind takes none. */
    decimals: number;
    invert: boolean;
    landscape: { col: number; row: number; cols: number; rows: number };
    portrait: { col: number; row: number; cols: number; rows: number };
  }>;
}

export interface WidgetRect { x: number; y: number; w: number; h: number; tooSmall: boolean }

export type RenderResult =
  | { ok: true; width: number; height: number; rgba: Uint8ClampedArray; widgets: WidgetRect[]; status: string }
  | { ok: false; status: string };

/** What the Emscripten glue (pagebuilder.js) gives us; only the parts used here. */
interface Module {
  _malloc(n: number): number;
  _free(p: number): void;
  _pb_limits(): number;
  _pb_validate(json: number, len: number): number;
  _pb_parse(json: number, len: number): number;
  _pb_check_key(key: number, len: number): number;
  _pb_render(json: number, len: number, portrait: number, sample: number, overrides: number): number;
  _pb_width(): number;
  _pb_height(): number;
  _pb_framebuffer(): number;
  _pb_info(): number;
  UTF8ToString(p: number): string;
  HEAPU8: Uint8Array;
  HEAPU16: Uint16Array;
}

export type CreateModule = (opts: Record<string, unknown>) => Promise<Module>;

export class PageBuilderEngine {
  readonly limits: Limits;
  readonly kinds: ReadonlyMap<string, KindInfo>;

  private readonly create: CreateModule;
  private readonly compiled: WebAssembly.Module;
  private readonly resident: Module;

  private constructor(create: CreateModule, compiled: WebAssembly.Module, resident: Module, limits: Limits) {
    this.create = create;
    this.compiled = compiled;
    this.resident = resident;
    this.limits = limits;
    this.kinds = new Map(limits.kinds.map((k) => [k.name, k]));
  }

  static async create(create: CreateModule, compiled: WebAssembly.Module): Promise<PageBuilderEngine> {
    const resident = await instantiate(create, compiled);
    const limits = JSON.parse(resident.UTF8ToString(resident._pb_limits())) as Limits;
    return new PageBuilderEngine(create, compiled, resident, limits);
  }

  /** The board's own verdict on a page document (the same parser and the same message). */
  validate(json: string | Uint8Array): ValidateResult {
    const m = this.resident;
    return JSON.parse(withBytes(m, json, (p, n) => m.UTF8ToString(m._pb_validate(p, n)))) as ValidateResult;
  }

  /** What a page document contains, or the parser's complaint (the same one validate() gives). */
  parse(json: string | Uint8Array): ParsedPage | Exclude<ValidateResult, { ok: true }> {
    const m = this.resident;
    return JSON.parse(withBytes(m, json, (p, n) => m.UTF8ToString(m._pb_parse(p, n))));
  }

  /** The page key's rules: the firmware's key check plus a clash with a built-in page. */
  checkKey(key: string): { ok: true } | { ok: false; detail: string } {
    const m = this.resident;
    return JSON.parse(withBytes(m, key, (p, n) => m.UTF8ToString(m._pb_check_key(p, n)))) as { ok: true } | { ok: false; detail: string };
  }

  /**
   * Renders the page as the board would show it, in landscape or portrait. With `sample`, every widget
   * gets a stand-in value (123 for a number, true for a boolean, ...) instead of the board's "--".
   * `overrides[i]` is what to preview widget i with ("" = the default; see install_sample_data()).
   */
  async render(json: string | Uint8Array, portrait: boolean, sample = false, overrides: string[] = []): Promise<RenderResult> {
    const m = await instantiate(this.create, this.compiled);
    const failed = withBytes(m, json, (p, n) => withBytes(m, overrides.join("\n"), (o) => m._pb_render(p, n, portrait ? 1 : 0, sample ? 1 : 0, o))) !== 0;
    const info = JSON.parse(m.UTF8ToString(m._pb_info())) as { ok: boolean; status: string; widgets?: WidgetRect[] };
    if (failed || !info.ok) return { ok: false, status: info.status };
    const width = m._pb_width();
    const height = m._pb_height();
    const base = m._pb_framebuffer() >> 1;
    const px = m.HEAPU16.subarray(base, base + width * height);
    const rgba = new Uint8ClampedArray(width * height * 4);
    for (let i = 0; i < px.length; i++) {
      const v = px[i];
      const r = (v >> 11) & 31;
      const g = (v >> 5) & 63;
      const b = v & 31;
      rgba[i * 4] = (r << 3) | (r >> 2);
      rgba[i * 4 + 1] = (g << 2) | (g >> 4);
      rgba[i * 4 + 2] = (b << 3) | (b >> 2);
      rgba[i * 4 + 3] = 255;
    }
    return { ok: true, width, height, rgba, widgets: info.widgets ?? [], status: info.status };
  }
}

function instantiate(create: CreateModule, compiled: WebAssembly.Module): Promise<Module> {
  return create({
    // Reuse the one compiled module; the glue would otherwise fetch and compile the .wasm every time.
    instantiateWasm(imports: WebAssembly.Imports, done: (instance: WebAssembly.Instance, module: WebAssembly.Module) => void) {
      WebAssembly.instantiate(compiled, imports).then((instance) => done(instance, compiled));
      return {};
    },
    print: () => {}, // the firmware's debug log goes to stdout
    printErr: () => {},
  });
}

/** Hands `data` (text, or raw bytes such as a file that may not be valid UTF-8) to the module. */
function withBytes<T>(m: Module, data: string | Uint8Array, f: (ptr: number, len: number) => T): T {
  const bytes = typeof data === "string" ? new TextEncoder().encode(data) : data;
  const n = bytes.length;
  const p = m._malloc(n + 1);
  m.HEAPU8.set(bytes, p);
  m.HEAPU8[p + n] = 0;
  try {
    return f(p, n);
  } finally {
    m._free(p);
  }
}
