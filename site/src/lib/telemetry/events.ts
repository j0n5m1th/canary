// What the site may record, and the one check both sides use: the page builds these events and the
// telemetry Worker (telemetry/worker.ts) accepts nothing else. No event carries an identifier.
export const FLASH_OUTCOMES = ["ok", "logs", "verify", "refused", "device", "aborted", "error"] as const;
/** "ok", or why not: a FlashError kind, or "error" for anything else. "logs": flashed, but the saved logs were not deleted. */
export type FlashOutcome = (typeof FLASH_OUTCOMES)[number];

export type TelemetryEvent =
  | { type: "pageview"; path: string; /** The other site's host name, when the browser gives one. */ referrer: string | null; /** First page of this tab's visit. */ visit: boolean }
  | { type: "flash"; outcome: FlashOutcome; version: string | null; team: number | null }
  | { type: "team"; team: number };

/** An FRC team number as typed, or null when it is not one. */
export function parseTeam(text: string): number | null {
  const t = text.trim();
  return /^[1-9]\d{0,4}$/.test(t) ? Number(t) : null;
}

const isTeam = (v: unknown): v is number => typeof v === "number" && parseTeam(String(v)) === v;
const matches = (v: unknown, re: RegExp, max: number): v is string => typeof v === "string" && v.length <= max && re.test(v);

/** The event in `v` with only its known fields, or null when any of them is not what it should be. */
export function parseEvent(v: unknown): TelemetryEvent | null {
  if (typeof v !== "object" || v === null) return null;
  const e = v as Record<string, unknown>;
  switch (e.type) {
    case "pageview": {
      const referrer = e.referrer ?? null;
      if (!matches(e.path, /^\/[\w./-]*$/, 120) || typeof e.visit !== "boolean") return null;
      if (referrer !== null && !matches(referrer, /^[a-z0-9.-]+$/, 100)) return null;
      return { type: "pageview", path: e.path, referrer, visit: e.visit };
    }
    case "flash": {
      const outcome = FLASH_OUTCOMES.find((o) => o === e.outcome);
      const version = e.version ?? null;
      const team = e.team ?? null;
      if (!outcome || (version !== null && !matches(version, /^\d+\.\d+\.\d+[\w.-]*$/, 40)) || (team !== null && !isTeam(team))) return null;
      return { type: "flash", outcome, version, team };
    }
    case "team":
      return isTeam(e.team) ? { type: "team", team: e.team } : null;
    default:
      return null;
  }
}
