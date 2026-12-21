#!/usr/bin/env python3
"""Tests for scripts/memory-map.py: the linker-map parser, the grouping rules and the snapshot compare."""

import importlib.util
import json
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("memory_map", REPO_ROOT / "scripts" / "memory-map.py")
assert SPEC is not None and SPEC.loader is not None
mm = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(mm)

# A trimmed linker map: one-line and name-alone input sections, a *fill* line, a flash section
# (must be ignored), a discarded section at address 0 (must be ignored) and a library member.
SAMPLE_MAP = """\
Discarded input sections

 .text.unused   0x0000000000000000       0x40 CMakeFiles/canary.dir/src/unused.c.obj

Linker script and memory map

.text           0x0000000010000000    0x1000
 .text.flash_fn
                0x0000000010000100       0x80 CMakeFiles/canary.dir/src/flash_only.c.obj

.data           0x0000000020000000     0x4000 load address 0x0000000010004000
 .text.hot      0x0000000020000000      0x100 CMakeFiles/canary.dir/src/page_manager.cpp.obj
 .text.blend    0x0000000020000100      0x200 C:/x/build/_deps/liblvgl.a(lv_draw_sw_blend.c.obj)
 .data.counter  0x0000000020000300        0x8 CMakeFiles/canary.dir/src/network/usb_netif.cpp.obj
 *fill*         0x0000000020000308        0x4

.bss            0x0000000020001000     0x9000
 .bss.s_topics
                0x0000000020001000    0x1000 CMakeFiles/canary.dir/src/nt4/nt4_topics.c.obj
 .bss.s_display
                0x0000000020002000     0x800 CMakeFiles/canary.dir/src/board/board_amoled164.cpp.obj
 .bss.work_mem
                0x0000000020002800     0x400 C:/x/build/_deps/liblvgl.a(lv_mem_core_builtin.c.obj)
 COMMON         0x0000000020002c00      0x20 CMakeFiles/canary.dir/src/mystery.c.obj
 .bss.s_jpeg    0x0000000020002c20      0x100 CMakeFiles/canary.dir/src/camera/camera_jpeg.c.obj
 .text.jpeg_fn  0x0000000020002d20       0x80 CMakeFiles/canary.dir/src/camera/camera_jpeg.c.obj
"""


class ParseMapTests(unittest.TestCase):
    def setUp(self):
        self.sections = mm.parse_map(SAMPLE_MAP)

    def test_only_main_sram_input_sections_are_kept(self):
        names = [s.name for s in self.sections]
        self.assertNotIn(".text.flash_fn", names)  # flash address
        self.assertNotIn(".text.unused", names)  # discarded, address 0
        self.assertTrue(all(mm.RAM_ORIGIN <= s.address < mm.RAM_END for s in self.sections))

    def test_one_line_and_name_alone_forms_both_parse(self):
        by_name = {s.name: s for s in self.sections}
        self.assertEqual(by_name[".text.hot"].size, 0x100)  # one line
        self.assertEqual(by_name[".bss.s_topics"].size, 0x1000)  # name alone, data on the next line
        self.assertEqual(by_name[".bss.s_topics"].obj, "nt4_topics.c.obj")

    def test_library_members_and_paths_get_short_labels(self):
        self.assertEqual(
            mm.object_label("C:/x/build/_deps/liblvgl.a(lv_draw_sw_blend.c.obj)"), "liblvgl.a:lv_draw_sw_blend.c.obj"
        )
        self.assertEqual(mm.object_label("CMakeFiles/canary.dir/src/a/b.c.obj"), "b.c.obj")
        self.assertEqual(mm.object_label("crt0.S.obj"), "crt0.S.obj")

    def test_fill_lines_are_padding(self):
        fills = [s for s in self.sections if s.name == "*fill*"]
        self.assertEqual(len(fills), 1)
        self.assertEqual(mm.kind_of("*fill*"), "padding")

    def test_kinds(self):
        self.assertEqual(mm.kind_of(".text.foo"), "code")
        self.assertEqual(mm.kind_of(".time_critical.bar"), "code")
        self.assertEqual(mm.kind_of(".bss.s_x"), "bss")
        self.assertEqual(mm.kind_of("COMMON"), "bss")
        self.assertEqual(mm.kind_of(".data.y"), "data")
        self.assertEqual(mm.kind_of(".weird"), "other")


class GroupRuleTests(unittest.TestCase):
    def test_statics_roll_up_to_their_named_groups(self):
        self.assertEqual(mm.group_of("board_amoled164.cpp.obj", "bss"), "Display buffers (render + rotate + blit)")
        self.assertEqual(mm.group_of("nt4_topics.c.obj", "bss"), "NT4 (topic table, string pool, client)")
        self.assertEqual(mm.group_of("networktables_ws.c.obj", "bss"), "NT4 (topic table, string pool, client)")
        self.assertEqual(mm.group_of("liblvgl.a:lv_mem_core_builtin.c.obj", "bss"), "LVGL memory pool")
        self.assertEqual(mm.group_of("camera_jpeg.c.obj", "bss"), "JPEG decoder state")
        self.assertEqual(mm.group_of("memp.c.obj", "bss"), "USB + lwIP networking")
        self.assertEqual(mm.group_of("usb_netif.cpp.obj", "bss"), "USB + lwIP networking")
        self.assertEqual(mm.group_of("main.cpp.obj", "bss"), "USB + lwIP networking")
        self.assertEqual(mm.group_of("debug_log_udp.cpp.obj", "bss"), "USB + lwIP networking")
        self.assertEqual(mm.group_of("alerts_table.c.obj", "bss"), "Alerts")
        self.assertEqual(mm.group_of("custom_pages.cpp.obj", "bss"), "Custom + camera pages")

    def test_code_rolls_up_by_owner_not_by_file_name(self):
        self.assertEqual(mm.group_of("liblvgl.a:lv_refr.c.obj", "code"), "Code in SRAM: LVGL")
        self.assertEqual(mm.group_of("camera_jpeg.c.obj", "code"), "Code in SRAM: JPEG decoder")
        self.assertEqual(mm.group_of("libg.a:libc_a-mallocr.o", "code"), "Code in SRAM: libc / libgcc")
        self.assertEqual(mm.group_of("page_manager.cpp.obj", "code"), "Code in SRAM: firmware, USB, lwIP, SDK")

    def test_a_widget_named_nt4_is_not_the_nt4_core(self):
        self.assertEqual(mm.group_of("nt4_swerve_chassis.cpp.obj", "bss"), mm.OTHER_GROUP)

    def test_unknown_statics_and_padding(self):
        self.assertEqual(mm.group_of("mystery.c.obj", "bss"), mm.OTHER_GROUP)
        self.assertEqual(mm.group_of("*fill*", "padding"), mm.PADDING_GROUP)


class ReportAndCompareTests(unittest.TestCase):
    def setUp(self):
        self.report = mm.build_report(mm.parse_map(SAMPLE_MAP))

    def test_totals_add_up(self):
        self.assertEqual(self.report["total"], sum(self.report["kinds"].values()))
        self.assertEqual(self.report["total"], sum(self.report["groups"].values()))
        self.assertEqual(self.report["total"], sum(o["total"] for o in self.report["objects"].values()))
        self.assertEqual(self.report["kinds"]["padding"], 4)

    def test_an_object_keeps_its_kind_split(self):
        jpeg = self.report["objects"]["camera_jpeg.c.obj"]
        self.assertEqual(jpeg["kinds"], {"bss": 0x100, "code": 0x80})
        self.assertEqual(jpeg["total"], 0x180)

    def test_compare_sorts_by_largest_change_and_handles_missing_keys(self):
        rows = mm.compare_counters({"a": 100, "b": 50, "gone": 10}, {"a": 40, "b": 50, "new": 70})
        self.assertEqual(rows[0][0], "new")  # +70 is the largest absolute change
        self.assertEqual({r[0]: r[3] for r in rows}, {"a": -60, "b": 0, "gone": -10, "new": 70})
        self.assertEqual(rows[1][0], "a")

    def test_snapshot_is_json_and_keeps_only_the_largest_objects(self):
        snapshot = mm.make_snapshot("canary", self.report, 1596, 522000, [("s_topics", 4096, 0x20001000)], 2)
        round_tripped = json.loads(json.dumps(snapshot))
        self.assertEqual(round_tripped["headroom"], 1596)
        self.assertEqual(round_tripped["version"], mm.SNAPSHOT_VERSION)
        self.assertEqual(len(round_tripped["objects"]), 2)
        self.assertEqual(round_tripped["symbols"], {"s_topics": 4096})
        self.assertEqual(max(round_tripped["objects"].values()), 0x1000)


if __name__ == "__main__":
    unittest.main()
