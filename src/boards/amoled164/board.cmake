# Waveshare RP2350-Touch-AMOLED-1.64: everything the root CMakeLists.txt needs to build it.
# Display, touch and IMU-driven rotation; the QSPI display transport runs over PIO + DMA, not a
# hardware SPI peripheral (src/drivers/amoled164/amoled_qspi.pio). Paths are relative to the
# repository root. The variable contract is in docs/developing.md ("Boards").

set(CANARY_BOARD_PICO_BOARD pico2)
# The SDK's pico2 header says 4 MiB; this board carries a 16 MiB flash (W25Q128JVSIQ) and the log
# store (src/log_store/) lives above 4 MiB. The image is still ~1.8 MB.
set(CANARY_BOARD_FLASH_BYTES 16777216)
set(CANARY_BOARD_SOURCES
    src/boards/amoled164/board_amoled164.cpp
    src/board/board_display_power.cpp
    src/boards/amoled164/board_touch_trace.cpp
    src/drivers/amoled164/waveshare_rp2350_amoled_164.cpp
    src/drivers/amoled164/waveshare_rp2350_amoled_164_power.cpp
    src/drivers/amoled164/ft3168_touch.cpp
    src/drivers/amoled164/qmi8658_imu.cpp
    # The TF slot: SPI-mode card driver, FatFs (vendor/fatfs, R0.16) and the store on top of them.
    src/drivers/sd/sd_spi.cpp
    src/log_store/sd_store.cpp
    vendor/fatfs/ff.c
    vendor/fatfs/ffunicode.c
)
# Compiled at -O3 while the rest is -O2 (root CMakeLists.txt): the pixel paths.
set(CANARY_BOARD_O3_SOURCES src/drivers/amoled164/waveshare_rp2350_amoled_164.cpp)
set(CANARY_BOARD_PIO_HEADERS src/drivers/amoled164/amoled_qspi.pio)
set(CANARY_BOARD_LIBRARIES hardware_spi hardware_pio hardware_i2c)
set(CANARY_BOARD_DEFINITIONS CANARY_HAS_SD=1)
set(CANARY_BOARD_INCLUDE_DIRS vendor/fatfs)
set(CANARY_BOARD_TEXT_EXCLUDES src/boards/amoled164/text_excludes.incl)
set(CANARY_BOARD_STATUS supported)
# A conservative floor, well under the ~74 KB the dev build leaves (report-memory.py); raise it only
# once a higher one is bench-verified.
set(CANARY_BOARD_MIN_HEADROOM 22000)
