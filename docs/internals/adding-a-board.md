# Adding a board

A board is a directory `src/boards/<id>/`. This page is the order to do the work in. The variable
contract of `board.cmake` and the file list are in
[developing.md](../developing.md#boards); the rules the shared code keeps are in
[gotchas.md](gotchas.md). `src/boards/amoled164/` is the supported board and `src/boards/lcd147/` is the
experimental reference board (fixed SPI display, no touch, no IMU, no blit, no SD): read the one
nearest to your hardware next to the template.

What you write is small: a `board_config.h` of constants, a `board_<id>.cpp` that implements the
functions of `src/board/board.h`, a `board.cmake`, and the display (and touch, IMU) drivers under
`src/drivers/`. Nothing in `src/` outside `drivers/` names a board or a chip, and a test enforces it
(`tests/scripts/test_board_leaks.py`): shared code asks `canary_board_info()` and calls
`canary_board_*`.

## Checklist

1. **Copy the skeleton.** `cp -r src/boards/_template src/boards/<id>`. The id is lowercase letters and
   digits (`[a-z0-9]+`): it is the directory, the CMake id, the release `board_target` and what
   `/Canary/Status` reports. Delete the `message(FATAL_ERROR "... copy me ...")` line in your
   `board.cmake` (the template keeps it so nothing can build the template), rename
   `board_template.cpp` to `board_<id>.cpp`, and replace every `_template` and `TODO`. `_template`
   itself is skipped everywhere a board is listed (`scripts/list-boards.py`, CI, `build.py --board`).
2. **Pins and wiring.** Put the pin map as `constexpr` in the driver header, with the schematic or
   wiki link in a comment. Check it against what is already taken: USB is the chip's own, the
   debug UART is GP0 (TX) and GP1 (RX), and the SD driver's SPI0 pins are constants in
   `src/drivers/sd/sd_spi.cpp` (GP18 to GP23), so a board with an SD slot on other pins first turns
   those into parameters.
3. **Display driver.** Pick the transport (hardware SPI, QSPI over PIO, parallel) and the DMA
   channels: `git grep -n dma_claim src/` lists what is claimed today (the AMOLED driver takes two
   with `dma_claim_unused_channel()`). Pixels are RGB565 on every board (`lv_conf.h`); swap bytes
   in the driver if the panel wants it. Honor the panel's window quirks in `flush()`: the CO5300
   drops the first column of a window crossing column 256 ([gotchas.md](gotchas.md)). Keep the pure
   logic (window math, pixel conversion) in a header-only `*_ops.h` with a host test in
   `tests/drivers/<chip>/`, registered in `tests/drivers/tests.cmake`.
4. **`board_config.h`.** Fill in every field, with the size, shape and `bezel_clearance_px`. For a
   rounded panel measure the clearance with the `SafeAreaCalib` built-in page (see
   `src/widgets/page_safe_area.h`); until it is measured say so in a comment and keep 8, which
   leaves every layout as it is. Register the file in `tests/board/test_board_info.cpp` (a
   namespace and a call to `check_self_consistent()`): nothing fails if you forget.
5. **Touch.** Set `TouchKind`. Turn raw touches into a `BoardGesture` with the classifier in
   `drivers/common/touch_gesture.h`, return it from `canary_board_poll()`, and report the finger
   on its way to a long press from `canary_board_hold()`. Never call `i2c_*_blocking()`: use the
   `i2c_*_timeout_us()` calls (one NACK from a touch chip is normal). A pure mapping header goes in
   `src/boards/<id>/` with a host test, as `board_amoled164_mappings.h` does.
6. **Rotation.** `RotationKind::kFixed` (set it at init, make `canary_board_set_render_orientation()`
   a no-op) or `kImu` (read the sensor in `canary_board_poll()`, map it with
   `drivers/common/imu_orientation.h` and `render_orientation.h`, debounce it with that header's
   `ImuOrientationSettler`, and honor `canary_board_set_render_orientation()` by telling the
   settler through `set_pinned()`). LVGL's display rotation turns the picture
   counterclockwise: check any sign against a real `lv_display_t`.
7. **Panel power.** An OLED opts into `BoardDisplayPower` (`src/board/board_display_power.*`, listed
   in `board.cmake`); the policy stays in `src/display_power/display_power_policy.h`. Otherwise set
   `manages_panel_power = false` and leave the four screen-power functions empty.
8. **Camera blit.** Implement `canary_board_blit()` with the driver's cross-core bus lock (core1
   calls it while core0 renders) and `static_assert` the driver's limit against
   `kBoardBlitMaxPixels`; or set `supports_blit = false` and return false. Nothing core1 calls may
   use lwIP, `debug_log_*` or LVGL beyond pure helpers.
9. **SD slot.** `CANARY_BOARD_DEFINITIONS CANARY_HAS_SD=1`, the `sd_spi.cpp`, `sd_store.cpp` and
   FatFs sources, `vendor/fatfs` in `CANARY_BOARD_INCLUDE_DIRS` and `hardware_spi` in
   `CANARY_BOARD_LIBRARIES` (copy the lines from `src/boards/amoled164/board.cmake`), with
   `has_sd = true`. Without a slot omit all of it; the `static_assert` in your `.cpp` catches a
   mismatch.
10. **Flash.** Put the real size in `CANARY_BOARD_FLASH_BYTES` and `BoardInfo.flash_bytes` (the
    build fails if they differ). The image, and the release license sector (the last 4 KiB of the
    first 4 MiB), stay below 4 MiB; the saved-logs store is everything from 4 MiB up
    (`src/log_store/log_store_layout.h`) and reads the flash's JEDEC id at run time, so a 4 MiB
    flash simply has no saved logs.
11. **Clock.** Stay at the stock 150 MHz. `CANARY_SYS_CLK_KHZ` is one cache variable for every
    board, and its non-stock path (`apply_sys_clock_non_stock()` in `src/board/sys_clock.cpp`)
    retimes the flash interface for the AMOLED board's flash part: verify your flash part before
    you overclock.
12. **Build.** `python scripts/build.py --board <id>` (its own `build-<id>/`, image
    `canary-<id>.uf2`; `--werror` as CI does). Fix the warnings, then
    `python scripts/report-memory.py --board <id>` and set `CANARY_BOARD_MIN_HEADROOM` to about
    half the headroom it prints (the other boards' `board.cmake` files show the pattern).
    The headroom is what CI enforces. Leave `text_excludes.incl`
    empty until you have profiled (`CANARY_PC_SAMPLE`, `scripts/dev/pc-profile.py`); the file
    lists the board's objects that run from SRAM and every byte there costs headroom.
    `scripts/boot-trace-decode.py --board <id>` reads your `boot_trace_files.txt`: file 1 is the
    board file, file 2 the display driver.
13. **Host tests.** `python scripts/run-tests.py`. `test_board_leaks.py` fails on a board or chip
    name in shared code: a helper that belongs to your board goes in `src/boards/<id>/` or
    `src/drivers/<chip>/`, and a script whose job is to know boards is added to `ALLOWED_FILES`
    with its reason. `test_null_board_interface` fails when `board.h` gains a function that
    `tests/fakes/boards/null_board/board_null.cpp` lacks; add it there and in your board. Add your
    drivers' tests (step 3) and mapping tests (step 5). `test_board_template.py` fails when the
    template falls behind `board.h`, `BoardInfo` or the `board.cmake` contract.
14. **Visuals.** The host tools take their size from one `board_config.h`: for a one-off look
    configure `tools/lv_preview` with `-DCANARY_HOST_BOARD=<id>`, or add a host profile under
    `tests/fakes/boards/<name>_board/` and use `python scripts/render-preview.py --profile <name>`. The
    page-activation and camera-layout tests also run on the 320 x 172 `compact` profile, which
    stands in for a small touchless panel. There is one field map asset (`src/img/field26_img.c`),
    converted to the default board's page size (`scripts/convert-field-image.py --width <w>`); on a
    page of another size the Field widget scales it every frame in software
    (`lv_field.cpp`), which costs time you should measure. Goldens (`tests/golden/`) exist only for
    the default board's 456 x 280 and 280 x 456 pages and carry no board id, so an experimental
    board has none; a second `supported` board needs a golden layout decision first.
15. **Release.** An `experimental` board is only build-checked by CI and never released. To promote one to `supported`, change `CANARY_BOARD_STATUS`: CI then builds
    its release image and checks its headroom floor. The staged names and the manifest
    `board_target` follow the id (`canary-<id>-<version>.uf2`, see
    [releasing.md](../releasing.md)); `release.yml` builds only the default board, and the web
    flasher (rebuilt separately) must list the id before a release names it.
16. **Hardware bring-up.** In this order, the first failure stops you: USB enumerates (RNDIS must
    stay configuration #1, `usb_descriptors.c`; check Windows for Code 28 and Linux
    `dmesg`), the debug log arrives (`scripts/udp-log-listen.py`), the display shows the
    `Connecting` page, touch and swipes, rotation, NT4 data against the WPILib simulator, the
    camera page if the board blits, a saved log if it has an SD card or the flash room.
    Never flash a profiling image with under about 1.1 KB of headroom.

## What the checks cannot tell you

`list-boards.py`, the CI matrix and `build.py --board` find your board by its directory. The null
board and the leak test prove the shared code does not depend on any one board, not that your
board works. Only the bring-up in step 16 does that, so state in the pull request what you ran on
the real board.
