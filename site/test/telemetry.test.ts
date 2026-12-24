import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { DatabaseSync, type SQLInputValue } from "node:sqlite";
import { test } from "node:test";
import { parseEvent, type TelemetryEvent } from "../src/lib/telemetry/events.ts";
import worker, { type Env } from "../telemetry/worker.ts";
import { localDay, parseArgs, parseWhen, REPORTS, reportSql, shapeRows, toCsv } from "../tools/telemetry.ts";

const HOST = "https://canary.jon-smith.dev";
const CHROME = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/154.0.0.0 Safari/537.36";

/** The Worker's bindings over a real SQLite database made by the real migration. */
function setup() {
  const db = new DatabaseSync(":memory:");
  db.exec(readFileSync(new URL("../telemetry/migrations/0001_events.sql", import.meta.url), "utf8"));
  const keys: string[] = [];
  const state = { allow: true };
  const env: Env = {
    DB: { prepare: (sql) => {
      let args: SQLInputValue[] = [];
      const s = { bind: (...v: unknown[]) => { args = v as SQLInputValue[]; return s; }, run: async () => db.prepare(sql).run(...args) };
      return s;
    } },
    LIMIT: { limit: async ({ key }) => { keys.push(key); return { success: state.allow }; } },
  };
  const post = (body: unknown, headers: Record<string, string> = {}, path = "/api/events", method = "POST") => worker.fetch(new Request(HOST + path, {
    method, headers: { origin: HOST, "user-agent": CHROME, "cf-connecting-ip": "203.0.113.9", "cf-ipcountry": "US", ...headers },
    body: method === "GET" ? undefined : typeof body === "string" ? body : JSON.stringify(body),
  }), env).then((r) => r.status);
  const rows = () => db.prepare("SELECT * FROM events ORDER BY id").all().map((r) => ({ ...r }));
  const report = (name: string, from = 0, to = 9e15) => shapeRows(name, db.prepare(reportSql(name, { from, to })).all().map((r) => ({ ...r })) as never);
  return { db, keys, state, post, rows, report };
}

test("events: only known shapes pass, and unknown fields are dropped", () => {
  const good: TelemetryEvent[] = [
    { type: "flash", outcome: "ok", version: "1.2.3" },
    { type: "flash", outcome: "device", version: null },
    { type: "download" },
  ];
  for (const e of good) assert.deepEqual(parseEvent({ ...e, team: 1234 }), e);
  for (const bad of [null, 1, "x", [], {}, { type: "other" }, { type: "team", team: 1 }, { type: "pageview", path: "/" },
    { type: "flash", outcome: "great" }, { type: "flash", outcome: "ok", version: "<b>" }]) {
    assert.equal(parseEvent(bad), null, JSON.stringify(bad));
  }
});

test("worker: records an event, and nothing about the visitor", async () => {
  const { post, rows, keys } = setup();
  assert.equal(await post({ type: "flash", outcome: "ok", version: "1.2.3" }), 204);
  const [{ id, at, ...row }] = rows();
  assert.ok(id && Math.abs(Number(at) - Date.now()) < 5000);
  assert.deepEqual(row, { type: "flash", outcome: "ok", version: "1.2.3" });
  assert.deepEqual(keys, ["flash:203.0.113.9"]);
});

test("worker: refuses everything else, and stores nothing", async () => {
  const { post, rows, state } = setup();
  const ok = { type: "download" };
  assert.equal(await post(ok, {}, "/api/other"), 404);
  assert.equal(await post(ok, {}, "/api/events", "GET"), 405);
  assert.equal(await post(ok, { origin: "https://evil.example" }), 403);
  assert.equal(await post("x".repeat(2000)), 413);
  assert.equal(await post("not json"), 400);
  assert.equal(await post({ type: "flash", outcome: "ok'); DROP TABLE events" }), 400);
  state.allow = false;
  assert.equal(await post(ok), 429);
  assert.deepEqual(rows(), []);
});

test("reports: totals, days and outcomes, bound by time", async () => {
  const { db, post, report } = setup();
  const at = [new Date(2026, 0, 5, 9, 0), new Date(2026, 0, 5, 23, 30), new Date(2026, 1, 1, 12, 0), new Date(2026, 1, 2, 12, 0)].map((d) => d.getTime());
  const events = [
    { type: "flash", outcome: "ok", version: "1.0.0" },
    { type: "flash", outcome: "verify", version: "1.0.0" },
    { type: "flash", outcome: "logs", version: "1.1.0" },
    { type: "download" },
  ];
  for (const e of events) assert.equal(await post(e), 204);
  at.forEach((t, i) => db.prepare("UPDATE events SET at = ? WHERE id = ?").run(t, i + 1));

  assert.deepEqual(report("summary"), [{ flashes: 3, successful_flashes: 2, failed_flashes: 1, page_downloads: 1 }]);
  assert.deepEqual(report("summary", 1, 2), [{ flashes: 0, successful_flashes: 0, failed_flashes: 0, page_downloads: 0 }]);
  assert.deepEqual(report("days"), [
    { day: "2026-01-05", flashes: 2, successful_flashes: 1, failed_flashes: 1, page_downloads: 0 },
    { day: "2026-02-01", flashes: 1, successful_flashes: 1, failed_flashes: 0, page_downloads: 0 },
    { day: "2026-02-02", flashes: 0, successful_flashes: 0, failed_flashes: 0, page_downloads: 1 },
  ]);
  const oneMinute = parseArgs(["outcomes", "--from", "2026-01-05T23:30", "--to", "2026-01-05T23:30"]).range;
  assert.deepEqual(report("outcomes", oneMinute.from, oneMinute.to), [{ version: "1.0.0", outcome: "verify", count: 1 }]);
});

test("reports: every query survives cmd.exe quoting", () => {
  for (const name of Object.keys(REPORTS)) assert.doesNotMatch(reportSql(name, { from: 0, to: 1 }), /[<>"%&|^!\n]/, name);
});

test("reports: dates are local, a --to date is the whole day, and bad input is refused", () => {
  assert.equal(parseWhen("2026-03-08", false), new Date(2026, 2, 8).getTime());
  assert.equal(parseWhen("2026-03-08", true), new Date(2026, 2, 9).getTime() - 1); // a 23-hour day in the US
  assert.equal(localDay(parseWhen("2026-12-31", true)), "2026-12-31");
  for (const bad of ["2026-02-30", "2026-13-01", "12/01/2026", "2026-01-01T25:00", "yesterday"]) assert.throws(() => parseWhen(bad, false), bad);
  for (const bad of [[], ["nope"], ["days", "--from"], ["days", "--when", "x"], ["days", "--from", "2026-02-01", "--to", "2026-01-01"]]) assert.throws(() => parseArgs(bad));
});

test("reports: CSV quotes what needs it", () => {
  assert.equal(toCsv([{ count: 1, note: 'a "b", c' }, { count: 2, note: null }]), 'count,note\n1,"a ""b"", c"\n2,\n');
});

test("telemetry wrangler.toml: its own Worker, only on /api/*", () => {
  const live = readFileSync(new URL("../telemetry/wrangler.toml", import.meta.url), "utf8").split("\n").filter((l) => !l.startsWith("#")).join("\n");
  assert.match(live, /^name = "canary-telemetry"$/m);
  assert.deepEqual([...live.matchAll(/^pattern = "(.*)"$/gm)].map((m) => m[1]), ["canary.jon-smith.dev/api/*"]);
  assert.match(live, /^workers_dev = false$/m);
});
