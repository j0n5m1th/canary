import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { AlertTracker, HUB_PORT, levelName, nextRetryMs } from "../src/lib/builder/hub_alerts.ts";

// MessagePack the way the hub (and the board's own publisher) writes a value record: [id, timestamp, type, value].
const u64 = (n: number) => {
  const b = new Uint8Array(9);
  b[0] = 0xcf;
  new DataView(b.buffer).setBigUint64(1, BigInt(n));
  return b;
};
const str = (s: string) => {
  const t = new TextEncoder().encode(s);
  return t.length < 32 ? Uint8Array.from([0xa0 | t.length, ...t]) : Uint8Array.from([0xd9, t.length, ...t]);
};
const cat = (...parts: Uint8Array[]) => Uint8Array.from(parts.flatMap((p) => [...p]));
const record = (id: number, type: number, value: Uint8Array) => cat(Uint8Array.of(0x94), u64(id), u64(123456), Uint8Array.of(type), value);
const intRecord = (id: number, v: number) => record(id, 2, u64(v));
const strRecord = (id: number, v: string) => record(id, 4, str(v));
const announce = (name: string, id: number) => JSON.stringify([{ method: "announce", params: { name, id, type: "int", pubuid: 0, properties: {} } }]);
const unannounce = (name: string, id: number) => JSON.stringify([{ method: "unannounce", params: { name, id } }]);

const ID = "page-builder-version.e661a4d1";
const ACTIVE = `/Netcomm/Alerts/Canary/2/${ID}/active`;
const TEXT = `/Netcomm/Alerts/Canary/2/${ID}/text`;

function withAlert(level = 2, text = "Page builder package 0.3.0 differs from firmware 0.4.1", id = ID, ids = [7, 8]): AlertTracker {
  const t = new AlertTracker();
  t.onText(announce(`/Netcomm/Alerts/Canary/${level}/${id}/active`, ids[0]));
  t.onText(announce(`/Netcomm/Alerts/Canary/${level}/${id}/text`, ids[1]));
  t.onBinary(cat(strRecord(ids[1], text), intRecord(ids[0], 1_000_000)));
  return t;
}

test("hub alerts: a board's alert is read from its two standard topics", () => {
  assert.deepEqual(withAlert().all(), [{ id: ID, level: 2, text: "Page builder package 0.3.0 differs from firmware 0.4.1" }]);
  assert.equal(withAlert(1).all()[0]?.level, 1);
  // A board with no id of its own publishes the plain name.
  assert.equal(withAlert(2, "x", "page-builder-version").all()[0]?.id, "page-builder-version");
});

test("hub alerts: nothing is active until both the flag and the text have arrived, and inactive means none", () => {
  const t = new AlertTracker();
  t.onText(announce(ACTIVE, 1));
  t.onText(announce(TEXT, 2));
  assert.deepEqual(t.all(), []);
  t.onBinary(intRecord(1, 5));
  assert.deepEqual(t.all(), [], "no text yet");
  t.onBinary(strRecord(2, "x"));
  assert.deepEqual(t.all(), [{ id: ID, level: 2, text: "x" }]);
  t.onBinary(intRecord(1, 0));
  assert.deepEqual(t.all(), [], "active = 0 is cleared");
});

test("hub alerts: a changed text and an un-announce update the alert", () => {
  const t = withAlert();
  t.onBinary(strRecord(8, "Page builder package 0.4.2 differs from firmware 0.4.1"));
  assert.equal(t.all()[0]?.text, "Page builder package 0.4.2 differs from firmware 0.4.1");
  t.onText(unannounce(ACTIVE, 7));
  assert.deepEqual(t.all(), [], "the board dropped its alert (a level change, a match, a disconnect)");
});

test("hub alerts: several records in one frame, and other topics, are followed", () => {
  const t = new AlertTracker();
  t.onText(announce(ACTIVE, 1));
  t.onText(announce(TEXT, 2));
  t.onText(announce("/Netcomm/Alerts/Canary/1/other-alert/active", 3));
  t.onBinary(cat(intRecord(3, 9), strRecord(2, "hello"), intRecord(99, 1), intRecord(1, 4)));
  assert.deepEqual(t.all(), [{ id: ID, level: 2, text: "hello" }]);
});

test("hub alerts: a frame it cannot follow is dropped without losing what it knew", () => {
  const t = withAlert();
  t.onBinary(Uint8Array.of(0xc1)); // a byte MessagePack never uses
  t.onBinary(Uint8Array.of(0x94, 0xcf, 0, 0)); // cut off
  t.onText("not json");
  t.onText("{}");
  assert.equal(t.all()[0]?.level, 2);
});

test("hub alerts: two boards on one Systemcore each keep their own alert, most severe first", () => {
  const t = new AlertTracker();
  t.onText(announce("/Netcomm/Alerts/Canary/2/page-builder-version.aaaa1111/active", 1));
  t.onText(announce("/Netcomm/Alerts/Canary/2/page-builder-version.aaaa1111/text", 2));
  t.onText(announce("/Netcomm/Alerts/Canary/1/page-builder-version.bbbb2222/active", 3));
  t.onText(announce("/Netcomm/Alerts/Canary/1/page-builder-version.bbbb2222/text", 4));
  t.onBinary(cat(strRecord(2, "low one"), intRecord(1, 3), strRecord(4, "medium one"), intRecord(3, 3)));
  assert.deepEqual(t.all(), [
    { id: "page-builder-version.bbbb2222", level: 1, text: "medium one" },
    { id: "page-builder-version.aaaa1111", level: 2, text: "low one" },
  ]);
  // One board's alert going away leaves the other's.
  t.onText(unannounce("/Netcomm/Alerts/Canary/1/page-builder-version.bbbb2222/active", 3));
  assert.deepEqual(t.all().map((a) => a.text), ["low one"]);
  t.reset();
  assert.deepEqual(t.all(), []);
});

test("hub alerts: level names", () => {
  assert.deepEqual([0, 1, 2].map(levelName), ["high", "medium", "low"]);
});

test("hub alerts: an unreachable hub is retried with a growing wait, up to a minute", () => {
  const waits = [0, 0, 0, 0, 0, 0, 0].reduce<number[]>((acc) => [...acc, nextRetryMs(acc[acc.length - 1] ?? 0)], []);
  assert.deepEqual(waits, [5000, 10000, 20000, 40000, 60000, 60000, 60000]);
  assert.equal(nextRetryMs(0), 5000, "a successful connection starts the backoff over");
});

test("hub alerts: the page, the package's policy and the firmware all use the hub's one port", () => {
  const root = fileURLToPath(new URL("../../", import.meta.url));
  const build = readFileSync(`${root}scripts/build-ipk.py`, "utf8");
  const firmware = readFileSync(`${root}src/systemcore_diag/hub_link.h`, "utf8");
  assert.match(build, new RegExp(`CSP_CONNECT_PACKAGE = "connect-src 'self' ws://\\*:${HUB_PORT};"`));
  assert.match(firmware, new RegExp(`constexpr uint16_t kPort = ${HUB_PORT};`));
});
