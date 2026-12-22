import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { DatabaseSync, type SQLInputValue } from "node:sqlite";
import { test } from "node:test";
import { parseEvent, parseTeam, type TelemetryEvent } from "../src/lib/telemetry/events.ts";
import worker, { browserOf, systemOf, type Env } from "../telemetry/worker.ts";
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

test("team numbers: 1 to 99999, digits only", () => {
  for (const [text, want] of [["1", 1], [" 1234 ", 1234], ["99999", 99999], ["", null], ["0", null], ["0123", null], ["100000", null], ["12a", null], ["-5", null], ["1.5", null]] as const) {
    assert.equal(parseTeam(text), want, `"${text}"`);
  }
});

test("events: only known shapes pass, and unknown fields are dropped", () => {
  const good: TelemetryEvent[] = [
    { type: "pageview", path: "/docs/nt4-api/", referrer: "www.chiefdelphi.com", visit: true },
    { type: "flash", outcome: "ok", version: "1.2.3", team: 1234 },
    { type: "flash", outcome: "device", version: null, team: null },
    { type: "team", team: 254 },
  ];
  for (const e of good) assert.deepEqual(parseEvent({ ...e, extra: "x" }), e);
  for (const bad of [null, 1, "x", [], {}, { type: "other" }, { type: "team" }, { type: "team", team: "254" }, { type: "team", team: 1.5 }, { type: "team", team: 100000 },
    { type: "flash", outcome: "great" }, { type: "flash", outcome: "ok", version: "<b>" }, { type: "flash", outcome: "ok", team: 0 },
    { type: "pageview", path: "docs", visit: true }, { type: "pageview", path: "/?q=secret", visit: true }, { type: "pageview", path: "/", visit: 1 },
    { type: "pageview", path: "/", visit: true, referrer: "https://x/y" }]) {
    assert.equal(parseEvent(bad), null, JSON.stringify(bad));
  }
});

test("worker: records an event, without the address or the user agent", async () => {
  const { post, rows, keys } = setup();
  assert.equal(await post({ type: "flash", outcome: "ok", version: "1.2.3", team: 1234 }), 204);
  const [{ id, at, ...row }] = rows();
  assert.ok(id && Math.abs(Number(at) - Date.now()) < 5000);
  assert.deepEqual(row, { type: "flash", path: null, referrer: null, visit: 0, outcome: "ok", version: "1.2.3", team: 1234, browser: "Chrome", system: "Windows", country: "US" });
  assert.ok(!/203\.0\.113|Mozilla/.test(JSON.stringify(rows())));
  assert.deepEqual(keys, ["flash:203.0.113.9"]);
});

test("worker: refuses everything else, and stores nothing", async () => {
  const { post, rows, state } = setup();
  const ok = { type: "team", team: 1 };
  assert.equal(await post(ok, {}, "/api/other"), 404);
  assert.equal(await post(ok, {}, "/api/events", "GET"), 405);
  assert.equal(await post(ok, { origin: "https://evil.example" }), 403);
  assert.equal(await post("x".repeat(2000)), 413);
  assert.equal(await post("not json"), 400);
  assert.equal(await post({ type: "team", team: "1; DROP TABLE events" }), 400);
  state.allow = false;
  assert.equal(await post(ok), 429);
  assert.deepEqual(rows(), []);
});

test("worker: browser and system names", () => {
  assert.deepEqual([browserOf(CHROME), systemOf(CHROME)], ["Chrome", "Windows"]);
  assert.equal(browserOf(`${CHROME} Edg/154.0.0.0`), "Edge");
  assert.equal(systemOf("Mozilla/5.0 (Linux; Android 10; K) Chrome/154.0.0.0 Mobile Safari/537.36"), "Android");
  assert.equal(systemOf("Mozilla/5.0 (X11; CrOS x86_64 14541.0.0) Chrome/154.0.0.0 Safari/537.36"), "ChromeOS");
  assert.deepEqual([browserOf(""), systemOf("")], ["Other", "Other"]);
});

test("reports: teams, flashes and totals, bound by time", async () => {
  const { db, post, report } = setup();
  const at = [new Date(2026, 0, 5, 9, 0), new Date(2026, 0, 5, 23, 30), new Date(2026, 1, 1, 12, 0), new Date(2026, 1, 2, 12, 0), new Date(2026, 1, 3, 12, 0)].map((d) => d.getTime());
  const events = [
    { type: "flash", outcome: "ok", version: "1.0.0", team: 1234 },
    { type: "flash", outcome: "verify", version: "1.0.0", team: 1234 },
    { type: "flash", outcome: "logs", version: "1.1.0", team: 1234 },
    { type: "team", team: 254 },
    { type: "pageview", path: "/", referrer: "github.com", visit: true },
  ];
  for (const e of events) assert.equal(await post(e), 204);
  at.forEach((t, i) => db.prepare("UPDATE events SET at = ? WHERE id = ?").run(t, i + 1));

  assert.deepEqual(report("teams"), [
    { team: 254, flashes: 0, failed_flashes: 0, first_report: "2026-02-02 12:00", last_report: "2026-02-02 12:00" },
    { team: 1234, flashes: 2, failed_flashes: 1, first_report: "2026-01-05 09:00", last_report: "2026-02-01 12:00" },
  ]);
  const january = parseArgs(["teams", "--from", "2026-01-01", "--to", "2026-01-31"]).range;
  assert.deepEqual(report("teams", january.from, january.to).map((r) => [r.team, r.flashes]), [[1234, 1]]);
  const oneMinute = parseArgs(["teams", "--from", "2026-01-05T23:30", "--to", "2026-01-05T23:30"]).range;
  assert.deepEqual(report("teams", oneMinute.from, oneMinute.to).map((r) => r.failed_flashes), [1]);
  assert.deepEqual(report("flashes"), [{ day: "2026-01-05", flashes: 1, failed_flashes: 1 }, { day: "2026-02-01", flashes: 1, failed_flashes: 0 }]);
  assert.deepEqual(report("summary"), [{ visits: 1, page_views: 1, flashes: 2, failed_flashes: 1, teams: 2 }]);
  assert.deepEqual(report("summary", 1, 2), [{ visits: 0, page_views: 0, flashes: 0, failed_flashes: 0, teams: 0 }]);
  assert.deepEqual(report("referrers"), [{ referrer: "github.com", visits: 1 }]);
  for (const name of Object.keys(REPORTS)) assert.doesNotThrow(() => report(name), name);
});

test("reports: every query survives cmd.exe quoting", () => {
  for (const name of Object.keys(REPORTS)) assert.doesNotMatch(reportSql(name, { from: 0, to: 1 }), /[<>"%&|^!\n]/, name);
});

test("reports: dates are local, a --to date is the whole day, and bad input is refused", () => {
  assert.equal(parseWhen("2026-03-08", false), new Date(2026, 2, 8).getTime());
  assert.equal(parseWhen("2026-03-08", true), new Date(2026, 2, 9).getTime() - 1); // a 23-hour day in the US
  assert.equal(localDay(parseWhen("2026-12-31", true)), "2026-12-31");
  for (const bad of ["2026-02-30", "2026-13-01", "12/01/2026", "2026-01-01T25:00", "yesterday"]) assert.throws(() => parseWhen(bad, false), bad);
  for (const bad of [[], ["nope"], ["teams", "--from"], ["teams", "--when", "x"], ["teams", "--from", "2026-02-01", "--to", "2026-01-01"]]) assert.throws(() => parseArgs(bad));
});

test("reports: CSV quotes what needs it", () => {
  assert.equal(toCsv([{ team: 1, note: 'a "b", c' }, { team: 2, note: null }]), 'team,note\n1,"a ""b"", c"\n2,\n');
});

test("telemetry wrangler.toml: its own Worker, only on /api/*", () => {
  const live = readFileSync(new URL("../telemetry/wrangler.toml", import.meta.url), "utf8").split("\n").filter((l) => !l.startsWith("#")).join("\n");
  assert.match(live, /^name = "canary-telemetry"$/m);
  assert.deepEqual([...live.matchAll(/^pattern = "(.*)"$/gm)].map((m) => m[1]), ["canary.jon-smith.dev/api/*"]);
  assert.match(live, /^workers_dev = false$/m);
});
