// BEHAVIOR: DISP-001, DISP-002 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "drivers/amoled164/co5300_pixel_ops.h"

#include <cstdint>
#include <cstdio>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

namespace {

// Software model of amoled_qspi.pio's qspi_4wire_data state machine:
// `out pins, 4` + `nop`, shift LEFT (MSB first), autopull at `threshold`
// bits. Each FIFO word contributes its top `threshold` bits, 4 at a time;
// the rest of the word is discarded by the next autopull. Returns the DIO
// nibbles in wire order.
std::vector<uint8_t> clock_out(const std::vector<uint32_t> &fifo_words, unsigned threshold) {
  std::vector<uint8_t> nibbles;
  for (uint32_t word : fifo_words) {
    for (unsigned shifted = 0; shifted < threshold; shifted += 4) {
      nibbles.push_back(static_cast<uint8_t>((word >> (28 - shifted)) & 0xF));
    }
  }
  return nibbles;
}

// What a narrow DMA write to a 32-bit FIFO register actually deposits: the
// bus replicates a halfword into both halves (and a byte into all four
// lanes) -- the property the 16-bit pixel DMA relies on.
uint32_t replicate_halfword(uint16_t halfword) {
  return (static_cast<uint32_t>(halfword) << 16) | halfword;
}
uint32_t replicate_byte(uint8_t byte) {
  return 0x01010101u * byte;
}

// The vendor reference's encoding this replaced: one 8-bit unit per FIFO
// word (unit << 24), sent at an 8-bit autopull threshold.
std::vector<uint32_t> reference_command_words(uint8_t value) {
  uint8_t units[4];
  for (int i = 0; i < 4; ++i) {
    const uint8_t bit_lo = (value & (1u << (2 * i))) ? 1 : 0;
    const uint8_t bit_hi = (value & (1u << (2 * i + 1))) ? 1 : 0;
    units[3 - i] = static_cast<uint8_t>(bit_lo | (bit_hi << 4));
  }
  std::vector<uint32_t> words;
  for (uint8_t unit : units) {
    words.push_back(static_cast<uint32_t>(unit) << 24);
  }
  return words;
}

std::vector<uint32_t> packed_command_words(uint8_t value) {
  uint32_t out[co5300::kWordsPerCommandByte];
  co5300::pack_command_byte(value, out);
  return std::vector<uint32_t>(out, out + co5300::kWordsPerCommandByte);
}

}  // namespace

// The packed encoding at the new threshold must put the exact same nibbles
// on the wire as the vendor encoding did at its 8-bit threshold -- for
// every possible byte value.
static void test_packed_command_bytes_match_reference_waveform_for_all_values(void) {
  for (unsigned value = 0; value < 256; ++value) {
    const std::vector<uint8_t> expected =
        clock_out(reference_command_words(static_cast<uint8_t>(value)), 8);
    const std::vector<uint8_t> actual =
        clock_out(packed_command_words(static_cast<uint8_t>(value)), co5300::kAutopullBits);
    TEST_ASSERT_EQUAL_size_t(expected.size(), actual.size());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected.data(), actual.data(), expected.size());
  }
}

// 1-wire-style: every nibble drives DIO0 only, MSB of the byte first.
static void test_command_byte_is_msb_first_on_dio0_only(void) {
  const std::vector<uint8_t> nibbles = clock_out(packed_command_words(0xA5), co5300::kAutopullBits);
  const uint8_t expected_bits[8] = {1, 0, 1, 0, 0, 1, 0, 1};  // 0xA5
  TEST_ASSERT_EQUAL_size_t(8, nibbles.size());
  for (size_t i = 0; i < 8; ++i) {
    TEST_ASSERT_EQUAL_UINT8(expected_bits[i], nibbles[i]);
  }
}

// The point of the change: an RGB565 pixel written to the FIFO as a
// 16-bit DMA transfer (straight from LVGL's little-endian buffer, no swap)
// goes out high byte first -- big-endian, the CO5300's wire order.
static void test_16bit_pixel_write_goes_out_big_endian(void) {
  const uint16_t pixels[3] = {0xF800 /* red */, 0x07E0 /* green */, 0x1234};
  std::vector<uint32_t> fifo;
  for (uint16_t pixel : pixels) {
    fifo.push_back(replicate_halfword(pixel));
  }
  const std::vector<uint8_t> nibbles = clock_out(fifo, co5300::kAutopullBits);
  const uint8_t expected[12] = {0xF, 0x8, 0x0, 0x0, 0x0, 0x7, 0xE, 0x0, 0x1, 0x2, 0x3, 0x4};
  TEST_ASSERT_EQUAL_size_t(12, nibbles.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, nibbles.data(), 12);
}

// And the old path for contrast: byte-wide DMA at an 8-bit threshold sent
// the buffer's bytes in memory order -- little-endian pixels came out
// low byte first, which is why the swap pass existed.
static void test_old_8bit_path_sent_memory_byte_order(void) {
  const uint16_t pixel = 0xF800;
  std::vector<uint32_t> fifo = {replicate_byte(static_cast<uint8_t>(pixel & 0xFF)),
                                replicate_byte(static_cast<uint8_t>(pixel >> 8))};
  const std::vector<uint8_t> nibbles = clock_out(fifo, 8);
  const uint8_t expected[4] = {0x0, 0x0, 0xF, 0x8};  // 0x00 then 0xF8
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, nibbles.data(), 4);
}

// The AMOLED board: 280 px wide panel, 20 px column padding, so physical
// column 236 has column address 256.
constexpr int32_t kPanelWidth = 280;
constexpr int32_t kSplitColumn = co5300::kColumnAddressSplit - 20;

static void test_column_split_forward_mapping(void) {
  // Landscape/portrait: physical column == logical coordinate.
  TEST_ASSERT_EQUAL_INT32(
      236, co5300::column_split_coordinate(208, 257, false, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(
      -1, co5300::column_split_coordinate(148, 207, false, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(
      -1, co5300::column_split_coordinate(236, 279, false, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(
      -1, co5300::column_split_coordinate(0, 235, false, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(
      236, co5300::column_split_coordinate(234, 237, false, kPanelWidth, kSplitColumn));
}

static void test_column_split_reversed_mapping(void) {
  // Flipped: physical column == 279 - coordinate, so address 256 is
  // coordinate 43 and the split starts the second part at 44.
  TEST_ASSERT_EQUAL_INT32(44,
                          co5300::column_split_coordinate(26, 85, true, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(
      -1, co5300::column_split_coordinate(44, 100, true, kPanelWidth, kSplitColumn));
  TEST_ASSERT_EQUAL_INT32(-1,
                          co5300::column_split_coordinate(0, 43, true, kPanelWidth, kSplitColumn));
}

// For every window, each part's physical column range must lie entirely on
// one side of the split column -- the property the driver relies on.
static void test_column_split_parts_never_straddle(void) {
  for (int reversed = 0; reversed < 2; ++reversed) {
    for (int32_t lo = 0; lo < kPanelWidth; lo += 2) {
      for (int32_t hi = lo + 1; hi < kPanelWidth; hi += 2) {
        const int32_t split =
            co5300::column_split_coordinate(lo, hi, reversed != 0, kPanelWidth, kSplitColumn);
        auto straddles = [&](int32_t a, int32_t b) {
          int32_t c1 = reversed ? kPanelWidth - 1 - b : a;
          int32_t c2 = reversed ? kPanelWidth - 1 - a : b;
          return c1 < kSplitColumn && c2 >= kSplitColumn;
        };
        if (split < 0) {
          TEST_ASSERT_FALSE(straddles(lo, hi));
        } else {
          TEST_ASSERT_FALSE(straddles(lo, split - 1));
          TEST_ASSERT_FALSE(straddles(split, hi));
          TEST_ASSERT_EQUAL_INT32(0, split % 2);  // keeps the CO5300's even alignment
        }
      }
    }
  }
}

// plan_windows(): the window plan flush() and blit() both send. The panel is natively
// 280 x 456 portrait; the logical area is in the held orientation's coordinates.
constexpr int32_t kPanelHeight = 456;

struct Hold {
  WaveshareRP2350AMOLED164Rotation rotation;
  lv_display_rotation_t lvgl;
  bool along_y;  // panel columns run along logical y
  const char *name;
};

const Hold kHolds[] = {
    {WaveshareRP2350AMOLED164Rotation::Portrait, LV_DISPLAY_ROTATION_0, false, "portrait"},
    {WaveshareRP2350AMOLED164Rotation::Landscape, LV_DISPLAY_ROTATION_90, true, "landscape"},
    {WaveshareRP2350AMOLED164Rotation::PortraitFlipped, LV_DISPLAY_ROTATION_180, false,
     "portrait flipped"},
    {WaveshareRP2350AMOLED164Rotation::LandscapeFlipped, LV_DISPLAY_ROTATION_270, true,
     "landscape flipped"},
};

// Checks one plan against LVGL's own rotation (a real lv_display_t, natively portrait like the
// panel), the column-256 rule and the exact tiling of `area`.
void check_plan(const Hold &hold, lv_display_t *display, const co5300::InclusiveArea &area) {
  const co5300::WindowPlan plan =
      co5300::plan_windows(hold.rotation, area, kPanelWidth, kPanelHeight, kSplitColumn);
  char message[128];
  std::snprintf(message, sizeof(message), "%s area (%d,%d)-(%d,%d)", hold.name,
                static_cast<int>(area.x1), static_cast<int>(area.y1), static_cast<int>(area.x2),
                static_cast<int>(area.y2));
  TEST_ASSERT_TRUE_MESSAGE(plan.count == 1 || plan.count == 2, message);

  for (int i = 0; i < plan.count; ++i) {
    const co5300::WindowPart &part = plan.parts[i];

    // (a) The physical window is what lv_display_rotate_area() gives that part.
    lv_area_t expected = {part.logical.x1, part.logical.y1, part.logical.x2, part.logical.y2};
    lv_display_rotate_area(display, &expected);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.x1, part.physical.x1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.y1, part.physical.y1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.x2, part.physical.x2, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.y2, part.physical.y2, message);

    // (b) It lies on the panel and does not cross the column-256 address.
    TEST_ASSERT_TRUE_MESSAGE(part.physical.x1 >= 0 && part.physical.x2 < kPanelWidth, message);
    TEST_ASSERT_TRUE_MESSAGE(part.physical.y1 >= 0 && part.physical.y2 < kPanelHeight, message);
    TEST_ASSERT_FALSE_MESSAGE(part.physical.x1 < kSplitColumn && part.physical.x2 >= kSplitColumn,
                              message);
  }

  // (c) The parts tile the area: same span across the columns' axis, consecutive along it.
  const co5300::InclusiveArea &first = plan.parts[0].logical;
  const co5300::InclusiveArea &last = plan.parts[plan.count - 1].logical;
  TEST_ASSERT_TRUE_MESSAGE(first.x1 == area.x1 && first.y1 == area.y1, message);
  TEST_ASSERT_TRUE_MESSAGE(last.x2 == area.x2 && last.y2 == area.y2, message);
  if (plan.count == 1) {
    TEST_ASSERT_TRUE_MESSAGE(first.x2 == area.x2 && first.y2 == area.y2, message);
  } else {
    const co5300::InclusiveArea &second = plan.parts[1].logical;
    if (hold.along_y) {
      TEST_ASSERT_TRUE_MESSAGE(first.x2 == area.x2 && second.x1 == area.x1, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(first.y2 + 1, second.y1, message);
    } else {
      TEST_ASSERT_TRUE_MESSAGE(first.y2 == area.y2 && second.y1 == area.y1, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(first.x2 + 1, second.x1, message);
    }
    TEST_ASSERT_TRUE_MESSAGE(first.x1 <= first.x2 && first.y1 <= first.y2, message);
    TEST_ASSERT_TRUE_MESSAGE(second.x1 <= second.x2 && second.y1 <= second.y2, message);
  }
}

// Every [lo, hi] span along the columns' axis (edges, single pixels, straddling and not), full
// and one-pixel-wide across it, in all four holds.
static void test_plan_windows_match_lvgl_rotation_split_and_tile(void) {
  for (const Hold &hold : kHolds) {
    lv_display_t *display = lv_display_create(kPanelWidth, kPanelHeight);
    lv_display_set_rotation(display, hold.lvgl);
    const int32_t logical_w = hold.along_y ? kPanelHeight : kPanelWidth;
    const int32_t logical_h = hold.along_y ? kPanelWidth : kPanelHeight;
    const int32_t along = hold.along_y ? logical_h : logical_w;
    const int32_t across = hold.along_y ? logical_w : logical_h;
    for (int32_t lo = 0; lo < along; ++lo) {
      for (int32_t hi = lo; hi < along; ++hi) {
        const int32_t across_spans[3][2] = {{0, across - 1}, {7, 7}, {across - 2, across - 1}};
        for (const auto &span : across_spans) {
          check_plan(hold, display,
                     hold.along_y ? co5300::InclusiveArea{span[0], lo, span[1], hi}
                                  : co5300::InclusiveArea{lo, span[0], hi, span[1]});
        }
      }
    }
    lv_display_delete(display);
  }
}

// Hand-checked split points for the 280 px panel (236 forward, 44 reversed), including a part
// one pixel wide.
static void test_plan_windows_split_points_and_one_pixel_parts(void) {
  const co5300::WindowPlan portrait =
      co5300::plan_windows(WaveshareRP2350AMOLED164Rotation::Portrait, {0, 10, 279, 57},
                           kPanelWidth, kPanelHeight, kSplitColumn);
  TEST_ASSERT_EQUAL_INT(2, portrait.count);
  TEST_ASSERT_EQUAL_INT32(235, portrait.parts[0].physical.x2);
  TEST_ASSERT_EQUAL_INT32(236, portrait.parts[1].physical.x1);

  const co5300::WindowPlan thin =
      co5300::plan_windows(WaveshareRP2350AMOLED164Rotation::Portrait, {235, 0, 236, 1},
                           kPanelWidth, kPanelHeight, kSplitColumn);
  TEST_ASSERT_EQUAL_INT(2, thin.count);
  TEST_ASSERT_EQUAL_INT32(235, thin.parts[0].physical.x1);
  TEST_ASSERT_EQUAL_INT32(235, thin.parts[0].physical.x2);
  TEST_ASSERT_EQUAL_INT32(236, thin.parts[1].physical.x1);
  TEST_ASSERT_EQUAL_INT32(236, thin.parts[1].physical.x2);

  // Landscape flipped: logical y runs backwards onto the panel's columns.
  const co5300::WindowPlan flipped =
      co5300::plan_windows(WaveshareRP2350AMOLED164Rotation::LandscapeFlipped, {0, 26, 455, 85},
                           kPanelWidth, kPanelHeight, kSplitColumn);
  TEST_ASSERT_EQUAL_INT(2, flipped.count);
  TEST_ASSERT_EQUAL_INT32(26, flipped.parts[0].logical.y1);
  TEST_ASSERT_EQUAL_INT32(43, flipped.parts[0].logical.y2);
  TEST_ASSERT_EQUAL_INT32(44, flipped.parts[1].logical.y1);
  TEST_ASSERT_EQUAL_INT32(85, flipped.parts[1].logical.y2);
}

int main(void) {
  lv_init();
  UNITY_BEGIN();
  RUN_TEST(test_packed_command_bytes_match_reference_waveform_for_all_values);
  RUN_TEST(test_command_byte_is_msb_first_on_dio0_only);
  RUN_TEST(test_16bit_pixel_write_goes_out_big_endian);
  RUN_TEST(test_old_8bit_path_sent_memory_byte_order);
  RUN_TEST(test_column_split_forward_mapping);
  RUN_TEST(test_column_split_reversed_mapping);
  RUN_TEST(test_column_split_parts_never_straddle);
  RUN_TEST(test_plan_windows_match_lvgl_rotation_split_and_tile);
  RUN_TEST(test_plan_windows_split_points_and_one_pixel_parts);
  return UNITY_END();
}
