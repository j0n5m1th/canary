-- One row per event (src/lib/telemetry/events.ts). `at` is Unix time in milliseconds. Nothing describes the visitor.
CREATE TABLE events (
  id INTEGER PRIMARY KEY,
  at INTEGER NOT NULL,
  type TEXT NOT NULL,
  outcome TEXT,
  version TEXT
);
CREATE INDEX events_type_at ON events (type, at);
