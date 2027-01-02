# Gotchas

The reasoning behind the one-line rules in [CLAUDE.md](../../CLAUDE.md#things-that-bite-here), in
the same order. Read the entry for the area you are touching.

## USB config order

*The decision behind this: [ADR 0010, the Board is a USB Ethernet adapter](../adr/0010-the-board-is-a-usb-ethernet-adapter.md).*

RNDIS is the USB network protocol Windows uses for the Board. Its configuration must be number 1
in `src/usb_descriptors.c`. If it is not, Windows shows Code 28 ("no driver") and NT4 never
connects. Linux and the Systemcore are unaffected, so the mistake can pass Linux-only testing.

## Never name a C++ function `board_init()`

TinyUSB's `bsp/board_api.h` declares an `extern "C" board_init()`. A C++ function with the same name
silently becomes that one ([dcl.link]), with no warning. This is why every function in `board.h` is
prefixed `canary_board_`.

TinyUSB's own `board_init()` is also deliberately never called in `boot_network()`. On the Waveshare
RP2350-Touch-AMOLED-1.64 it hangs permanently at that point in boot (found by bisection; most likely
in its BOOTSEL-button read, which bit-bangs the flash chip-select and is sensitive to a custom
board's flash wiring differing from the reference Pico). Nothing here uses `board_led_write()`,
`board_button_read()` or `board_millis()`, and `stdio_init_all()` and `tusb_init()` do not depend on
it having run.

## Every published NT4 value needs a clock-synced timestamp

Call `nt4_clock_sync_to_server_time()` for the timestamp of every NT4 value the board publishes.
Never use `0` or a raw local clock reading. A `0` timestamp is a no-op "weak" write in the NT4.1
spec, and unsynchronized clocks make "the largest timestamp wins" meaningless. Even a small, valid
local timestamp can lose that comparison against a publisher whose clock is unrelated and started
earlier (a robot program's uptime has no fixed relationship to the board's); only the server-synced
time base makes the ordering mean anything.

## Only a lone board publishes a common `/Canary/` topic

*The decision behind this: [ADR 0020, several Boards on one robot](../adr/0020-several-boards-on-one-robot.md).*

Several boards share one NT4 server, so boards writing the same topic overwrite each other. What a
board publishes about itself goes under `device_topic()` (`src/identity/device_identity.h`). The
plain `/Canary/Status/*` and a swipe's `/Canary/ActivePage` go out only while
`src/canary_nt4/nt4_solo.c`
says no other board is there; `nt4_set_plain_topics()` is the one switch, and every new session
starts with it off. A new input gets both a common name and a board's own, and the board's own
overrides.

## `NT4_TOPIC_TYPE_MAX` must fit `"struct:<TypeName>"`

`NT4_TOPIC_TYPE_MAX` in `src/nt4/nt4_topics.h` must be large enough for `"struct:<TypeName>"`. If it
is too small, the whole announce message fails to parse without any error, and the topic is never
registered under any id.

## NT4 subscriptions are refcounted

*The decision behind this: [ADR 0008, only one page is alive at a time](../adr/0008-only-one-page-is-alive-at-a-time.md).*

Balance every *granted* `nt4_subscribe()` with exactly one `nt4_unsubscribe()`. `nt4_subscribe()`
returns `false` when the set is full. Never release a rejected one.

The page owns every widget's subscriptions, and the widgets hold none. `widget_factory_topics()`
(`src/pages/widget_factory.cpp`) is the one rule for what a widget kind reads (its descriptor topic,
a second fixed topic, a topic the widget itself names, or nothing; a new kind does not compile until
it says). `mounted_page::mount()` takes them and records the names that were granted;
`unmount()` gives back exactly those, before the widget goes. An unbalanced release unsubscribes
some other holder of the same name. A missing one leaks one of only 23 slots (the comment on
`NT4_MAX_SUBSCRIPTIONS` points to the budget in [pages.md](pages.md#subscription-budget)).

The permanent subscriptions go through `nt4_subscribe_permanent()`:

- the common `/Canary/` inputs, one name each, taken by the feature that reads it;
- the board's own `/Canary/Devices/<id>/` prefix (never all of `/Canary/`, which would bring in
  every other board's topics);
- `/CameraPublisher`;
- the ControlWord.

They are sent once per connection under their own subscription id. Only the page's topics are
rewritten on a page switch (subscription id 2). Re-sending a subscription makes ntcore re-send
every value it matches, so never route a per-page change through the permanent set, or each switch
re-delivers every page definition.

Re-sending a subuid replaces its list on the server. A class that became empty must be
unsubscribed: that is the only way to make the server drop the subuid instead of keeping the last
non-empty list it saw. Only the class that changed is sent, and a failed send leaves it dirty for
a retry.

## One bad NT4 value costs only itself

The binary-frame decoder finds each record's extent with `nt4_msgpack_skip()` before it reads the
record. The receive buffer (`NT4_RX_BUF`, 8 KB) must hold one record, not one message.

A frame bigger than the buffer is decoded record by record (`nt4_binary_frame_apply_prefix()`), so
a page definition can be up to `PAGE_DEF_MAX_BYTES` (8,000) while the rest of its message still
applies. A record over the buffer is skipped by length and counted (`O` in the diagnostics line). It
never aborts the frame. Code that reads a value out of `s_rx` gets a pointer that is valid only
during the call, because the session's `consume()` moves the buffer.

How errors are counted:

- A malformed record: the decoder counts it itself.
- A last record cut off by the frame's end: a parser error.
- A record too big for the buffer: valid but too long to keep, so it counts as oversize (`O`).

A ping is answered inline in the receive loop (the WebSocket session's,
`src/ws_session/ws_session.c`, for the NT4 and hub connections alike), not left to the pong flush
in `nt4_poll()`. A flooded server's batch can take long enough to drain that the server's own
keepalive gives up ("connection timed out") although the board was never unresponsive.

## `tud_network_recv_cb()` returns `true` only for a frame it actually queued

TinyUSB re-arms the RNDIS receive endpoint only when the callback returns `false`, or when
`service_traffic()` calls `tud_network_recv_renew()` for a frame it took off the queue. If the
callback accepts a frame without queueing it (an empty frame, or a failed `PBUF_POOL` allocation),
USB receive stops permanently while USB control keeps working.

The two ways to reach the callback without queueing are a zero-length frame (TinyUSB hands over a
transfer that was not a well-formed RNDIS data packet) and `PBUF_POOL` running dry (lwIP can briefly
hold every pool pbuf, for example in TCP's out-of-order queue; `sys_check_timeouts()` frees them).
Refusing drops only that frame and TCP retransmits it. The wedge was seen once on a real Systemcore,
where with no TCP ACKs coming back unacknowledged NT4/Alerts data filled lwIP's heap until even the UDP
debug log could not send. Fault injection reproduces it on demand.

Incoming frames sit in an 8-slot ring drained by `service_traffic()` (one `tud_network_recv_renew()`
per frame taken). With a single slot, a burst of value updates won it ahead of a WebSocket ping almost
every time, starving the board's pongs until the server's keepalive dropped the connection. Ring-full
drops are counted and logged over the UDP trace channel (not UART: the callback runs inside
`tud_task()`), not shown on screen.

## Never use `i2c_*_blocking()`

*The decision behind this: [ADR 0011, one cooperative loop, no RTOS](../adr/0011-one-cooperative-loop-no-rtos.md).*

The plain `i2c_*_blocking()` calls spin forever if a device holds the bus. With no RTOS, that
freezes the whole board until the watchdog reboots it. Use the `i2c_*_timeout_us()` variants. The
touch and IMU drivers report failures through `take_bus_error()`, and `canary_board_poll()` recovers
the bus.

The FT3168 touch controller NACKs occasionally in normal operation (every so often, and
always the first transfer after wake). Do not treat a single NACK as a fault.

## Outgoing frames go through `s_transmit_frames`

TinyUSB's RNDIS driver has one transmit buffer. Frames queue in `s_transmit_frames` in `src/network/usb_netif.cpp`
instead of going straight to `tud_network_xmit()`, because dropping a frame while the buffer is busy
causes occasional ping loss and NT4 TCP retransmits. `tud_network_xmit_cb()` assumes every `ref` is
a queued `TransmitFrame`.

Before the queue, every frame produced while the buffer was busy was dropped: occasional pings when
idle and a large share of them under heavy NT4 traffic, and each lost TCP segment cost the NT4
connection a retransmit timeout. Frames are copied in, not `pbuf_ref()`'d, because lwIP rewrites TCP
headers in place on retransmit.

`linkoutput_fn()` must never wait for the endpoint or call `tud_task()` (TinyUSB's own
`net_lwip_webserver` example spins there, and this firmware once did too). `tud_task()` is not
re-entrant: called from lwIP's transmit path it runs TinyUSB's endpoint callbacks back into lwIP
(`NO_SYS=1`, no protection) and processes completion events out from under the outer call. That
corrupts the RP2350 USB controller's OUT-endpoint bookkeeping and trips
`assert(buf_ctrl & USB_BUF_CTRL_FULL)` in `rp2040_usb.c` `sync_ep_buffer()`. On a board with no
debugger that is a BKPT that escalates to a HardFault: display dark, USB silent, every host control
transfer timing out.

The watchdog post-mortem (`src/boot_trace.h`) confirmed it. It only bit against a real Systemcore,
because the spin only runs while the host is not draining the IN endpoint (during Linux
`rndis_host`'s probe). `canary_usb_task()` also refuses re-entry, so the invariant does not depend
on each call site. When the queue is full the frame is dropped and `ERR_MEM` returned (lwIP leaves
the segment queued for retransmission), as a real NIC does with a full ring.

## TCP port 1740 on the Systemcore is the Driver Station's, with ONE slot: never poll or probe it.

*The decision behind this: [ADR 0006, never connect to the Driver Station's port](../adr/0006-never-connect-to-the-driver-stations-port.md).*

The Systemcore's Driver Station daemon (`MrcCommDaemon`) accepts one connection on TCP port 1740 and
replaces it with every new one ("New connection replacing old connection" in
`journalctl -u mrccomm`). It also treats the greeting in `alerts_protocol.h` as a Driver Station's.
A board that opens a connection there makes the real Driver Station drop its link.

Alerts come from the Systemcore's diagnostics hub (port 6810,
`/Netcomm/Alerts/<group>/<level>/<id>/{active,text}`, `src/alerts/alerts_hub.*`), which is a normal
multi-client NT4 server. The only connection the board makes to port 1740 is the System menu's
confirmed restart or reboot (`systemcore_control_client.cpp`). It is refused while the ControlWord
says a Driver Station is attached (`Reason::kDriverStationAttached`). "Is a Systemcore there?" is
answered by the hub connection, never by connecting to 1740.

Verify any change near this with a real Driver Station attached. On the Systemcore,
`sudo journalctl -u mrccomm --since "-1 min" | grep -c "New connection from remote <board ip>"` must
stay 0.

## CO5300 drops the first column of a window crossing column 256

The CO5300 display controller drops the first column of any window that crosses column address 256
(physical column 236 after the 20-pixel padding). `co5300::plan_windows()` splits such windows in
two for `flush()` and `blit()` alike. Keep that split in any rework of `flush()`, `blit()` or
`set_window()`, or a one-pixel stale line returns along the edges of LVGL's render strips. The host
cannot see it: LVGL's output is correct and only the panel mis-writes.

## LVGL draw callbacks run once per render strip

LVGL renders an invalidated area in horizontal strips (the draw buffer holds a few dozen rows) and
calls a custom `draw()` once for each strip. Queue only the draw calls that intersect
`layer->_clip_area`. Compute geometry once per redraw, not in `draw()`, especially double-precision
trigonometry, which the RP2350's FPU emulates in software. `NT4SwerveChassis::draw()` shows the
pattern.

## Hot code runs from SRAM

The code that runs often (the main loop, LVGL's draw code, the USB and display paths) runs from
SRAM. `ld/default_text_excludes.incl.in` chooses it per object file. Anything not listed runs from
flash through a 16 KB XIP (execute-in-place) cache, which it can overflow. Code layout alone swung
the main loop by about 30% when it ran from flash.

New hot code (a new widget, a new per-iteration call) lands in flash. Watch `XIP misses/s` on the
once-per-second `loop:` log line. To choose objects, profile (`CANARY_PC_SAMPLE`,
`scripts/dev/pc-profile.py`) instead of guessing, and check the free RAM with
`scripts/report-memory.py`. For layout experiments, dead padding must be referenced (`--gc-sections`
drops it silently) and must sit in a flash-resident file.

## SRAM is nearly full

`python scripts/report-memory.py` prints the headroom (`--build-dir build-release` for the release
build, which has more). [memory.md](memory.md#what-past-savings-settled) lists what earlier
savings settled.

The objects in `ld/default_text_excludes.incl.in` and the board's `text_excludes.incl`
(`page_manager.cpp.obj`, `board_amoled164.cpp.obj`, the AMOLED driver, `main.cpp.obj`,
`usb_netif.cpp.obj` and others) run from SRAM, so every byte of code added to them costs SRAM. Put
cold code (once per page change, a few times a second) in its own translation unit that is *not*
in that list, so it stays in flash. Examples: `src/pages/page_presentation.cpp`,
`src/pages/active_page_decision.cpp`, `src/board/board_display_power.cpp`,
`src/drivers/amoled164/waveshare_rp2350_amoled_164_power.cpp`.

Run `report-memory.py` after touching those files. Moving a function out of a hot object can also
make the compiler *inline* a neighbor's callee into it (that is why `write_command()` is
`noinline`). Compare per-symbol sizes (`arm-none-eabi-nm -S --size-sort`) against a build of the
previous commit instead of guessing.

## A page is never touch-scrolled; its container's `translate` is set only in `page_apply_pixel_shift()`

The page container and every object above it up to the screen have `LV_OBJ_FLAG_SCROLLABLE` removed
(`page_manager.cpp`). The burn-in pixel shift moves the container a couple of pixels past its
parent. If it were scrollable, LVGL would let a finger drag the whole page and bounce it back. The
`PAGE-014` test simulates drags to keep it that way.

The container's `translate` is the burn-in shift plus the swipe animation's offset. It is set in one
place, `page_apply_pixel_shift()`. Do not set it anywhere else. `PAGE_MANAGER_SAFE_AREA_INSET_PX` is
the calibrated bezel clearance plus the shift's amplitude, so shifted content never gets closer to
the bezel than what was measured.

## Dimming/off rules live only in `src/display_power/display_power_policy.h`

One table decides when the screen dims or turns off: `src/display_power/display_power_policy.h`.
Every timing is in `display_power_config.h`, with a compile-time master switch; the motion
detector's thresholds live with the detector in `src/drivers/common/imu_motion.h`. Do not add
dimming conditions anywhere else. Add a situation to the table, a line to `classify()`, and tests.

A runtime brightness or panel-power command must take the panel bus ownership that an LVGL flush or
a camera blit holds (`acquire_bus()`), as `set_brightness()` and `set_display_on()` do.

## LVGL display rotation turns the picture counterclockwise

Rotation 90 sends a logical point's rightward direction to physical up (see
`lv_display_rotate_point()`). That is counterclockwise, not clockwise as the enum's 0/90/180/270
suggests. Anything that must cancel or follow the rotation (the Field map's turn, a swipe's
direction) gets the sign wrong if it assumes clockwise. A comment's reading of the direction is not
evidence. Check against LVGL's own transform on a real `lv_display_t`, as
`test_the_map_sits_at_the_same_place_on_the_panel_in_every_hold` in `test_field_placement` does.

## Field map asset is pre-converted to the page's exact draw size

The Field page draws its map at an exact size, so drawing it is a plain copy. The map is WPILib's
2026 field image (`src/img/field26.png`), cropped to the playing field plus an equal margin by the script.
`scripts/convert-field-image.py --width 436` produces the asset for the AMOLED's landscape page
(456x280 minus the 10-pixel inset). If the page's content size changes (the inset, the panel),
`test_page_activation_memory` fails and says to regenerate it. The robot's pose-to-pixel constants
are regenerated with the image and checked against the real field geometry by
`test_field_placement`.

The script also writes three pre-turned copies (`_cw`, `_acw`, `_half`), so the map stays in one
place on the panel in every orientation (`lv_field::map_turn_for()`).

## A widget `poll()` runs ~30k times/s

A widget's `poll()` that is not rate-limited runs about 30,000 times a second. Gate its reads on
`nt4_value_generation_ref()`. Polling a topic by name, copying it and comparing it on every
iteration costs a large share of all CPU for the swerve diagram alone.

Keep an `nt4_topic_ref_t` plus the last generation seen, and read (through the `_ref` getters) only
when the generation moves, as `NT4SwerveChassis` and `NT4Field` do. In anything that runs every
iteration, use `nt4_is_connected()`, not `strcmp(nt4_status(), ...)`.

## Core1 runs the camera decoder

*The decision behind this: [ADR 0012, camera video is MJPEG decoded on core1](../adr/0012-camera-video-is-mjpeg-decoded-on-core1.md).*

Core 1 runs the camera decoder (`src/camera/camera_stream.cpp`), launched the first time a
camera page opens. Anything core 1 calls must be safe off core 0: no lwIP, no `debug_log_*`, and
no LVGL beyond the pure helpers `blit()` already uses (`lv_draw_sw_rotate()`; the physical window comes from the pure `co5300::plan_windows()`).

Core 1 decodes into memory that `camera_stream.cpp` owns (decoder state and frame pair, from LVGL's
pool): it is freed only by `camera_stream_release()` when core 1 is idle, never by the widget, and
a timed-out release strands it for good ("Camera: restart needed").

Core 1 reaches the panel only through `canary_board_blit()`, which shares the display with LVGL's
`flush()` through the driver's cross-core bus lock. Any new code that writes to the CO5300 (a
command, a runtime brightness change) must take that lock too.

The only runtime flash writer is the log store (`src/log_store/`). It goes through
`flash_safe_execute()`, because core 1 would fault executing from flash mid-erase. No other code may
write flash. See [saved-logs.md](saved-logs.md).

## `CANARY_SYS_CLK_KHZ` changes clk_sys for everything

`CANARY_SYS_CLK_KHZ` sets clk_sys for everything. It is applied before any peripheral initialization
(`apply_sys_clock()` in `src/board/sys_clock.h`), so the UART and I2C dividers follow it, and the display PIO divider is
computed from clk_sys too. New code that hardcodes a 150 MHz assumption (a PIO clock divider, a
cycle-count delay) breaks under it.

## Release builds (`CANARY_RELEASE`) don't evaluate log arguments

*The decision behind this: [ADR 0014, release images are silent](../adr/0014-release-images-are-silent.md).*

In a release build (`CANARY_RELEASE`, `build.py --release`) the log calls are not evaluated. Log
arguments must have no side effects. Code that formats a log line before logging it must start with
`if (CANARY_RELEASE) return;`.

`src/debug_log.h` turns `debug_log_linef()`, `debug_log_trace_linef()`, `debug_log_line()` and
`debug_log_uart_printf()` into `sizeof` of an undefined function, so the strings never reach the
image. Use `debug_log_uart_printf()`, not a bare `printf("[...")`, for UART diagnostics. A
`snprintf` into a local buffer that is then logged is NOT removed this way, because the compiler
cannot drop the formatting call. `scripts/check-release-image.py` fails the release build on any
leftover log text, and it finds the `[Tag] ` prefixes from the source on its own.

A release image also records boot-trace marks as a file and line code (`BOOT_TRACE_FILE_ID`, which
every file that calls `boot_trace_mark()` must define; decode with `scripts/boot-trace-decode.py`).
It is built with `-ffile-prefix-map`, so no build path is in it. A release build also has more SRAM
headroom than a dev build; see the "SRAM is nearly full" rule above.

## `debug_log_linef()` is ~8 ms/line

`debug_log_linef()` does a blocking 115200-baud UART `printf` (about 8 ms per line) and republishes
the line over the NT4 TCP connection. Called once per announced topic, it stalls a large announce
burst long enough for the server's keepalive to drop the connection. Use `debug_log_trace_linef()`
(UDP queue only) or `DEBUG_LOG_TRACE` for per-item lines.

The main loop's boot-trace replay (repeated every 30 s so a late listener gets the
history) is the standing example. It uses the trace variant and emits one line per pass, only
while `debug_log_udp_queue_idle()`. Over the primary channel it cost a long stall of the loop every
30 s (a UART write plus the NT4 republish per line), a visible stutter in animated
widgets. Emitted as one burst, the datagrams overrun the transmit queue, which drops rather than
waits, and most are lost.

## Golden images (`tests/golden/*.png`) gate every built-in page

`golden-images.py check` renders the REAL `kBuiltinPages` through `page_manager` with fixed fake
values and frozen time, and compares each picture with a PNG in `tests/golden/`. Anything over a
small noise tolerance fails, so even a one-step color change or a reworded label trips it.

If the change is intended, run `update`, open the `.diff.png` and new PNGs to confirm that only
what you meant to change moved, and commit the PNGs with the code. Never hand-edit the PNGs. The
goldens were made on Windows: if a Linux run shows only isolated anti-aliasing differences, loosen
`--tolerance` or `--noise-pixels` instead of regenerating. Details:
[testing.md](testing.md#golden-image-regression-tests).

## `test_user_flows`

The test that moves when a swipe, tap, long press or the System menu changes. Gesture handling lives in
`src/input/gesture_router.cpp` (new gesture handling goes there, not in the main loop), and
`sim::loop_iteration()` drives the firmware's own `app_loop_ui_step()` so the order cannot drift
(`tests/scripts/test_sim_loop_order.py` enforces the wiring). How it works:
[testing.md](testing.md#behavioral-user-workflow-tests).

## `test_scripted_drive`

The test that moves when the NT4 receive path, the struct decoders or the FMS, Swerve and Field widgets
change. Extend the timeline (a new `checkpoint` plus a case that calls `run_to("name")`) instead of loosening an
assertion; cases must run in timeline order because `page_manager` keeps file-scope state. After an `unannounce`
the widgets keep showing the last value, and the test pins that. How it works:
[testing.md](testing.md#scripted-drive-regression-test).

## Widgets attach shared theme styles, never copy a theme color onto an object

The theme (`src/widgets/lv_theme_canary.{h,cpp}`) owns every shared `lv_style_t` as a plain member
of one struct, built once by `build_styles()`. A look that depends on state is a theme style added
or removed (or a state selector such as `LV_STATE_CHECKED`), never `lv_obj_set_style_*color()` with
a theme color. A local style always beats an added style for the same property, so mixing them
silently pins the color.

Widgets whose color cannot be a style (an `lv_led`'s color, a value-resolved color) compare
`lv_theme_canary::generation()` with what they last applied and re-resolve.
`lv_theme_canary::apply_accent()` is the whole accent-color change.
`tests/scripts/test_theme_usage.py` fails the build if an accent getter is called, or an accent
color is copied onto an object, outside its short allow-list. The golden images are the pixel gate
for every theme change.

## The C heap and reported SRAM headroom are one pool

Every `new` or `malloc` comes out of the C heap, and the main-SRAM headroom that `report-memory.py`
prints is that heap. A widget object, a standard container or a stdio buffer allocated at run time
uses it. A `new` that fails returns null on this build (no exceptions). For the current headroom,
run `python scripts/report-memory.py`.

Allocate large per-widget objects from LVGL's pool instead: derive the class from
`LVPoolAllocated` (`src/widgets/lv_pool_allocated.h`; `NT4Selectable` does). To see
both pools at run time, read the once-per-second `loop:` debug line
(`scripts/udp-log-listen.py --port 6810`). It ends with `heapmin=NNNN lvmax=NN%`. `heapmin` is the
lowest FREE C heap in bytes seen so far (0 means the next allocation fails). `lvmax` is the highest
LVGL pool use as a percentage of `LV_MEM_SIZE`, sampled once a second by
`src/diagnostics/memory_watermarks.cpp`, so a shorter spike can be missed. Compare `heapmin` with
what `report-memory.py` reports before adding runtime allocations. Do not change `LV_MEM_SIZE`
without `lvmax` evidence: the camera page's frame buffers (two of up to 16 KiB) and its decoder state
take a large share of it while the page is up, and a smaller pool shrinks the largest
JPEG it accepts.

## Never flash a profiling image with under ~1.1 KB headroom

The PC sampler's buffers come out of the C heap. An image with almost no headroom did not enumerate
at all (descriptor read errors on the host, no NT4), so it could not be recovered remotely and the
board needed a physical BOOTSEL press. Check headroom with
`python scripts/report-memory.py --build-dir <dir>` before flashing a profiling image.

Build profiling images in a separate build directory. Wait for `Manufacturer: canary` in the host's
dmesg after each flash. Do not override `CMAKE_CXX_FLAGS_RELEASE` without `-g -O3 -DNDEBUG` (a build
without them overflowed RAM).
