// The telemetry Worker: records the hosted site's events in D1. It is its own Worker, on the route
// canary.jon-smith.dev/api/*, so the site's Worker stays script-free (docs/releasing.md, "Telemetry").
// It only writes. Reports are read with the owner's Cloudflare login (tools/telemetry.ts), so there is
// no address here that returns data. It never stores the IP address or the user agent.
import { parseEvent, type TelemetryEvent } from "../src/lib/telemetry/events.ts";

// The few parts of Cloudflare's API used here, so the types need no package.
interface Statement { bind(...values: unknown[]): Statement; run(): Promise<unknown> }
export interface Env {
  DB: { prepare(sql: string): Statement };
  LIMIT: { limit(options: { key: string }): Promise<{ success: boolean }> };
}

const ORIGIN = "https://canary.jon-smith.dev";
const MAX_BYTES = 1024;

export function browserOf(ua: string): string {
  if (/\bEdgA?\//.test(ua)) return "Edge";
  if (/\bOPR\//.test(ua)) return "Opera";
  if (/\b(Firefox|FxiOS)\//.test(ua)) return "Firefox";
  if (/\b(Chrome|CriOS)\//.test(ua)) return "Chrome";
  if (/\bSafari\//.test(ua)) return "Safari";
  return "Other";
}

export function systemOf(ua: string): string {
  if (/Android/.test(ua)) return "Android";
  if (/iPhone|iPad/.test(ua)) return "iOS";
  if (/Windows/.test(ua)) return "Windows";
  if (/CrOS/.test(ua)) return "ChromeOS";
  if (/Macintosh/.test(ua)) return "macOS";
  if (/Linux/.test(ua)) return "Linux";
  return "Other";
}

const reply = (status: number) => new Response(null, { status, headers: { "cache-control": "no-store" } });

async function record(env: Env, e: TelemetryEvent, request: Request): Promise<void> {
  const ua = request.headers.get("user-agent") ?? "";
  const country = request.headers.get("cf-ipcountry");
  await env.DB.prepare(
    "INSERT INTO events (at, type, path, referrer, visit, outcome, version, team, browser, system, country) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
  ).bind(
    Date.now(), e.type,
    e.type === "pageview" ? e.path : null, e.type === "pageview" ? e.referrer : null, e.type === "pageview" && e.visit ? 1 : 0,
    e.type === "flash" ? e.outcome : null, e.type === "flash" ? e.version : null, e.type === "pageview" ? null : e.team,
    browserOf(ua), systemOf(ua), country,
  ).run();
}

export default {
  async fetch(request: Request, env: Env): Promise<Response> {
    if (new URL(request.url).pathname !== "/api/events") return reply(404);
    if (request.method !== "POST") return reply(405);
    // Keeps other sites' pages out. A script can still forge it: the data is self-reported (see the docs).
    if (request.headers.get("origin") !== ORIGIN) return reply(403);
    if (Number(request.headers.get("content-length") ?? 0) > MAX_BYTES) return reply(413);
    const body = await request.text();
    if (body.length > MAX_BYTES) return reply(413);
    let event: TelemetryEvent | null = null;
    try { event = parseEvent(JSON.parse(body)); } catch { /* not JSON */ }
    if (!event) return reply(400);
    // Per type, so a classroom of page views behind one address cannot use up its flashes.
    const { success } = await env.LIMIT.limit({ key: `${event.type}:${request.headers.get("cf-connecting-ip") ?? ""}` });
    if (!success) return reply(429);
    await record(env, event, request);
    return reply(204);
  },
};
