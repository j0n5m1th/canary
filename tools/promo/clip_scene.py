"""Plays a pre-recorded browser clip (tools/promo/web/record.mjs) as a full-frame scene.

`ClipScene(path, out_w, out_h, ...)` decodes the clip with ffmpeg as a stream, scaled once to its place in the
output frame, and `frame(local_t)` returns that picture as an RGBA array (rounded corners, a thin border),
or None before/after the clip. Frames are requested in time order while a video is composed, so one running
ffmpeg process serves them all; asking for an earlier time (a `still`) starts a new one at that time.
"""

import json
import subprocess

import numpy as np


class ClipScene:
    def __init__(self, path, out_w, out_h, fps, crop=None, box=(0.0, 0.18, 1.0, 0.80), radius=14):
        """crop: [x, y, w, h] in clip pixels (None: the whole picture). box: where the picture goes, as fractions
        of the output frame (x, y, w, h); it is scaled to fit inside, keeping its aspect, centered in the box."""
        self.path = str(path)
        self.fps = fps
        info = json.loads(
            subprocess.check_output(
                [
                    "ffprobe",
                    "-v",
                    "error",
                    "-select_streams",
                    "v:0",
                    "-show_entries",
                    "stream=width,height:format=duration",
                    "-of",
                    "json",
                    self.path,
                ]
            )
        )
        cw, ch = info["streams"][0]["width"], info["streams"][0]["height"]
        self.duration = float(info["format"]["duration"])
        self.crop = tuple(crop) if crop else (0, 0, cw, ch)
        _x, _y, w, h = self.crop
        bx, by, bw, bh = box
        scale = min(bw * out_w / w, bh * out_h / h)
        self.w = int(w * scale) // 2 * 2
        self.h = int(h * scale) // 2 * 2
        self.x = int(bx * out_w + (bw * out_w - self.w) / 2)
        self.y = int(by * out_h + (bh * out_h - self.h) / 2)
        self.alpha = self._mask(radius * out_w / 1920.0)
        self.proc = None
        self.next_index = 0
        self.start_index = 0
        self.last = None

    def _mask(self, r):
        """Rounded corners with a soft 1 px rim on the alpha channel; a (h, w, 1) float array."""
        yy, xx = np.mgrid[0 : self.h, 0 : self.w].astype(np.float32)
        dx = np.maximum(np.maximum(r - xx, xx - (self.w - 1 - r)), 0)
        dy = np.maximum(np.maximum(r - yy, yy - (self.h - 1 - r)), 0)
        dist = np.hypot(dx, dy) - r
        return np.clip(0.5 - dist, 0, 1)[:, :, None]

    def _open(self, start_s):
        self.close()
        x, y, w, h = self.crop
        vf = f"crop={w}:{h}:{x}:{y},scale={self.w}:{self.h}:flags=lanczos,fps={self.fps}"
        self.proc = subprocess.Popen(
            [
                "ffmpeg",
                "-loglevel",
                "quiet",
                "-ss",
                f"{start_s:.3f}",
                "-i",
                self.path,
                "-vf",
                vf,
                "-f",
                "rawvideo",
                "-pix_fmt",
                "rgb24",
                "-",
            ],
            stdout=subprocess.PIPE,
        )
        self.start_index = int(round(start_s * self.fps))
        self.next_index = self.start_index
        self.last = None

    def close(self):
        if self.proc is not None:
            self.proc.kill()
            self.proc.wait()
            self.proc = None

    def frame(self, t):
        """The picture at clip time t (seconds) as an RGBA (h, w, 4) uint8 array, or None past the end."""
        if t < 0:
            return None
        t = min(t, max(self.duration - 1.0 / self.fps, 0.0))
        index = int(round(t * self.fps))
        if self.proc is None or index < self.next_index - 1 or index - self.next_index > 90:
            self._open(t)  # first use, going back (a still), or a long jump ahead: seek instead of decoding through
        size = self.w * self.h * 3
        while self.next_index <= index:
            data = self.proc.stdout.read(size)
            if len(data) < size:  # the stream ended early: hold its last picture
                break
            self.last = np.frombuffer(data, dtype=np.uint8).reshape(self.h, self.w, 3)
            self.next_index += 1
        if self.last is None:
            return None
        out = np.empty((self.h, self.w, 4), dtype=np.uint8)
        out[:, :, :3] = self.last
        out[:, :, 3] = (self.alpha[:, :, 0] * 255).astype(np.uint8)
        return out
