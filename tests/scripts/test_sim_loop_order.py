#!/usr/bin/env python3
"""The order-critical main-loop slice exists in exactly one place.

The firmware loop (src/main.cpp) and the behavior sim (tests/behavior/sim_board.cpp) both drive
the same shared slice, app_loop_ui_step() in src/app_loop_ui.cpp: the page loader and camera
polls, the board gesture into the gesture router, the System menu, the diagnostics exit, the page
manager, the display-power feed and LVGL rendering. This test reads that one call sequence and
fails when it drops, adds or reorders a step, and fails when the sim's loop_iteration() stops
going through the shared function — the sim must never hand-copy the list again.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

# The per-iteration steps of the shared slice, in order. The firmware loop's other steps (USB,
# lwIP, the NT4 transport, the client polls, profiling) stay in src/main.cpp and are not listed.
STEPS = (
    "page_loader_poll",
    "camera_pages_poll",
    "bootsel_trigger_poll",
    "accent_color_feed_poll",
    "render_orientation_feed_poll",
    "canary_board_poll",
    "gesture_router_dispatch",
    "systemcore_control_poll",
    "log_triggers_poll",
    "log_fetch_poll",
    "system_menu_poll",
    "diagnostics_exit_poll",
    "usb_netif_poll_rotation",
    "page_manager_poll",
    "robot_contact_poll",
    "display_power_feed_poll",
    "lv_timer_handler",
)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def call_order(text: str) -> list:
    text = strip_comments(text)
    pattern = re.compile(r"\b(" + "|".join(STEPS) + r")\s*\(")
    return [m.group(1) for m in pattern.finditer(text)]


def function_body(text: str, signature: str) -> str:
    start = text.index(signature)
    brace = text.index("{", start)
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace : i + 1]
    raise AssertionError(f"unbalanced braces after {signature}")


class SimLoopOrderTest(unittest.TestCase):
    def test_sim_polls_in_the_firmware_order(self):
        shared = (REPO_ROOT / "src" / "app_loop_ui.cpp").read_text(encoding="utf-8")
        sim = (REPO_ROOT / "tests" / "behavior" / "sim_board.cpp").read_text(encoding="utf-8")
        # The order lives once, in the shared slice.
        order = call_order(function_body(shared, "uint32_t app_loop_ui_step("))
        self.assertEqual(tuple(order), STEPS, "STEPS is out of date with src/app_loop_ui.cpp")
        # The sim drives it instead of repeating it.
        loop_body = function_body(sim, "static void loop_iteration(")
        self.assertRegex(
            strip_comments(loop_body),
            r"\bapp_loop_ui_step\s*\(",
            "sim_board.cpp loop_iteration() must call app_loop_ui_step()",
        )
        self.assertEqual(
            call_order(loop_body),
            [],
            "sim_board.cpp loop_iteration() hand-copies steps; the order is single-sourced in src/app_loop_ui.cpp",
        )


if __name__ == "__main__":
    unittest.main()
