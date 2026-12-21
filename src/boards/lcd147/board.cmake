# Experimental reference board, build-checked only; not released; no hardware verification.
# Waveshare RP2350-LCD-1.47-A: ST7789V3 over hardware SPI0, no touch, IMU or SD slot. Paths are
# relative to the repository root. The variable contract is in docs/developing.md ("Boards").

set(CANARY_BOARD_PICO_BOARD pico2)
set(CANARY_BOARD_FLASH_BYTES 4194304)
set(CANARY_BOARD_SOURCES
    src/boards/lcd147/board_lcd147.cpp
    src/drivers/lcd147/waveshare_rp2350_lcd_147.cpp
)
set(CANARY_BOARD_PIO_HEADERS)
set(CANARY_BOARD_LIBRARIES hardware_spi)
set(CANARY_BOARD_DEFINITIONS)
set(CANARY_BOARD_INCLUDE_DIRS)
set(CANARY_BOARD_TEXT_EXCLUDES src/boards/lcd147/text_excludes.incl)
set(CANARY_BOARD_STATUS experimental)
# About half of the 96,100 B the dev build leaves (report-memory.py --board lcd147).
set(CANARY_BOARD_MIN_HEADROOM 48000)
