// The owner's side of the site's telemetry: set up the Worker and its database, and read reports.
//   npm run telemetry -- <report> [--from <when>] [--to <when>] [--csv <file>] [--local]
//   npm run telemetry -- create | migrate | deploy
// <when> is YYYY-MM-DD or YYYY-MM-DDTHH:MM in this computer's time zone; a --to date includes that whole day.
// Reports go through wrangler with the owner's Cloudflare login: no web address serves them.
import { spawnSync } from "node:child_process";
import { writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { WRANGLER_VERSION } from "./deploy.ts";

export interface Range { from: number; to: number }
type Row = Record<string, string | number | null>;
interface Report { about: string; sql: (where: string) => string; shape?: (rows: Row[]) => Row[] }

const FLASHED = "type = 'flash' AND outcome IN ('ok', 'logs')";
const FAILED = "type = 'flash' AND outcome NOT IN ('ok', 'logs')";
const HOUR = 3_600_000;

const pad = (n: number) => String(n).padStart(2, "0");
export const localDay = (ms: number) => { const d = new Date(ms); return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}`; };
const localTime = (ms: number) => { const d = new Date(ms); return `${localDay(ms)} ${pad(d.getHours())}:${pad(d.getMinutes())}`; };

/** Adds hourly rows up into local days: the database only knows UTC. */
function byDay(rows: Row[]): Row[] {
  const days = new Map<string, Row>();
  for (const { hour, ...counts } of rows) {
    const day = localDay(Number(hour) * HOUR);
    const sum = days.get(day) ?? { day };
    for (const [k, v] of Object.entries(counts)) sum[k] = Number(sum[k] ?? 0) + Number(v);
    days.set(day, sum);
  }
  return [...days.values()];
}

const tally = (column: string, about: string): Report => ({
  about,
  sql: (w) => `SELECT COALESCE(${column}, '(unknown)') AS ${column}, SUM(visit) AS visits, COUNT(*) AS views FROM events WHERE type = 'pageview' AND ${w} GROUP BY 1 ORDER BY views DESC, 1`,
});

// Each query is one line without any of < > " % & | ^ !, because on Windows it passes through cmd.exe.
export const REPORTS: Record<string, Report> = {
  summary: {
    about: "totals: visits, page views, flashes, teams",
    sql: (w) => `SELECT COALESCE(SUM(visit), 0) AS visits, COALESCE(SUM(type = 'pageview'), 0) AS page_views, COALESCE(SUM(${FLASHED}), 0) AS flashes, COALESCE(SUM(${FAILED}), 0) AS failed_flashes, COUNT(DISTINCT team) AS teams FROM events WHERE ${w}`,
  },
  teams: {
    about: "every team that gave its number, with its flashes and first and last report",
    sql: (w) => `SELECT team, SUM(${FLASHED}) AS flashes, SUM(${FAILED}) AS failed_flashes, MIN(at) AS first_report, MAX(at) AS last_report FROM events WHERE team IS NOT NULL AND ${w} GROUP BY team ORDER BY team`,
    shape: (rows) => rows.map((r) => ({ ...r, first_report: localTime(Number(r.first_report)), last_report: localTime(Number(r.last_report)) })),
  },
  flashes: {
    about: "flashes per day",
    sql: (w) => `SELECT at / ${HOUR} AS hour, SUM(${FLASHED}) AS flashes, SUM(${FAILED}) AS failed_flashes FROM events WHERE type = 'flash' AND ${w} GROUP BY 1 ORDER BY 1`,
    shape: byDay,
  },
  outcomes: {
    about: "flashes by firmware version, system and result",
    sql: (w) => `SELECT COALESCE(version, '(unknown)') AS version, system, outcome, COUNT(*) AS count FROM events WHERE type = 'flash' AND ${w} GROUP BY 1, 2, 3 ORDER BY 1 DESC, count DESC`,
  },
  days: {
    about: "visits and page views per day",
    sql: (w) => `SELECT at / ${HOUR} AS hour, SUM(visit) AS visits, COUNT(*) AS views FROM events WHERE type = 'pageview' AND ${w} GROUP BY 1 ORDER BY 1`,
    shape: byDay,
  },
  pages: tally("path", "page views by page"),
  referrers: { about: "visits by the site that linked here", sql: (w) => `SELECT COALESCE(referrer, '(none given)') AS referrer, COUNT(*) AS visits FROM events WHERE visit = 1 AND ${w} GROUP BY 1 ORDER BY visits DESC, 1` },
  countries: tally("country", "page views by country"),
  browsers: tally("browser", "page views by browser"),
  systems: tally("system", "page views by operating system"),
};

/** The time `text` names, in local time, in milliseconds. With `end`, the last millisecond of that day or minute. */
export function parseWhen(text: string, end: boolean): number {
  const m = /^(\d{4})-(\d\d)-(\d\d)(?:[T ](\d\d):(\d\d))?$/.exec(text);
  if (!m) throw new Error(`"${text}" is not YYYY-MM-DD or YYYY-MM-DDTHH:MM`);
  const [y, mo, d, h, mi] = m.slice(1).map((s) => Number(s ?? 0));
  const start = new Date(y, mo - 1, d, h, mi);
  if (start.getMonth() !== mo - 1 || start.getDate() !== d || h > 23 || mi > 59) throw new Error(`"${text}" is not a real date`);
  if (!end) return start.getTime();
  return (m[4] ? new Date(y, mo - 1, d, h, mi + 1) : new Date(y, mo - 1, d + 1)).getTime() - 1;
}

export const reportSql = (name: string, { from, to }: Range): string => REPORTS[name].sql(`at BETWEEN ${from} AND ${to}`);
export const shapeRows = (name: string, rows: Row[]): Row[] => REPORTS[name].shape?.(rows) ?? rows;

export function toCsv(rows: Row[]): string {
  if (!rows.length) return "";
  const cell = (v: unknown) => (/[",\n]/.test(String(v ?? "")) ? `"${String(v).replaceAll('"', '""')}"` : String(v ?? ""));
  return [Object.keys(rows[0]), ...rows.map((r) => Object.values(r))].map((r) => r.map(cell).join(",")).join("\n") + "\n";
}

export interface Options { command: string; range: Range; csv?: string; local: boolean }

export function parseArgs(args: string[]): Options {
  const [command, ...rest] = args;
  const o: Options = { command, range: { from: 0, to: Date.now() }, local: false };
  if (!(command in REPORTS) && !["create", "migrate", "deploy"].includes(command)) throw new Error(`unknown command "${command ?? ""}"`);
  while (rest.length) {
    const flag = rest.shift()!;
    if (flag === "--local") { o.local = true; continue; }
    if (!["--from", "--to", "--csv"].includes(flag)) throw new Error(`unknown option "${flag}"`);
    const value = rest.shift();
    if (!value) throw new Error(`${flag} needs a value`);
    if (flag === "--csv") o.csv = value;
    else if (flag === "--from") o.range.from = parseWhen(value, false);
    else o.range.to = parseWhen(value, true);
  }
  if (o.range.from > o.range.to) throw new Error("--from is after --to");
  return o;
}

function wrangler(args: string[], capture: boolean) {
  const win = process.platform === "win32";
  return spawnSync("npx", ["--yes", `wrangler@${WRANGLER_VERSION}`, ...args.map((a) => (win && a.includes(" ") ? `"${a}"` : a))], {
    cwd: fileURLToPath(new URL("../telemetry/", import.meta.url)), shell: win, encoding: "utf8", stdio: capture ? ["inherit", "pipe", "inherit"] : "inherit",
  });
}

function main(args: string[]): number {
  const o = parseArgs(args);
  const where = o.local ? "--local" : "--remote";
  if (o.command === "create") return wrangler(["d1", "create", "canary-telemetry"], false).status ?? 1;
  if (o.command === "migrate") return wrangler(["d1", "migrations", "apply", "DB", where], false).status ?? 1;
  if (o.command === "deploy") return wrangler(["deploy"], false).status ?? 1;
  const r = wrangler(["d1", "execute", "DB", where, "--json", "--command", reportSql(o.command, o.range)], true);
  // Wrangler may print notices before the JSON, which starts with a line holding only "[".
  const at = r.stdout?.search(/^\[\s*$/m) ?? -1;
  if (r.status !== 0 || at < 0) { console.error(r.stdout ?? r.error); return r.status || 1; }
  const rows = shapeRows(o.command, (JSON.parse(r.stdout.slice(at)) as { results: Row[] }[])[0].results);
  if (o.csv) { writeFileSync(o.csv, toCsv(rows)); console.log(`${rows.length} rows written to ${o.csv}`); }
  else if (rows.length) console.table(rows);
  else console.log("Nothing recorded in that range.");
  return 0;
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  try {
    process.exitCode = main(process.argv.slice(2));
  } catch (e) {
    console.error(`${(e as Error).message}\n\nusage: npm run telemetry -- <report> [--from <when>] [--to <when>] [--csv <file>] [--local]\n       npm run telemetry -- create | migrate | deploy\n`);
    for (const [name, r] of Object.entries(REPORTS)) console.error(`  ${name.padEnd(10)} ${r.about}`);
    process.exitCode = 2;
  }
}
