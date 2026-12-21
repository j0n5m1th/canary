// A project is the set of pages for one robot. This file is its saving, opening and sharing: pure
// functions over the model, plus the project file format and the share-link encoding.
import type { KindInfo } from "./engine.ts";
import type { Page, Project } from "./model.ts";
import { asPage, blankPage } from "./model.ts";
import { pageJson } from "./serialize.ts";

export const PROJECT_FORMAT = "page-builder-project";

/** `base`, or `base2`, `base3`, ... : the first key no other page in the project uses. */
export function uniqueKey(project: Project, base: string, ignoreIndex = -1): string {
  const taken = new Set(project.pages.filter((_, i) => i !== ignoreIndex).map((p) => p.key));
  if (!taken.has(base)) return base;
  const stem = base.replace(/\d+$/, "");
  for (let n = 2; ; n++) {
    const candidate = `${stem}${n}`;
    if (!taken.has(candidate)) return candidate;
  }
}

/** The orders the board's swipe uses: hidden pages are not in the swipe order, so their `order` counts for nothing. */
const visibleOrders = (project: Project, ignoreIndex = -1): Set<number> =>
  new Set(project.pages.filter((p, i) => !p.hidden && i !== ignoreIndex).map((p) => p.order));

/**
 * The orders the builder hands out and offers: 0 to 7, one per page the board holds (8). The firmware accepts
 * -1000 to 1000, but with at most 8 custom pages there is never a reason for more.
 */
export const ORDER_FIRST = 0;
export const ORDER_LAST = 7;

/** An order no visible page uses: one past the highest, or the lowest free one once that passes ORDER_LAST. */
export function nextOrder(project: Project, ignoreIndex = -1): number {
  const taken = visibleOrders(project, ignoreIndex);
  const top = Math.max(...taken, ORDER_FIRST - 1) + 1;
  if (top <= ORDER_LAST) return top;
  for (let n = ORDER_FIRST; n <= ORDER_LAST; n++) if (!taken.has(n)) return n;
  return ORDER_LAST;
}

/**
 * Pages whose `order` another visible page also uses, with the sentence to show for each. The swipe target
 * would be ambiguous, so the board keeps only the first (by key) of them; a hidden page is never in the clash.
 */
export function orderClashes(project: Project): Map<number, string> {
  const out = new Map<number, string>();
  project.pages.forEach((p, i) => {
    if (p.hidden) return;
    const others = project.pages.filter((q, j) => j !== i && !q.hidden && q.order === p.order).map((q) => `"${q.key}"`);
    if (others.length > 0) out.set(i, `Order ${p.order} is also used by ${others.join(", ")}. Give each page its own order: the board shows only one of them.`);
  });
  return out;
}

export function addPage(project: Project, page?: Page): Project {
  const fresh = page ?? blankPage();
  const order = fresh.hidden || !visibleOrders(project).has(fresh.order) ? fresh.order : nextOrder(project);
  return { pages: [...project.pages, { ...fresh, key: uniqueKey(project, fresh.key), order }] };
}

export const removePage = (project: Project, index: number): Project => ({ pages: project.pages.filter((_, i) => i !== index) });

export const replacePage = (project: Project, index: number, page: Page): Project =>
  ({ pages: project.pages.map((p, i) => (i === index ? page : p)) });

/** Keys used by more than one page: the board would keep only one of each. */
export function duplicateKeys(project: Project): Set<string> {
  const seen = new Set<string>();
  const dup = new Set<string>();
  for (const p of project.pages) (seen.has(p.key) ? dup : seen).add(p.key);
  return dup;
}

// ---- the project file ----

/** `page` is the page document (what the board reads); `model` is the page as the editor holds it, which
 * also keeps a draft the board would refuse (no widgets yet, a missing label). */
export interface ProjectFilePage { key: string; page: unknown; model?: unknown }

/** The file text: every page as its document and as the editor holds it, under its key. */
export function projectFileText(project: Project, kinds: ReadonlyMap<string, KindInfo>): string {
  const pages = project.pages.map((p) => ({ key: p.key, page: pageJson(p, kinds), model: p }));
  return JSON.stringify({ format: PROJECT_FORMAT, version: 1, pages }, null, 2) + "\n";
}

export type Opened =
  | { kind: "project"; pages: Array<{ key: string; json: string; model: Page | null }> }
  | { kind: "page"; json: string }
  | { kind: "error"; message: string };

/** Tells a project file from a single page document, and gives the page documents as JSON text. */
export function classifyFile(text: string): Opened {
  const clean = text.replace(/^﻿/, "");
  let doc: unknown;
  try {
    doc = JSON.parse(clean);
  } catch {
    // Not JSON at all: hand it to the page parser, which says where the syntax error is.
    return { kind: "page", json: clean };
  }
  const o = doc as { format?: unknown; pages?: unknown } | null;
  if (o && typeof o === "object" && o.format === PROJECT_FORMAT) {
    if (!Array.isArray(o.pages) || o.pages.length === 0) return { kind: "error", message: "The project file has no pages." };
    const pages: Array<{ key: string; json: string; model: Page | null }> = [];
    for (const [i, entry] of (o.pages as ProjectFilePage[]).entries()) {
      if (!entry || typeof entry.key !== "string" || typeof entry.page !== "object" || entry.page === null) {
        return { kind: "error", message: `Page ${i + 1} of the project file is malformed.` };
      }
      pages.push({ key: entry.key, json: JSON.stringify(entry.page), model: entry.model === undefined ? null : asPage(entry.model) });
    }
    return { kind: "project", pages };
  }
  return { kind: "page", json: clean };
}

// ---- share links ----

const toBase64Url = (bytes: Uint8Array): string => {
  let s = "";
  for (const b of bytes) s += String.fromCharCode(b);
  return btoa(s).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
};

const fromBase64Url = (text: string): Uint8Array => {
  const s = atob(text.replace(/-/g, "+").replace(/_/g, "/"));
  return Uint8Array.from(s, (c) => c.charCodeAt(0));
};

async function pipe(bytes: Uint8Array, stream: CompressionStream | DecompressionStream): Promise<Uint8Array> {
  const out = new Response(new Blob([bytes as BlobPart]).stream().pipeThrough(stream));
  return new Uint8Array(await out.arrayBuffer());
}

/** Text for a URL fragment: `z.` + deflate (when the browser can), else `u.` + the bytes as they are. */
export async function encodeShare(fileText: string): Promise<string> {
  const bytes = new TextEncoder().encode(fileText);
  if (typeof CompressionStream !== "undefined") return "z." + toBase64Url(await pipe(bytes, new CompressionStream("deflate-raw")));
  return "u." + toBase64Url(bytes);
}

/** The inverse of encodeShare; null when the text is not one of ours. */
export async function decodeShare(text: string): Promise<string | null> {
  try {
    const kind = text.slice(0, 2);
    const bytes = fromBase64Url(text.slice(2));
    if (kind === "u.") return new TextDecoder().decode(bytes);
    if (kind === "z." && typeof DecompressionStream !== "undefined") return new TextDecoder().decode(await pipe(bytes, new DecompressionStream("deflate-raw")));
  } catch {
    // fall through
  }
  return null;
}
