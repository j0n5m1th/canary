# The page builder runs the firmware's own code as WebAssembly

The Builder on the site lays out a Custom page by dragging widgets onto a simulated Board and exports the JSON. The simulation is not a re-implementation: the firmware's parser (`page_def_json.c`), page code and widgets, drawn by LVGL, are compiled to WebAssembly (`tools/pagebuilder/`, `scripts/build-pagebuilder-wasm.py`) and run in the browser, and the same package is served from the Systemcore on port 5804. A page the Builder accepts is therefore one the Board accepts, and what the Builder draws is what the Board draws.

Sharing the parser and the rendering was a goal from the start: reuse as much of the firmware as possible so the experience is consistent and the code is not duplicated. The cost is that the firmware's page code must stay host-buildable (plain LVGL widgets in `src/widgets/` with no hardware, parsing separate from lwIP glue), and a change to a widget or the parser reaches the site only through a rebuilt WASM engine.

The page schema (`docs/nt4-pages.schema.json`) and the parser are checked against each other on every test run, so the documented format cannot drift from the one the firmware and the Builder enforce.
