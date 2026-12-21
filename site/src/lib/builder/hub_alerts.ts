// The page builder, when it runs from the Systemcore package, reads the connected boards' version-mismatch alerts
// from the Systemcore's diagnostics hub (NT4 over WebSocket, port 6810): standard alerts each board publishes as
// /Netcomm/Alerts/Canary/<level>/page-builder-version.<board id>/{active,text} (src/pkg_version/ in the firmware).
// This file is the small NT4 reader for them: the pure message handling (AlertTracker, tested in
// test/hub_alerts.test.ts) and the WebSocket around it (watchPackageAlerts). Subscribe-only, no publishing.

export const ALERT_GROUP_PREFIX = "/Netcomm/Alerts/Canary/";
// The id is "page-builder-version", or "page-builder-version.<board id>" from a board that has one.
const TOPIC = /^\/Netcomm\/Alerts\/Canary\/(\d+)\/(page-builder-version(?:\.[0-9A-Za-z]+)?)\/(active|text)$/;
const SUBPROTOCOL = "v4.1.networktables.first.wpi.edu";
// The hub's port. scripts/build-ipk.py lets the package's copy of the page open exactly this one, and the
// firmware connects to the same (src/systemcore_diag/systemcore_diag_client.cpp HUB_PORT); a test keeps all three equal.
export const HUB_PORT = 6810;
const RETRY_MIN_MS = 5000;
const RETRY_MAX_MS = 60000;
const SNAPSHOT_MS = 1500;

export interface PackageAlert {
  /** The board's alert id (it names the board when there is more than one). */
  id: string;
  /** The Systemcore's alert level: 0 high, 1 medium, 2 low. */
  level: number;
  text: string;
}

type Value = number | string | boolean | null | Value[] | undefined;

/** One MessagePack value starting at pos; undefined (and pos unmoved past the bad byte) for a type this reader skips. */
function readValue(b: Uint8Array, pos: { i: number }): Value {
  const view = new DataView(b.buffer, b.byteOffset, b.byteLength);
  const need = (n: number) => {
    if (pos.i + n > b.length) throw new RangeError("truncated");
  };
  need(1);
  const tag = b[pos.i++];
  const uint = (n: number): number => {
    need(n);
    let v = 0;
    for (let k = 0; k < n; k++) v = v * 256 + b[pos.i + k];
    pos.i += n;
    return v;
  };
  const sint = (n: number): number => {
    need(n);
    const v = n === 1 ? view.getInt8(pos.i) : n === 2 ? view.getInt16(pos.i) : n === 4 ? view.getInt32(pos.i) : Number(view.getBigInt64(pos.i));
    pos.i += n;
    return v;
  };
  const str = (n: number): string => {
    need(n);
    const s = new TextDecoder().decode(b.subarray(pos.i, pos.i + n));
    pos.i += n;
    return s;
  };
  const arr = (n: number): Value[] => {
    const out: Value[] = [];
    for (let k = 0; k < n; k++) out.push(readValue(b, pos));
    return out;
  };
  if (tag <= 0x7f) return tag;
  if (tag >= 0xe0) return tag - 0x100;
  if (tag >= 0xa0 && tag <= 0xbf) return str(tag & 0x1f);
  if (tag >= 0x90 && tag <= 0x9f) return arr(tag & 0x0f);
  switch (tag) {
    case 0xc0: return null;
    case 0xc2: return false;
    case 0xc3: return true;
    case 0xca: need(4); pos.i += 4; return undefined;
    case 0xcb: need(8); pos.i += 8; return undefined;
    case 0xcc: return uint(1);
    case 0xcd: return uint(2);
    case 0xce: return uint(4);
    case 0xcf: return uint(8);
    case 0xd0: return sint(1);
    case 0xd1: return sint(2);
    case 0xd2: return sint(4);
    case 0xd3: return sint(8);
    case 0xd9: return str(uint(1));
    case 0xda: return str(uint(2));
    case 0xdb: return str(uint(4));
    case 0xdc: return arr(uint(2));
    default: throw new RangeError(`unsupported MessagePack type 0x${tag.toString(16)}`);
  }
}

/** Follows the hub's announces and values for the boards' alerts, and says what they currently are. */
export class AlertTracker {
  private readonly names = new Map<number, { key: string; leaf: "active" | "text" }>();
  private readonly alerts = new Map<string, { id: string; level: number; active?: number; text?: string }>();

  /** A text frame: a JSON array of announce / unannounce messages. */
  onText(frame: string): void {
    let messages: unknown;
    try {
      messages = JSON.parse(frame);
    } catch {
      return;
    }
    if (!Array.isArray(messages)) return;
    for (const m of messages as Array<{ method?: string; params?: { name?: string; id?: number } }>) {
      const p = m?.params;
      if (!p || typeof p.id !== "number") continue;
      if (m.method === "announce" && typeof p.name === "string") {
        const hit = TOPIC.exec(p.name);
        if (!hit) continue;
        const key = `${hit[1]}/${hit[2]}`;
        this.names.set(p.id, { key, leaf: hit[3] as "active" | "text" });
        if (!this.alerts.has(key)) this.alerts.set(key, { id: hit[2], level: Number(hit[1]) });
      } else if (m.method === "unannounce") {
        const known = this.names.get(p.id);
        if (known) {
          this.names.delete(p.id);
          this.alerts.delete(known.key);
        }
      }
    }
  }

  /** A binary frame: any number of [topic id, timestamp, type, value] records back to back. */
  onBinary(frame: Uint8Array): void {
    const pos = { i: 0 };
    while (pos.i < frame.length) {
      let record: Value;
      try {
        record = readValue(frame, pos);
      } catch {
        return; // a type this reader does not know: the rest of the frame cannot be followed
      }
      if (!Array.isArray(record) || record.length < 4) continue;
      const topic = typeof record[0] === "number" ? this.names.get(record[0]) : undefined;
      const alert = topic && this.alerts.get(topic.key);
      if (!topic || !alert) continue;
      if (topic.leaf === "active" && typeof record[3] === "number") alert.active = record[3];
      if (topic.leaf === "text" && typeof record[3] === "string") alert.text = record[3];
    }
  }

  /** Every active alert, the most severe first (then by id, so the order is steady). */
  all(): PackageAlert[] {
    const out: PackageAlert[] = [];
    for (const a of this.alerts.values()) {
      if (a.active && a.text !== undefined) out.push({ id: a.id, level: a.level, text: a.text });
    }
    return out.sort((x, y) => x.level - y.level || (x.id < y.id ? -1 : x.id > y.id ? 1 : 0));
  }

  reset(): void {
    this.names.clear();
    this.alerts.clear();
  }
}

export const levelName = (level: number): string => (level === 0 ? "high" : level === 1 ? "medium" : "low");

/** The wait before the next connection attempt: it doubles while the hub stays unreachable, up to a minute. */
export const nextRetryMs = (previous: number): number => Math.min(RETRY_MAX_MS, previous === 0 ? RETRY_MIN_MS : previous * 2);

/**
 * Keeps a connection to the hub on the host this page came from and reports the alerts whenever they change.
 * Reconnects while the hub is unreachable, backing off (each failed attempt is a console error the browser
 * writes, so it should not be every few seconds forever). Returns a function that stops it.
 */
export function watchPackageAlerts(onChange: (alerts: PackageAlert[]) => void, host: string = location.hostname): () => void {
  let stopped = false;
  let ws: WebSocket | undefined;
  let snapshotTimer: number | undefined;
  let retryTimer: number | undefined;
  let retryMs = 0;
  let last = "";
  let settled = false; // the new connection's snapshot has had time to arrive
  const tracker = new AlertTracker();

  const report = () => {
    if (stopped) return;
    const now = tracker.all();
    if (now.length === 0 && !settled) return; // keep what was known until the snapshot says it is gone
    const key = JSON.stringify(now);
    if (key === last) return;
    last = key;
    onChange(now);
  };

  const connect = () => {
    if (stopped) return;
    tracker.reset();
    settled = false;
    try {
      ws = new WebSocket(`ws://${host}:${HUB_PORT}/nt/pagebuilder`, [SUBPROTOCOL]);
    } catch {
      retryMs = nextRetryMs(retryMs);
      retryTimer = window.setTimeout(connect, retryMs);
      return;
    }
    ws.binaryType = "arraybuffer";
    ws.onopen = () => {
      retryMs = 0; // reached: the next failure starts the backoff again
      window.clearTimeout(snapshotTimer);
      snapshotTimer = window.setTimeout(() => {
        settled = true;
        report();
      }, SNAPSHOT_MS);
      ws?.send(JSON.stringify([{ method: "subscribe", params: { topics: [ALERT_GROUP_PREFIX], subuid: 1, options: { prefix: true } } }]));
    };
    ws.onmessage = (e) => {
      if (typeof e.data === "string") tracker.onText(e.data);
      else tracker.onBinary(new Uint8Array(e.data as ArrayBuffer));
      report();
    };
    ws.onclose = () => {
      // What was last known stays on screen until the hub answers again, as on the board.
      window.clearTimeout(snapshotTimer);
      if (stopped) return;
      retryMs = nextRetryMs(retryMs);
      retryTimer = window.setTimeout(connect, retryMs);
    };
    ws.onerror = () => ws?.close();
  };

  connect();
  return () => {
    stopped = true;
    window.clearTimeout(snapshotTimer);
    window.clearTimeout(retryTimer);
    ws?.close();
  };
}
