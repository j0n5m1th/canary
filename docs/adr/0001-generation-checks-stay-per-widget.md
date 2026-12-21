# Generation checks stay per widget

Widgets compare `nt4_value_generation_ref()` against a remembered value in several places (`command_button_state.h`, `toggle_switch_state.h`, `number_slider_state.h`, `nt4_selectable.cpp`, `nt4_swerve_chassis.cpp`, `nt4_field.cpp`), and `NT4PollGate` wraps a different check for the read-only widgets. These look like copies of one rule, but they mean different things: the write widgets treat generation 0 as "no value" and use the comparison to decide whether a robot value may override a local tap echo or a finger on the slider; the selectable treats a drop back to 0 as "topic vanished" and reads it; the field's alliance topic updates its cursor unconditionally; `NT4PollGate` decides when to repaint, with rate limiting and an idle refresh. A shared "consume rule" would need flags for each of these, so its interface would be about as large as the one comparison it hides. We keep the checks in each widget's state or `poll()`.

## Considered options

- A shared generation-cursor type used by the three write-widget state headers and the multi-topic widgets: rejected because the zero-handling and skip rules differ, and the type could not absorb the selectable, swerve or field cases without flags.
- Folding the write widgets into `NT4PollGate`: rejected because the gate coalesces and refreshes on idle, which would re-apply a stale robot value over a local echo.
