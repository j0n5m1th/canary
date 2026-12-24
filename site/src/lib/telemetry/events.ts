// What the site may record, and the one check both sides use: the page builds these events and the
// telemetry Worker (telemetry/worker.ts) accepts nothing else. No event carries an identifier.
export const FLASH_OUTCOMES = ["ok", "logs", "verify", "refused", "device", "aborted", "error"] as const;
/** "ok", or why not: a FlashError kind, or "error" for anything else. "logs": flashed, but the saved logs were not deleted. */
export type FlashOutcome = (typeof FLASH_OUTCOMES)[number];

export type TelemetryEvent =
  | { type: "flash"; outcome: FlashOutcome; version: string | null }
  /** Page JSON was downloaded or saved from the builder. Nothing about the page is sent. */
  | { type: "download" };

/** The event in `v` with only its known fields, or null when any of them is not what it should be. */
export function parseEvent(v: unknown): TelemetryEvent | null {
  if (typeof v !== "object" || v === null) return null;
  const e = v as Record<string, unknown>;
  switch (e.type) {
    case "flash": {
      const outcome = FLASH_OUTCOMES.find((o) => o === e.outcome);
      const version = e.version ?? null;
      if (!outcome || (version !== null && !(typeof version === "string" && version.length <= 40 && /^\d+\.\d+\.\d+[\w.-]*$/.test(version)))) return null;
      return { type: "flash", outcome, version };
    }
    case "download":
      return { type: "download" };
    default:
      return null;
  }
}
