-- One row per event (src/lib/telemetry/events.ts). `at` is Unix time in milliseconds. No column identifies a visitor.
CREATE TABLE events (
  id INTEGER PRIMARY KEY,
  at INTEGER NOT NULL,
  type TEXT NOT NULL,
  path TEXT,
  referrer TEXT,
  visit INTEGER NOT NULL DEFAULT 0,
  outcome TEXT,
  version TEXT,
  team INTEGER,
  browser TEXT NOT NULL,
  system TEXT NOT NULL,
  country TEXT
);
CREATE INDEX events_type_at ON events (type, at);
CREATE INDEX events_team_at ON events (team, at) WHERE team IS NOT NULL;
