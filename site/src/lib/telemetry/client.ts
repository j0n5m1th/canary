// Sends telemetry events from the page. Only the hosted site records anything: a local preview, a fork and
// the Systemcore package never send. Nothing here may throw or delay the page: telemetry must not break a flash.
import type { TelemetryEvent } from "./events.ts";

const HOST = "canary.jon-smith.dev";
export const telemetryEnabled = (): boolean => location.hostname === HOST;

/** True when the event was recorded. */
export async function send(event: TelemetryEvent): Promise<boolean> {
  if (!telemetryEnabled()) return false;
  try {
    const r = await fetch("/api/events", {
      method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(event),
      credentials: "omit", keepalive: true, // finishes even if the tab is closed right after a flash
    });
    return r.status === 204;
  } catch {
    return false;
  }
}

/** The referring site's host name, or null for none, an unreadable one, or this site. */
function referrerHost(): string | null {
  try {
    const host = new URL(document.referrer).hostname.replace(/^www\./, "");
    return host && host !== HOST ? host : null;
  } catch {
    return null;
  }
}

/** Whether this is the tab's first page. The mark is a constant, not an ID, and the browser drops it with the tab. */
function startsVisit(): boolean {
  try {
    if (sessionStorage.getItem("canary-visit")) return false;
    sessionStorage.setItem("canary-visit", "1");
    return true;
  } catch {
    return false;
  }
}

export function sendPageview(): void {
  if (!telemetryEnabled()) return;
  void send({ type: "pageview", path: location.pathname, referrer: referrerHost(), visit: startsVisit() });
}
