#!/usr/bin/env python3
"""Compositor: turns promo_render's raw panel frames into the finished video frames.

promo_render gives the bare 456x280 panel picture, one frame per output frame. This adds everything a
screen recording tool would (OpenScreen / Recordly style) but driven by a text storyboard instead of
hand-made in an editor, so the result is reproducible:

  * the device (shadow, bezel, rounded glass) on a clean background
  * a virtual camera: smooth, eased pushes / pans / pulls, defined by keyframes in screen coordinates
  * spotlight callouts that dim everything except one UI element and outline it
  * the finger: a touch dot for every tap and swipe the scenario performed (read from events.json)
  * captions and title cards, faded in and out

Everything is a pure function of time, so any frame can be rendered alone (`still`), and a full render
fans out over all CPU cores. Storyboard format: tools/promo/README.md and tools/promo/storyboard.yaml.

    python tools/promo/compose.py still  <storyboard> <frames.rgb> <events.json> <t_seconds> <out.png>
    python tools/promo/compose.py video  <storyboard> <frames.rgb> <events.json> <out.mp4> [--preset final|draft]
"""

import argparse
import json
import math
import multiprocessing as mp
import re
import subprocess
import sys
from pathlib import Path

import numpy as np
import yaml
import atexit
from clip_scene import ClipScene
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = Path(__file__).resolve().parent
# Browser recordings for `clip` scenes (tools/promo/web/record.mjs, made by promo.py).
CLIPS = HERE.parents[1] / "build" / "promo" / "clips"
PANEL_W, PANEL_H = (
    456,
    280,
)  # the AMOLED164's logical landscape size (portrait runs are swapped by the frames' own size)

# ---- small math --------------------------------------------------------------------------------


def smooth(x):
    """Smootherstep: zero velocity AND acceleration at both ends -- the 'deliberate' camera feel."""
    x = min(max(x, 0.0), 1.0)
    return x * x * x * (x * (x * 6 - 15) + 10)


def ease_out(x):
    x = min(max(x, 0.0), 1.0)
    return 1 - (1 - x) ** 3


EASES = {"smooth": smooth, "out": ease_out, "linear": lambda x: min(max(x, 0.0), 1.0)}


def lerp(a, b, k):
    return a + (b - a) * k


def window(t, start, dur, fade_in, fade_out):
    """0..1 envelope: fades in over fade_in from start, holds, fades out over fade_out ending at start+dur."""
    if t < start or t > start + dur:
        return 0.0
    a = smooth((t - start) / fade_in) if fade_in > 0 else 1.0
    b = smooth((start + dur - t) / fade_out) if fade_out > 0 else 1.0
    return min(a, b)


# ---- storyboard ----------------------------------------------------------------------------------


class Board:
    """A storyboard with every time resolved to seconds and every region to a rectangle."""

    def __init__(self, path, events_path):
        self.path = Path(path)
        raw = yaml.safe_load(self.path.read_text(encoding="utf-8"))
        meta = json.loads(Path(events_path).read_text())
        self.meta = meta
        self.events = meta["events"]
        self.marks = {}
        for e in self.events:
            if e["type"] == "mark":
                self.marks.setdefault(e["name"], e["t"] / 1000.0)
        self.raw = raw
        self.regions = {k: tuple(v) for k, v in (raw.get("regions") or {}).items()}
        self.accent = tuple(raw.get("accent", (255, 239, 0)))
        dev = raw.get("device", {})
        self.screen_fraction = dev.get("screen_fraction", 0.62)
        self.y_bias = dev.get("y_bias", -0.03)
        self.panel_w = meta["width"]
        self.panel_h = meta["height"]
        self.bezel = dev.get("bezel", 18)
        self.corner = dev.get("corner", 26)
        self.touch = raw.get("touch", {}).get("show", True)
        self.camera_keys = self._camera_keys(raw.get("camera", {}))
        self.rotations = sorted((self._timed(c) for c in raw.get("orientation", [])), key=lambda c: c["t0"])
        self.callouts = [self._callout(c) for c in raw.get("callouts", [])]
        self.captions = [self._timed(c) for c in raw.get("captions", [])]
        self.cards = [self._timed(c) for c in raw.get("cards", [])]
        self.scenes = [self._timed(c) for c in raw.get("scenes", [])]
        self.duration = raw.get("duration") and self.time(raw["duration"]) or meta["duration_ms"] / 1000.0

    # time: 12.5 | "mark_name" | "mark_name+0.4" | "mark_name-1"
    def time(self, value):
        if isinstance(value, (int, float)):
            return float(value)
        m = re.fullmatch(r"\s*([A-Za-z_]\w*)\s*([+-]\s*\d+(?:\.\d+)?)?\s*", str(value))
        if not m:
            return float(value)
        name, off = m.group(1), m.group(2)
        if name not in self.marks:
            raise SystemExit(f"storyboard: unknown mark '{name}' (marks in the scenario: {sorted(self.marks)})")
        return self.marks[name] + (float(off.replace(" ", "")) if off else 0.0)

    def rect(self, value):
        if isinstance(value, str):
            if value not in self.regions:
                raise SystemExit(f"storyboard: unknown region '{value}' (regions: {sorted(self.regions)})")
            return self.regions[value]
        return tuple(value)

    def _timed(self, c):
        c = dict(c)
        c["t0"] = self.time(c["at"])
        c["dur"] = float(c.get("dur", 3.0))
        return c

    def _callout(self, c):
        c = self._timed(c)
        c["rect"] = self.rect(c["rect"])
        return c

    def zoom_to_fit(self, rect, fill):
        x, y, w, h = rect
        base = self.base_scale()
        s = min(fill * self.out_w / w, (fill * 0.8) * self.out_h / h)
        return s / base

    out_w = 1920
    out_h = 1080

    def base_scale(self):
        return self.out_w * self.screen_fraction / (self.panel_w + 2 * self.bezel)

    def _camera_keys(self, cam):
        start = cam.get("start", {})
        self._start = {
            "zoom": start.get("zoom", 1.0),
            "focus": tuple(start.get("focus", (self.panel_w / 2, self.panel_h / 2))),
        }
        return cam.get("keys", [])

    def resolve_camera(self, out_w, out_h):
        """Keys -> list of (t0, dur, ease, zoom, focus). Needs the output size for `fit`."""
        self.out_w, self.out_h = out_w, out_h
        keys = []
        for k in self._camera_keys(self.raw.get("camera", {})):
            focus = k.get("focus")
            zoom = k.get("zoom")
            if "fit" in k:
                r = self.rect(k["fit"])
                focus = focus or (r[0] + r[2] / 2, r[1] + r[3] / 2)
                zoom = self.zoom_to_fit(r, k.get("fill", 0.8))
            elif isinstance(focus, str):
                r = self.rect(focus)
                focus = (r[0] + r[2] / 2, r[1] + r[3] / 2)
            if zoom is None:
                zoom = keys[-1][3] if keys else self._start["zoom"]
            if focus is None:
                focus = keys[-1][4] if keys else self._start["focus"]
            keys.append(
                (
                    self.time(k["at"]),
                    float(k.get("dur", 1.2)),
                    EASES[k.get("ease", "smooth")],
                    float(zoom),
                    tuple(focus),
                )
            )
        for prev, cur in zip(keys, keys[1:]):
            if cur[0] < prev[0] + prev[1] - 1e-6:
                print(
                    f"storyboard warning: camera key at {cur[0]:.2f}s starts before the previous move ends "
                    f"({prev[0] + prev[1]:.2f}s): the camera will jump",
                    file=sys.stderr,
                )
        self.keys = keys
        return keys

    def camera_at(self, t):
        zoom, focus = self._start["zoom"], self._start["focus"]
        for t0, dur, ease, z, f in self.keys:
            if t <= t0:
                break
            k = ease((t - t0) / dur) if dur > 0 else 1.0
            zoom = math.exp(lerp(math.log(zoom), math.log(z), k))  # geometric: a zoom feels even
            focus = (lerp(focus[0], f[0], k), lerp(focus[1], f[1], k))
            if t < t0 + dur:
                break
        return zoom, focus


# ---- drawing helpers -------------------------------------------------------------------------


def sdf_round_rect(xs, ys, cx, cy, hw, hh, r):
    qx = np.abs(xs - cx) - (hw - r)
    qy = np.abs(ys - cy) - (hh - r)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - r


def region(canvas_w, canvas_h, x0, y0, x1, y1, pad=2):
    cx0, cy0 = max(0, int(math.floor(x0)) - pad), max(0, int(math.floor(y0)) - pad)
    cx1, cy1 = min(canvas_w, int(math.ceil(x1)) + pad), min(canvas_h, int(math.ceil(y1)) + pad)
    if cx1 <= cx0 or cy1 <= cy0:
        return None
    return cx0, cy0, cx1, cy1


def rr_alpha(canvas_w, canvas_h, x0, y0, x1, y1, r):
    """Antialiased rounded-rect coverage over the part of the canvas it touches: (alpha float32, (cx0, cy0)) or None."""
    reg = region(canvas_w, canvas_h, x0, y0, x1, y1)
    if reg is None:
        return None
    cx0, cy0, cx1, cy1 = reg
    xs = (np.arange(cx0, cx1, dtype=np.float32) + 0.5)[None, :]
    ys = (np.arange(cy0, cy1, dtype=np.float32) + 0.5)[:, None]
    # Fully inside the straight part: solid, no distance maths (the zoomed-in case).
    if cx0 >= x0 + r and cx1 <= x1 - r and cy0 >= y0 + r and cy1 <= y1 - r:
        return np.ones((cy1 - cy0, cx1 - cx0), np.float32), (cx0, cy0)
    d = sdf_round_rect(xs, ys, (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, r)
    return np.clip(0.5 - d, 0, 1).astype(np.float32), (cx0, cy0)


def blend_color(canvas, alpha, origin, color, opacity=1.0):
    """canvas (HxWx3 uint8) <- color where alpha, in place."""
    cx0, cy0 = origin
    h, w = alpha.shape
    view = canvas[cy0 : cy0 + h, cx0 : cx0 + w].astype(np.float32)
    a = (alpha * opacity)[:, :, None]
    view += (np.array(color, np.float32) - view) * a
    canvas[cy0 : cy0 + h, cx0 : cx0 + w] = view.astype(np.uint8)


class Fonts:
    def __init__(self):
        self.cache = {}

    def get(self, size, bold=False):
        key = (size, bold)
        if key not in self.cache:
            name = "Montserrat-Bold.ttf" if bold else "Montserrat-Medium.ttf"
            self.cache[key] = ImageFont.truetype(str(HERE / "assets" / "fonts" / name), size)
        return self.cache[key]


# ---- the renderer --------------------------------------------------------------------------------


class Composer:
    def __init__(self, board, frames_path, out_w, out_h, fps, portrait=None):
        self.b = board
        self.out_w, self.out_h, self.fps = out_w, out_h, fps
        board.resolve_camera(out_w, out_h)
        pw, ph = board.panel_w, board.panel_h
        size = Path(frames_path).stat().st_size
        self.frames = np.memmap(frames_path, dtype=np.uint8, mode="r", shape=(size // (pw * ph * 3), ph, pw, 3))
        # Portrait render of the same scenario (only the window the orientation scene needs), if any.
        self.pframes = None
        self.p_first = 0
        if portrait:
            pf, pe = portrait
            pm = json.loads(Path(pe).read_text())
            self.p_first = pm.get("first_frame", 0)
            n = Path(pf).stat().st_size // (pm["width"] * pm["height"] * 3)
            self.pframes = np.memmap(pf, dtype=np.uint8, mode="r", shape=(n, pm["height"], pm["width"], 3))
        self.fonts = Fonts()
        self.bg = self._background()
        self.acc = board.accent
        # Gestures from the scenario, for the finger overlay.
        self.gestures = [e for e in board.events if e["type"] in ("swipe", "tap", "hold")]
        self.unit = out_w / 1920.0  # UI sizes below are written for 1080p

    # -- background --
    def _background(self):
        w, h = self.out_w, self.out_h
        y = np.linspace(0, 1, h, dtype=np.float32)[:, None]
        base = np.array([16, 18, 23], np.float32) * (1 - y[..., None]) + np.array([5, 6, 8], np.float32) * y[..., None]
        base = np.broadcast_to(base, (h, w, 3)).copy()
        xs = (np.arange(w, dtype=np.float32) - w / 2) / (w * 0.5)
        ys = (np.arange(h, dtype=np.float32) - h * 0.46) / (h * 0.5)
        r2 = xs[None, :] ** 2 + ys[:, None] ** 2
        glow = np.exp(-r2 * 2.2)[:, :, None] * 0.07
        base += (np.array(self.b.accent, np.float32) - base) * glow
        # Vignette.
        base *= (1.0 - 0.28 * np.clip(r2 / 2.0, 0, 1))[:, :, None]
        return np.clip(base, 0, 255).astype(np.uint8)

    # -- mapping --
    # A portrait device is taller than it is wide: scale it so it keeps the same breathing room on screen.
    def portrait_scale(self):
        b = self.b
        return min(1.0, 0.60 * self.out_h / ((b.panel_w + 2 * b.bezel) * b.base_scale()))

    def orient(self, t):
        """(mode, rot): mode 'landscape'|'portrait' at rest; during a turn rot = dict(p, to) and mode is the start."""
        mode = "landscape"
        for r in self.b.rotations:
            if t >= r["t0"] + r["dur"]:
                mode = r["to"]
            elif t >= r["t0"]:
                return mode, {"p": smooth((t - r["t0"]) / r["dur"]), "to": r["to"]}
            else:
                break
        return mode, None

    def geometry(self, t, mode="landscape"):
        zoom, (fx, fy) = self.b.camera_at(t)
        s = self.b.base_scale() * zoom
        if mode == "portrait":
            s *= self.portrait_scale()
            fx, fy = self.b.panel_h / 2, self.b.panel_w / 2  # portrait panel: 280 wide, 456 tall
        x0 = self.out_w / 2 - fx * s
        y0 = self.out_h / 2 - fy * s + self.b.y_bias * self.out_h
        return s, x0, y0

    def frame_index(self, t):
        return min(int(round(t * self.fps)), len(self.frames) - 1)

    # -- the frame --
    def render(self, t):
        b = self.b
        mode, rot = self.orient(t)
        canvas = self.bg.copy()

        dev_alpha = 1.0
        for c in b.cards:
            if c.get("hide_device", True):
                dev_alpha = min(
                    dev_alpha,
                    1 - window(t, c["t0"], c["dur"], c.get("device_fade_in", c.get("fade", 0.7)), c.get("fade", 0.7)),
                )
        for c in b.scenes:  # the device never fades back in at the end of a scene (the next card follows it)
            dev_alpha = min(dev_alpha, 1 - window(t, c["t0"], c.get("device_dur", c["dur"]), c.get("fade", 0.7), 0))
        if dev_alpha > 0.002:
            if rot:
                self._device_turning(canvas, t, mode, rot, dev_alpha)
            elif mode == "portrait" and self.pframes is not None:
                s, x0, y0 = self.geometry(t, "portrait")
                self._device(canvas, s, x0, y0, dev_alpha, self._portrait_frame(t), full=False)
            else:
                s, x0, y0 = self.geometry(t)
                self._device(
                    canvas, s, x0, y0, dev_alpha, self._spotlight(np.asarray(self.frames[self.frame_index(t)]), t), t=t
                )
        self._scenes(canvas, t)
        self._cards(canvas, t)
        self._captions(canvas, t)
        return canvas

    def _portrait_frame(self, t):
        i = int(round(t * self.fps)) - self.p_first
        return np.asarray(self.pframes[min(max(i, 0), len(self.pframes) - 1)])

    def _device(self, canvas, s, x0, y0, alpha, frame, t=0.0, full=True, shadow=True):
        """The device: shadow, bezel, glass showing `frame` (a panel picture of any shape). `full` adds the
        callouts and fingers, which are written in landscape panel coordinates."""
        b = self.b
        H, W = canvas.shape[:2]
        ph, pw = frame.shape[:2]
        m = b.bezel * s
        sx0, sy0, sx1, sy1 = x0, y0, x0 + pw * s, y0 + ph * s
        bx0, by0, bx1, by1 = sx0 - m, sy0 - m, sx1 + m, sy1 + m
        # Entrance: the device eases in from slightly smaller with the card dissolve.
        # Shadow.
        sigma = m * 2.2
        reg = (
            region(W, H, bx0 - sigma * 2, by0 - sigma * 2 + m * 1.4, bx1 + sigma * 2, by1 + sigma * 2 + m * 1.4)
            if shadow
            else None
        )
        if reg:
            gx0, gy0, gx1, gy1 = reg
            xs = (np.arange(gx0, gx1, dtype=np.float32) + 0.5)[None, :]
            ys = (np.arange(gy0, gy1, dtype=np.float32) + 0.5)[:, None]
            d = sdf_round_rect(
                xs,
                ys,
                (bx0 + bx1) / 2,
                (by0 + by1) / 2 + m * 1.4,
                (bx1 - bx0) / 2,
                (by1 - by0) / 2,
                (b.corner + b.bezel) * s,
            )
            falloff = np.where(d <= 0, 1.0, np.exp(-((np.maximum(d, 0) / sigma) ** 2))).astype(np.float32)
            blend_color(canvas, falloff, (gx0, gy0), (0, 0, 0), 0.6 * alpha)
        # Bezel rim, then body.
        r_out = (b.corner + b.bezel) * s * 0.95
        rim = rr_alpha(W, H, bx0, by0, bx1, by1, r_out)
        if rim:
            blend_color(canvas, rim[0], rim[1], (58, 61, 68), alpha)
        body = rr_alpha(W, H, bx0 + 1.6 * s, by0 + 1.6 * s, bx1 - 1.6 * s, by1 - 1.6 * s, r_out - 1.6 * s)
        if body:
            blend_color(canvas, body[0], body[1], (13, 14, 16), alpha)

        # The glass: panel frame -> spotlighted -> scaled into the visible part of the screen rect.
        reg = region(W, H, sx0, sy0, sx1, sy1, pad=0)
        if reg:
            cx0, cy0, cx1, cy1 = reg
            box = (
                max((cx0 - sx0) / s, 0.0),
                max((cy0 - sy0) / s, 0.0),
                min((cx1 - sx0) / s, float(pw)),
                min((cy1 - sy0) / s, float(ph)),
            )
            img = Image.fromarray(frame).resize((cx1 - cx0, cy1 - cy0), Image.LANCZOS, box=box)
            mask = rr_alpha(W, H, sx0, sy0, sx1, sy1, b.corner * s)
            part = np.asarray(img).astype(np.float32)
            if mask:
                ma, (mx0, my0) = mask
                # mask covers the same region (pad 2 vs 0): align by slicing.
                ox, oy = cx0 - mx0, cy0 - my0
                ma = ma[oy : oy + (cy1 - cy0), ox : ox + (cx1 - cx0)][:, :, None] * alpha
                dst = canvas[cy0:cy1, cx0:cx1].astype(np.float32)
                canvas[cy0:cy1, cx0:cx1] = (dst + (part - dst) * ma).astype(np.uint8)
            self._glass(canvas, (cx0, cy0, cx1, cy1), (sx0, sy0, sx1, sy1), alpha)

        if full:
            self._callout_outlines(canvas, t, s, x0, y0, alpha)
            if b.touch:
                self._fingers(canvas, t, s, x0, y0, alpha)

    def camera_zoom(self, t):
        return self.b.camera_at(t)[0]

    def _landscape_now(self, t):
        return np.asarray(self.frames[self.frame_index(t)])

    def _device_turning(self, canvas, t, mode, rot, alpha):
        """The board being turned a quarter turn: one physical rectangle rotated, its picture swapping from the
        old layout to the new, upright one near the end of the turn (as the IMU settles and the screen re-flows)."""
        b = self.b
        to = rot["to"]
        p = rot["p"]
        if to == mode:
            return
        kp = self.portrait_scale()
        k = lerp(1.0, kp, p) if to == "portrait" else lerp(kp, 1.0, p)
        s = b.base_scale() * self.camera_zoom(t) * k
        m = b.bezel * s
        side = int(math.hypot(b.panel_w + 2 * b.bezel, b.panel_h + 2 * b.bezel) * s) + 16
        mix = smooth((p - 0.78) / 0.08)  # the old layout until ~p=0.8, then the new one fades in
        land, port = self._landscape_now(t), self._portrait_frame(t)
        old_frame, new_frame = (land, port) if to == "portrait" else (port, land)
        # Physical angle (degrees, counterclockwise): landscape pose 0 <-> portrait pose 90. The landscape-layout
        # picture is upright at 0; the portrait-layout one is the same rectangle turned 90 less.
        theta = 90.0 * p if to == "portrait" else 90.0 - 90.0 * p
        ang_land, ang_port = theta, theta - 90.0

        def sprite(frame, ang):
            fh, fw = frame.shape[:2]
            sp = np.zeros((side, side, 3), np.uint8)
            self._device(sp, s, side / 2 - fw * s / 2, side / 2 - fh * s / 2, 1.0, frame, full=False, shadow=False)
            al = rr_alpha(
                side,
                side,
                side / 2 - (fw / 2 + b.bezel) * s,
                side / 2 - (fh / 2 + b.bezel) * s,
                side / 2 + (fw / 2 + b.bezel) * s,
                side / 2 + (fh / 2 + b.bezel) * s,
                (b.corner + b.bezel) * s * 0.95,
            )
            a = np.zeros((side, side), np.float32)
            if al:
                a[al[1][1] : al[1][1] + al[0].shape[0], al[1][0] : al[1][0] + al[0].shape[1]] = al[0]
            im = Image.fromarray(sp).convert("RGBA")
            im.putalpha(Image.fromarray((a * 255).astype(np.uint8)))
            return im.rotate(ang, resample=Image.BICUBIC, expand=False)

        first = sprite(old_frame, ang_land if to == "portrait" else ang_port)
        second = sprite(new_frame, ang_port if to == "portrait" else ang_land)
        cx = int(self.out_w / 2 - side / 2)
        cy = int(self.out_h / 2 + b.y_bias * self.out_h - side / 2)
        base = Image.fromarray(canvas).convert("RGBA")
        # Soft shadow from the silhouette.
        sil = first.getchannel("A").filter(ImageFilter.GaussianBlur(max(m * 1.6, 1)))
        shadow = Image.new("RGBA", sil.size, (0, 0, 0, 0))
        shadow.putalpha(sil.point(lambda v: int(v * 0.55 * alpha)))
        base.alpha_composite(
            shadow, (max(cx, 0), max(cy + int(m * 1.4), 0)), (max(-cx, 0), max(-(cy + int(m * 1.4)), 0))
        )
        for im, a_mul in ((first, 1.0), (second, mix)):
            if a_mul <= 0.003:
                continue
            im = im.copy()
            im.putalpha(im.getchannel("A").point(lambda v, a_mul=a_mul: int(v * a_mul * alpha)))
            base.alpha_composite(im, (max(cx, 0), max(cy, 0)), (max(-cx, 0), max(-cy, 0)))
        canvas[:] = np.asarray(base.convert("RGB"))

    @staticmethod
    def _soft(a):
        return a * a * (3 - 2 * a)

    def _glass(self, canvas, reg, screen, alpha):
        """A faint diagonal sheen: enough to read as glass, light enough not to wash the UI."""
        cx0, cy0, cx1, cy1 = reg
        sx0, sy0, sx1, sy1 = screen
        ys = ((np.arange(cy0, cy1, dtype=np.float32) - sy0) / max(sy1 - sy0, 1))[:, None]
        xs = ((np.arange(cx0, cx1, dtype=np.float32) - sx0) / max(sx1 - sx0, 1))[None, :]
        d = xs * 0.6 + ys * 0.4
        sheen = np.clip(1.0 - np.abs(d - 0.22) * 5.5, 0, 1) * 0.035 * alpha
        view = canvas[cy0:cy1, cx0:cx1].astype(np.float32)
        view += (255 - view) * sheen[:, :, None]
        canvas[cy0:cy1, cx0:cx1] = view.astype(np.uint8)

    # -- spotlight (done at panel resolution: tiny and exact) --
    def _spotlight(self, frame, t):
        b = self.b
        mask = None
        for c in b.callouts:
            w = window(t, c["t0"], c["dur"], c.get("fade", 0.45), c.get("fade", 0.45))
            if w <= 0 or c.get("dim", 0.6) <= 0:
                continue
            x, y, rw, rh = c["rect"]
            pad = c.get("pad", 6)
            ys = (np.arange(b.panel_h, dtype=np.float32) + 0.5)[:, None]
            xs = (np.arange(b.panel_w, dtype=np.float32) + 0.5)[None, :]
            d = sdf_round_rect(xs, ys, x + rw / 2, y + rh / 2, rw / 2 + pad, rh / 2 + pad, c.get("radius", 10) + pad)
            inside = np.clip(0.5 - d / 4.0, 0, 1)  # ~4 px soft edge
            k = c.get("dim", 0.6) * w
            m = 1.0 - k * (1.0 - inside)  # 1 inside, (1-k) outside
            mask = m if mask is None else np.minimum(mask, m)
        if mask is None:
            return frame
        return (frame.astype(np.float32) * mask[:, :, None]).astype(np.uint8)

    def _callout_outlines(self, canvas, t, s, x0, y0, alpha):
        b = self.b
        W, H = self.out_w, self.out_h
        for c in b.callouts:
            w = window(t, c["t0"], c["dur"], c.get("fade", 0.45), c.get("fade", 0.45))
            if w <= 0 or not c.get("outline", True):
                continue
            x, y, rw, rh = c["rect"]
            pad = c.get("pad", 6)
            cx0, cy0 = x0 + (x - pad) * s, y0 + (y - pad) * s
            cx1, cy1 = x0 + (x + rw + pad) * s, y0 + (y + rh + pad) * s
            r = (c.get("radius", 10) + pad) * s
            line = max(2.5 * self.unit * min(max(s / 2.4, 0.8), 1.8), 2.0)
            reg = region(W, H, cx0 - line * 6, cy0 - line * 6, cx1 + line * 6, cy1 + line * 6)
            if not reg:
                continue
            gx0, gy0, gx1, gy1 = reg
            xs = (np.arange(gx0, gx1, dtype=np.float32) + 0.5)[None, :]
            ys = (np.arange(gy0, gy1, dtype=np.float32) + 0.5)[:, None]
            d = sdf_round_rect(xs, ys, (cx0 + cx1) / 2, (cy0 + cy1) / 2, (cx1 - cx0) / 2, (cy1 - cy0) / 2, r)
            ring = np.clip(line / 2 + 0.5 - np.abs(d), 0, 1)
            glow = np.exp(-((np.maximum(d, 0) / (line * 2.2)) ** 2)) * 0.25 * (d > -line)
            a = np.clip(ring + glow, 0, 1)
            blend_color(canvas, a, (gx0, gy0), self.acc, 0.95 * w * alpha)

    # -- fingers --
    def _fingers(self, canvas, t, s, x0, y0, alpha):
        for g in self.gestures:
            gt = g["t"] / 1000.0
            if g["type"] == "swipe":
                dur = g["dur"] / 1000.0
                t0 = gt - dur
                if not (t0 - 0.18 <= t <= gt + 0.30):
                    continue
                k = ease_out((t - t0) / dur) if dur > 0 else 1.0
                px, py = lerp(g["x0"], g["x1"], k), lerp(g["y0"], g["y1"], k)
                vis = smooth((t - (t0 - 0.18)) / 0.18) * smooth((gt + 0.30 - t) / 0.22)
                # Trail: where the finger was a moment ago.
                for i in range(7, 0, -1):
                    kk = ease_out(max((t - t0 - i * 0.012) / dur, 0.0)) if t - i * 0.012 >= t0 else 0.0
                    tx, ty = lerp(g["x0"], g["x1"], kk), lerp(g["y0"], g["y1"], kk)
                    self._dot(
                        canvas, x0 + tx * s, y0 + ty * s, 13 * s * (1 - i * 0.06), 0.10 * vis * alpha * (1 - i / 8), s
                    )
                self._dot(canvas, x0 + px * s, y0 + py * s, 15 * s, 0.55 * vis * alpha, s, ring=True)
            elif g["type"] == "hold":
                # A finger resting on the glass for dur ms: it settles, stays pressed, then lifts.
                t0, t1 = gt, gt + g["dur"] / 1000.0
                if not (t0 - 0.2 <= t <= t1 + 0.35):
                    continue
                vis = smooth((t - (t0 - 0.2)) / 0.2)
                pressed = smooth((t - t0) / 0.08) * (1 - smooth((t - t1) / 0.1))
                appr = 1 - smooth((t - (t0 - 0.2)) / 0.2)
                px, py = g["x0"] + 18 * appr, g["y0"] + 26 * appr
                fade_out = 1 - smooth((t - t1 - 0.05) / 0.3)
                self._dot(
                    canvas, x0 + px * s, y0 + py * s, (15 - 3 * pressed) * s, 0.5 * vis * fade_out * alpha, s, ring=True
                )
            else:  # tap
                t0, t1 = gt, gt + g["dur"] / 1000.0
                if not (t0 - 0.2 <= t <= t1 + 0.45):
                    continue
                vis = smooth((t - (t0 - 0.2)) / 0.2)
                pressed = smooth((t - t0) / 0.06) * (1 - smooth((t - t1) / 0.08))
                # Approach: the finger drifts in from below-right and settles.
                appr = 1 - smooth((t - (t0 - 0.2)) / 0.2)
                px, py = g["x0"] + 18 * appr, g["y0"] + 26 * appr
                fade_out = 1 - smooth((t - t1 - 0.15) / 0.3)
                self._dot(
                    canvas, x0 + px * s, y0 + py * s, (15 - 3 * pressed) * s, 0.5 * vis * fade_out * alpha, s, ring=True
                )
                if t >= t0:  # ripple
                    kr = (t - t0) / 0.45
                    if kr <= 1:
                        self._dot(
                            canvas,
                            x0 + g["x0"] * s,
                            y0 + g["y0"] * s,
                            (15 + 28 * ease_out(kr)) * s,
                            0.45 * (1 - kr) * alpha,
                            s,
                            ring_only=True,
                        )

    def _dot(self, canvas, cx, cy, r, opacity, s, ring=False, ring_only=False):
        if opacity <= 0.003 or r <= 1:
            return
        W, H = self.out_w, self.out_h
        reg = region(W, H, cx - r - 4, cy - r - 4, cx + r + 4, cy + r + 4)
        if not reg:
            return
        gx0, gy0, gx1, gy1 = reg
        xs = (np.arange(gx0, gx1, dtype=np.float32) + 0.5)[None, :]
        ys = (np.arange(gy0, gy1, dtype=np.float32) + 0.5)[:, None]
        d = np.hypot(xs - cx, ys - cy) - r
        if ring_only:
            a = np.clip(1.6 * self.unit + 0.5 - np.abs(d), 0, 1)
        else:
            a = np.clip(0.5 - d, 0, 1) * 0.55
            if ring:
                a = np.maximum(a, np.clip(1.5 * self.unit * max(s / 2.4, 0.8) + 0.5 - np.abs(d), 0, 1) * 0.9)
        blend_color(canvas, a, (gx0, gy0), (245, 247, 250), opacity)

    # -- text layers --
    def _text_layer(self, canvas, lines, anchor, alpha, slide):
        """lines: [(text, size, bold, color, opacity)] stacked; anchor: (x, y, halign). Drawn with PIL on a patch."""
        if alpha <= 0.003:
            return
        ax, ay, halign = anchor
        u = self.unit
        fonts = [self.fonts.get(max(8, int(sz * u)), bold) for _, sz, bold, _, _ in lines]
        heights = [int(sz * u * 1.35) for _, sz, _, _, _ in lines]
        widths = [int(f.getlength(txt)) for f, (txt, *_rest) in zip(fonts, lines)]
        total_h = sum(heights)
        pad = int(24 * u)
        w = max(widths) + 2 * pad
        h = total_h + 2 * pad
        patch = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(patch)
        y = pad
        for f, (txt, sz, bold, color, op), hh, ww in zip(fonts, lines, heights, widths):
            x = pad if halign == "left" else (w - ww) // 2 if halign == "center" else w - pad - ww
            d.text((x, y), txt, font=f, fill=(*color, int(255 * op)))
            y += hh
        px = int(ax - (pad if halign == "left" else w / 2 if halign == "center" else w - pad))
        py = int(ay - h + slide * u)
        reg = region(self.out_w, self.out_h, px, py, px + w, py + h, pad=0)
        if not reg:
            return
        x0, y0, x1, y1 = reg
        crop = patch.crop((x0 - px, y0 - py, x1 - px, y1 - py))
        a = np.asarray(crop).astype(np.float32)
        al = (a[:, :, 3:4] / 255.0) * alpha
        view = canvas[y0:y1, x0:x1].astype(np.float32)
        view += (a[:, :, :3] - view) * al
        canvas[y0:y1, x0:x1] = view.astype(np.uint8)

    def _captions(self, canvas, t):
        W, H = self.out_w, self.out_h
        u = self.unit
        # A soft dark band under the lower-third keeps a caption legible when a zoom puts the screen behind it.
        band = max(
            (
                window(t, c["t0"], c["dur"], c.get("fade", 0.5), c.get("fade", 0.5))
                for c in self.b.captions
                if c.get("pos", "bottom-left").startswith("bottom")
            ),
            default=0.0,
        )
        if band > 0.003:
            bh = int(300 * u)
            ramp = (np.linspace(0, 1, bh, dtype=np.float32) ** 1.6)[:, None, None] * 0.78 * band
            view = canvas[H - bh : H].astype(np.float32)
            canvas[H - bh : H] = (view * (1 - ramp)).astype(np.uint8)
        for c in self.b.captions:
            fin, fout = c.get("fade", 0.5), c.get("fade", 0.5)
            w = window(t, c["t0"], c["dur"], fin, fout)
            if w <= 0:
                continue
            slide = (1 - smooth((t - c["t0"]) / fin)) * 18 if fin > 0 else 0
            pos = c.get("pos", "bottom-left")
            margin = int(110 * u)
            lines = [(c["text"], c.get("size", 54), True, (244, 246, 248), 1.0)]
            for sub in [c["sub"]] if isinstance(c.get("sub"), str) else c.get("sub") or []:
                lines.append((sub, c.get("sub_size", 28), False, (168, 176, 186), 1.0))
            if pos == "bottom-left":
                anchor = (margin, H - int(70 * u), "left")
            elif pos == "bottom-center":
                anchor = (W / 2, H - int(70 * u), "center")
            elif pos == "top-left":
                anchor = (margin, int(90 * u) + sum(int(sz * u * 1.35) for _, sz, *_ in lines), "left")
            else:  # top-center
                anchor = (W / 2, int(90 * u) + sum(int(sz * u * 1.35) for _, sz, *_ in lines), "center")
            if c.get("accent_bar", True) and pos.endswith("left"):
                bar_h = sum(int(sz * u * 1.35) for _, sz, *_ in lines)
                by1 = anchor[1] - int(24 * u) + slide * u
                bar = rr_alpha(
                    W, H, margin - 22 * u, by1 - bar_h + 24 * u, margin - 22 * u + 5 * u, by1 + 4 * u, 2.5 * u
                )
                if bar:
                    blend_color(canvas, bar[0], bar[1], self.acc, w)
            self._text_layer(canvas, lines, anchor, w, slide)

    def _scenes(self, canvas, t):
        """Full-frame scenes (recorded browser clips); the device is hidden while one is up."""
        for c in self.b.scenes:
            fade = c.get("fade", 0.7)
            w = window(t, c["t0"], c["dur"], fade, fade)
            if w <= 0:
                continue
            self._clip_scene(canvas, c, t, w)

    def _clip_scene(self, canvas, c, t, w):
        """A recorded browser clip (scene key `clip: <name>` = build/promo/clips/<name>.webm), placed in the
        frame by `crop` (clip pixels [x, y, w, h]) and `box` (fractions of the frame [x, y, w, h])."""
        clips = self.__dict__.setdefault("_clips", {})
        key = id(c)
        if key not in clips:
            clips[key] = ClipScene(
                CLIPS / (c["clip"] + ".webm"),
                self.out_w,
                self.out_h,
                self.fps,
                c.get("crop"),
                tuple(c.get("box", (0.0, 0.18, 1.0, 0.80))),
            )
            atexit.register(clips[key].close)
        clip = clips[key]
        pic = clip.frame(t - c["t0"] + float(c.get("clip_start", 0.0)))
        if pic is None:
            return
        h, wd = pic.shape[:2]
        x, y = clip.x, clip.y
        region = canvas[y : y + h, x : x + wd].astype(np.float32)
        al = pic[:, :, 3:4].astype(np.float32) / 255.0 * w
        region += (pic[:, :, :3].astype(np.float32) - region) * al
        canvas[y : y + h, x : x + wd] = region.astype(np.uint8)

    def _cards(self, canvas, t):
        W, H = self.out_w, self.out_h
        u = self.unit
        for c in self.b.cards:
            fade = c.get("fade", 0.7)
            w = window(t, c["t0"], c["dur"], fade, fade)
            if w <= 0:
                continue
            lines = [(c["title"], c.get("size", 108), True, (246, 248, 250), 1.0)]
            for sub in [c["sub"]] if isinstance(c.get("sub"), str) else c.get("sub") or []:
                lines.append((sub, c.get("sub_size", 38), False, (172, 180, 190), 1.0))
            slide = (1 - smooth((t - c["t0"]) / max(fade, 0.01))) * 14
            cy = H / 2 + sum(int(sz * u * 1.35) for _, sz, *_ in lines) / 2
            # A thin accent rule above the title.
            rule = rr_alpha(
                W,
                H,
                W / 2 - 46 * u,
                cy - sum(int(sz * u * 1.35) for _, sz, *_ in lines) - 40 * u + slide * u,
                W / 2 + 46 * u,
                cy - sum(int(sz * u * 1.35) for _, sz, *_ in lines) - 34 * u + slide * u,
                3 * u,
            )
            if rule:
                blend_color(canvas, rule[0], rule[1], self.acc, w)
            self._text_layer(canvas, lines, (W / 2, cy, "center"), w, slide)


# ---- driver --------------------------------------------------------------------------------------

PRESETS = {
    "final": {"width": 1920, "height": 1080, "fps": 60, "crf": 14, "x264": "slow"},
    "4k": {"width": 3840, "height": 2160, "fps": 60, "crf": 16, "x264": "slow"},
    "draft": {"width": 1280, "height": 720, "fps": 30, "crf": 24, "x264": "veryfast"},
}

_G = {}


def _init(board_path, frames_path, events_path, w, h, fps, portrait):
    board = Board(board_path, events_path)
    _G["c"] = Composer(board, frames_path, w, h, fps, portrait)


def _work(i):
    c = _G["c"]
    return c.render(i / c.fps).tobytes()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    st = sub.add_parser("still")
    st.add_argument("storyboard")
    st.add_argument("frames")
    st.add_argument("events")
    st.add_argument("t", type=float)
    st.add_argument("out")
    st.add_argument("--preset", default="draft", choices=PRESETS)
    st.add_argument("--portrait-frames")
    st.add_argument("--portrait-events")
    vd = sub.add_parser("video")
    vd.add_argument("storyboard")
    vd.add_argument("frames")
    vd.add_argument("events")
    vd.add_argument("out")
    vd.add_argument("--preset", default="final", choices=PRESETS)
    vd.add_argument("--jobs", type=int, default=max(1, (mp.cpu_count() or 2) - 1))
    vd.add_argument("--portrait-frames")
    vd.add_argument("--portrait-events")
    vd.add_argument("--audio", help="optional music file, trimmed to the video and faded out")
    args = ap.parse_args()
    p = PRESETS[args.preset]

    if args.cmd == "still":
        board = Board(args.storyboard, args.events)
        comp = Composer(
            board,
            args.frames,
            p["width"],
            p["height"],
            board.meta["fps"],
            (args.portrait_frames, args.portrait_events) if args.portrait_frames else None,
        )
        Image.fromarray(comp.render(args.t)).save(args.out)
        return

    board = Board(args.storyboard, args.events)
    fps = board.meta["fps"]
    if fps != p["fps"]:
        sys.exit(
            f"frames were rendered at {fps} fps but preset '{args.preset}' is {p['fps']} fps: re-render with --fps {p['fps']}"
        )
    total = int(math.ceil(board.duration * fps))
    total = min(total, board.meta["frames"])
    cmd = [
        "ffmpeg",
        "-y",
        "-v",
        "error",
        "-f",
        "rawvideo",
        "-pix_fmt",
        "rgb24",
        "-s",
        f"{p['width']}x{p['height']}",
        "-r",
        str(fps),
        "-i",
        "-",
    ]
    if args.audio:
        cmd += [
            "-i",
            args.audio,
            "-af",
            f"afade=t=out:st={max(board.duration - 2.0, 0)}:d=2.0",
            "-c:a",
            "aac",
            "-b:a",
            "192k",
            "-shortest",
        ]
    cmd += [
        "-c:v",
        "libx264",
        "-preset",
        p["x264"],
        "-crf",
        str(p["crf"]),
        "-pix_fmt",
        "yuv420p",
        "-movflags",
        "+faststart",
        args.out,
    ]
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    ff = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    ctx = mp.get_context("spawn")
    with ctx.Pool(
        args.jobs,
        initializer=_init,
        initargs=(
            args.storyboard,
            args.frames,
            args.events,
            p["width"],
            p["height"],
            fps,
            (args.portrait_frames, args.portrait_events) if args.portrait_frames else None,
        ),
    ) as pool:
        for n, data in enumerate(pool.imap(_work, range(total), chunksize=6)):
            ff.stdin.write(data)
            if n % 120 == 0:
                print(f"\r  composing {n}/{total} frames", end="", file=sys.stderr, flush=True)
    ff.stdin.close()
    ff.wait()
    print(f"\r  composed {total} frames -> {args.out}        ", file=sys.stderr)


if __name__ == "__main__":
    main()
