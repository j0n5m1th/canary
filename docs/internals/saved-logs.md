# Saved logs

How the board fetches, stores and exports the Systemcore's support bundle. Overview:
[architecture.md](../architecture.md#saved-logs).

The board can fetch and keep the Systemcore's support bundle (an archive of its logs,
served over HTTP on port 4808) so it can be exported later. `src/log_store/` implements this.

- **Fetch** (`log_fetch.cpp`, pure logic in `log_fetch_session.h`): started by the System menu's
  Save logs row, or automatically once after an FMS match (the robot was enabled under FMS, then
  stayed disabled for 15 s). It never runs while the robot is enabled or a camera page is up. The
  download is one-shot, so a failed transfer starts over. Every reply (robot-log list, generate,
  status, download) starts through one `HeadCollector` (the shared `http_head::Reader`, no copy of
  the head); each request then applies its own status policy (the robot-log list gives up quietly,
  the others fail the fetch). The head is never stored in `s_rx`, so a JSON reply body may use all
  of it (768 B), and a download whose head reaches 768 bytes (`HeadCollector::kHeadMax`) without
  its blank line fails at once as a bad response. The automatic save has been tested only
  with simulated matches, not at a real field.
- **Turns** (`log_turn.cpp`): the Systemcore's bundle service holds one job. A second request queues,
  and when it starts the first job is deleted, a download in progress included (seen on a Systemcore;
  a queued request that asked for a robot log was instead dropped itself). So one Canary saves at a
  time. A fetch waits in `Phase::kTurn`: the board publishes `Status/SaveWaiting`, listens for the
  topic names under `/Canary/Devices/`, and after 3 s goes when no other board has `Status/Saving`
  and no lower device ID is waiting. It then holds `Status/Saving` as well until the
  fetch ends. The server removes
  a vanished board's topics, so nothing stays stuck; after 25 minutes of waiting the fetch fails.
  Every fetch waits the 3 s, a lone board's too. Anything else using the service (its web page, an
  older Canary firmware) takes no turns and can still cancel a save, or be cancelled by one.
- **Triggers** (`log_triggers.cpp`, policy in `log_auto_capture.h`): what starts a fetch other than
  the menu row. It polls once before `log_fetch_poll()` (`app_loop_ui_step()`), every 250 ms, and
  calls `log_fetch_start()` and `log_export_enter()` as the System menu does, so `log_fetch.cpp`
  holds only the Exchange. It runs the after-match save, and in development builds the topics
  `/Canary/LogSave`, `/Canary/LogExport` and `/Canary/DevMatch`
  ([nt4-api.md](../nt4-api.md#saved-logs-triggers)); a release image compiles those out. It sits in
  `log_store/` rather than `bootsel/` because every trigger here is a Saved-log one; the edge rule is
  shared, `bootsel_trigger::Policy`. Tested in `tests/netglue/test_log_triggers.cpp`.
- **Store** (`log_store.cpp`, layout in `log_store_layout.h`): flash from 4 MiB up, a ring of
  sector-aligned records with the header written last (the `canary` target declares a 16 MiB flash
  chip; the region's last sector holds the export marker). At most 32 records are kept; a write
  evicts only the oldest records it overlaps; one record may be at most a third of the region, so
  the newest bundle is never lost. If a MicroSD card is in the slot (`sd_store`, FatFs over
  `drivers/sd`), it holds all the logs instead, in the card's root folder, with the same
  oldest-first rotation; the board never formats a card.
- **Export** (`log_export.cpp`): the Export logs row sets a one-shot flash marker and resets the
  board into a mass-storage-only USB personality (product ID `0xCafe:0x4021`, versus `0x4020` for
  the network personality). The volume is a read-only FAT12 view synthesized from the records
  (`log_fat_view.h`). A tap, an eject, or 10 minutes without a host read or touch returns the board
  to normal mode, and a power cycle always does.

`log_store.cpp` is the only code allowed to write flash at runtime (a test fails if another source
calls `flash_range_*`), and every flash write goes through its `flash_safe_execute()` entry point.

## SD card: robot logs

On a bundle saved to an SD card, the robot's newest current-boot `.wpilog` rides along:

- The board lists `GET /api/support/robotlogs` and opts the newest path into the generate request.
- The bundle then gains a `robotlogs.zip` member.
- Systemcore OS builds with that opt-in feature. `supported: false` means the plain bundle.
- The Driver Station's logs are not fetched, because nothing serves them.

## Tested

- On a board attached to a Systemcore: save, wraparound eviction, export, eject.
- On Windows and an Android phone: mount, copy, eject.
- Not at a real field.
- One unexplained failure to re-enumerate after an eject has been seen.
