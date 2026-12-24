# The Robot program owns customization, as strict JSON pages

Any robot-specific customization is published by the Robot program: each Custom page is one JSON document at `/Canary/Pages/<key>`, parsed by `page_def_json.c` and reported on `/Canary/Status/Pages`. The format is strict: the firmware applies no defaults (type, label, landscape and portrait placement and size, and decimals for number kinds are all required, and `"portrait":"same"` is written out), and unknown or duplicate keys are errors. The intent is a simple structure that can be verified offline (`docs/nt4-pages.schema.json`, `scripts/publish-page.py --check`) and that fails visibly.

The 0.2.0 API replaced an earlier tree of scalar topics, which brought publish-order rules, silent failures, no feedback in release builds and a 64 KB topic table. Client libraries and multi-board namespacing were left out of scope (one Board per robot at the time; [ADR 0020](0020-several-boards-on-one-robot.md) changed that).

## Status

accepted. Revisit if the strictness proves costly for teams writing pages, or if a format other than one JSON document per page would verify more simply. Robot code in the field depends on this wire format, so a change needs a migration plan, not a quiet edit.
