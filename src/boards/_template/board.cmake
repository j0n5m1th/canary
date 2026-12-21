# Skeleton of a board.cmake: copy src/boards/_template to src/boards/<id> and follow
# docs/internals/adding-a-board.md. Never built, never listed by scripts/list-boards.py; the
# next line stops a build that selects it. Delete that line in your copy, not here.
message(FATAL_ERROR "src/boards/_template is a skeleton, not a board: copy me to src/boards/<id>")

# Paths below are relative to the repository root. Replace every _template and every TODO.

# The Pico SDK board header whose pin and flash defaults apply (pico2 for a plain RP2350 module).
set(CANARY_BOARD_PICO_BOARD pico2)
# The board's real flash size. The root file calls pico_override_flash_size with it, and the
# board's .cpp static_asserts it against BoardInfo.flash_bytes in board_config.h.
set(CANARY_BOARD_FLASH_BYTES 4194304)  # TODO
# The board's .cpp, its driver .cpp files, and anything optional (SD card, FatFs, shared services
# such as src/board/board_display_power.cpp).
set(CANARY_BOARD_SOURCES
    src/boards/_template/board_template.cpp  # TODO: src/boards/<id>/board_<id>.cpp
)
# .pio programs, for pico_generate_pio_header.
set(CANARY_BOARD_PIO_HEADERS)
# Pico SDK libraries the board needs: hardware_spi, hardware_pio, hardware_i2c, ...
set(CANARY_BOARD_LIBRARIES)
# Compile definitions for the whole firmware, e.g. CANARY_HAS_SD=1. Must agree with BoardInfo.
set(CANARY_BOARD_DEFINITIONS)
# Extra include directories (vendor/fatfs for an SD slot). src/boards/<id> is always added.
set(CANARY_BOARD_INCLUDE_DIRS)
# The board's objects that run from SRAM. Empty until profiled (see that file).
set(CANARY_BOARD_TEXT_EXCLUDES src/boards/_template/text_excludes.incl)  # TODO: src/boards/<id>/...
# experimental: CI only builds it. supported: CI also builds and checks the release image, so only
# a board whose hardware has been verified.
set(CANARY_BOARD_STATUS experimental)
# The SRAM headroom floor in bytes CI enforces: about half of what
# `python scripts/report-memory.py --board <id>` prints once the board builds.
set(CANARY_BOARD_MIN_HEADROOM 2048)  # TODO

# Optional: anything the variables above cannot say. The root file calls it with the target name.
# function(canary_board_configure target)
# endfunction()
