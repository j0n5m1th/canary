// The telemetry Worker: records the hosted site's events in D1. It is its own Worker, on the route
// canary.jon-smith.dev/api/*, so the site's Worker stays script-free (docs/releasing.md, "Telemetry").
// It only writes. Reports are read with the owner's Cloudflare login (tools/telemetry.ts), so there is
// no address here that returns data. A record holds no IP address, user agent or anything else about the visitor.
import { parseEvent, type TelemetryEvent } from "../src/lib/telemetry/events.ts";

// The few parts of Cloudflare's API used here, so the types need no package.
interface Statement { bind(...values: unknown[]): Statement; run(): Promise<unknown> }
export interface Env {
  DB: { prepare(sql: string): Statement };
  LIMIT: { limit(options: { key: string }): Promise<{ success: boolean }> };
}

const ORIGIN = "https://canary.jon-smith.dev";
const MAX_BYTES = 1024;

const reply = (status: number) => new Response(null, { status, headers: { "cache-control": "no-store" } });

async function record(env: Env, e: TelemetryEvent): Promise<void> {
  await env.DB.prepare("INSERT INTO events (at, type, outcome, version) VALUES (?, ?, ?, ?)")
    .bind(Date.now(), e.type, e.type === "flash" ? e.outcome : null, e.type === "flash" ? e.version : null)
    .run();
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
    // Per type, so downloads from a classroom behind one address cannot use up its flashes.
    const { success } = await env.LIMIT.limit({ key: `${event.type}:${request.headers.get("cf-connecting-ip") ?? ""}` });
    if (!success) return reply(429);
    await record(env, event);
    return reply(204);
  },
};
