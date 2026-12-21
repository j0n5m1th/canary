#!/usr/bin/env python3
"""Serve an MJPEG stream the way a robot's camera server does, for testing
the board's Camera page from a dev host.

Serves multipart/x-mixed-replace JPEG parts on every path (so "/",
"/?action=stream" and "/stream.mjpg" all work), in the same shape as WPILib's
cscore MjpegServer. Each client always gets the newest frame; a slow client
skips frames rather than falling behind.

Frame sources (pick one):
  --camera NAME      a USB camera through ffmpeg (DirectShow name on Windows,
                     e.g. "Arducam OV9281 USB Camera"; a /dev/videoN path on
                     Linux). By default its own MJPEG output is passed through
                     untouched, exactly as a camera server would send it.
  --dir DIR          loop over the .jpg files in DIR.

Options:
  --size WxH         capture size (camera) -- must be a mode the camera has
  --fps N            cap the served frame rate
  --reencode         re-encode instead of passing camera frames through;
                     with --out-size WxH and --quality Q (2=best..31=worst,
                     ffmpeg's -q:v) to test other sizes/compression levels
  --port N           listen port (default 1181, WPILib CameraServer's)

The board's cameras tier discovers streams from
"/CameraPublisher/<name>/streams" (a "string[]" NT4 topic, WPILib
CameraServer's own publishing convention -- see docs/nt4-api.md's "Cameras"
section). A real robot program's CameraServer.startAutomaticCapture()
publishes that topic itself; to point one at this script instead of a real
camera, pass its --port through as the stream's port. Without a robot
program, scripts/dev/publish_streams.py publishes the topic (nt4-client.py
has no string[] type), or use a WPILib robot simulation.

Examples:
  python scripts/dev/mjpeg-test-server.py --camera "Arducam OV9281 USB Camera" --size 320x240
  python scripts/dev/mjpeg-test-server.py --camera "Arducam OV9281 USB Camera" --size 640x480 \\
      --reencode --out-size 424x318 --quality 8
"""

import argparse
import glob
import os
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

BOUNDARY = "boundarydonotcross"


class FrameSource:
    """Holds the newest frame; producers call publish(), clients wait()."""

    def __init__(self):
        self._cond = threading.Condition()
        self._frame = None
        self._seq = 0
        self.published = 0
        self.bytes = 0

    def publish(self, jpeg: bytes):
        with self._cond:
            self._frame = jpeg
            self._seq += 1
            self.published += 1
            self.bytes += len(jpeg)
            self._cond.notify_all()

    def wait(self, last_seq, timeout=5.0):
        with self._cond:
            self._cond.wait_for(lambda: self._seq != last_seq, timeout)
            return self._seq, self._frame


def split_jpegs(stream, source: FrameSource, min_interval: float):
    """Reads concatenated JPEGs from a pipe, publishing each complete one."""
    buf = bytearray()
    last = 0.0
    while True:
        chunk = stream.read(65536)
        if not chunk:
            return
        buf += chunk
        while True:
            soi = buf.find(b"\xff\xd8")
            if soi < 0:
                buf.clear()
                break
            eoi = buf.find(b"\xff\xd9", soi + 2)
            if eoi < 0:
                if soi > 0:
                    del buf[:soi]
                break
            frame = bytes(buf[soi : eoi + 2])
            del buf[: eoi + 2]
            now = time.monotonic()
            if now - last >= min_interval:
                last = now
                source.publish(frame)


def run_camera(args, source: FrameSource):
    if sys.platform == "win32":
        cap = ["-f", "dshow", "-vcodec", "mjpeg"]
        device = f"video={args.camera}"
    else:
        cap = ["-f", "v4l2", "-input_format", "mjpeg"]
        device = args.camera
    if args.size:
        cap += ["-video_size", args.size]
    if args.capture_fps:
        cap += ["-framerate", str(args.capture_fps)]
    if args.reencode:
        out = []
        if args.out_size:
            w, h = args.out_size.split("x")
            out += ["-vf", f"scale={w}:{h}"]
        out += ["-c:v", "mjpeg", "-q:v", str(args.quality), "-pix_fmt", "yuvj420p"]
    else:
        out = ["-c:v", "copy"]
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", *cap, "-i", device, *out, "-f", "mjpeg", "pipe:1"]
    print("running:", " ".join(cmd), flush=True)
    min_interval = 1.0 / args.fps if args.fps else 0.0
    while True:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE)
        split_jpegs(proc.stdout, source, min_interval)
        proc.wait()
        print(f"ffmpeg exited ({proc.returncode}); restarting in 1s", flush=True)
        time.sleep(1)


def run_dir(args, source: FrameSource):
    files = sorted(glob.glob(os.path.join(args.dir, "*.jpg")))
    if not files:
        sys.exit(f"no .jpg files in {args.dir}")
    frames = [open(f, "rb").read() for f in files]
    interval = 1.0 / (args.fps or 30)
    i = 0
    while True:
        source.publish(frames[i % len(frames)])
        i += 1
        time.sleep(interval)


def make_handler(source: FrameSource):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, fmt, *a):
            print(f"[{self.client_address[0]}] {fmt % a}", flush=True)

        def do_GET(self):
            self.send_response(200)
            self.send_header("Server", "CameraServer/1.0")
            self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
            self.send_header("Pragma", "no-cache")
            self.send_header("Content-Type", f"multipart/x-mixed-replace;boundary={BOUNDARY}")
            self.end_headers()
            seq = None
            sent = 0
            start = time.monotonic()
            try:
                while True:
                    seq, frame = source.wait(seq)
                    if frame is None:
                        continue
                    self.wfile.write(
                        (f"--{BOUNDARY}\r\nContent-Type: image/jpeg\r\nContent-Length: {len(frame)}\r\n\r\n").encode()
                    )
                    self.wfile.write(frame)
                    self.wfile.write(b"\r\n")
                    sent += 1
            except (ConnectionError, OSError):
                elapsed = time.monotonic() - start
                print(
                    f"[{self.client_address[0]}] disconnected after {sent} frames "
                    f"({sent / elapsed if elapsed else 0:.1f} fps)",
                    flush=True,
                )

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--camera")
    src.add_argument("--dir")
    ap.add_argument("--size", help="capture size WxH")
    ap.add_argument("--capture-fps", type=int, help="capture frame rate to request")
    ap.add_argument("--fps", type=float, help="cap the served frame rate")
    ap.add_argument("--reencode", action="store_true")
    ap.add_argument("--out-size", help="re-encoded size WxH")
    ap.add_argument("--quality", type=int, default=5, help="re-encode quality, ffmpeg -q:v (2-31)")
    ap.add_argument("--port", type=int, default=1181)
    ap.add_argument("--bind", default="0.0.0.0")
    args = ap.parse_args()

    source = FrameSource()
    producer = run_camera if args.camera else run_dir
    threading.Thread(target=producer, args=(args, source), daemon=True).start()

    def report():
        last_n, last_b = 0, 0
        while True:
            time.sleep(5)
            n, b = source.published, source.bytes
            if n > last_n:
                print(
                    f"source: {(n - last_n) / 5:.1f} fps, avg {(b - last_b) / (n - last_n) / 1024:.1f} KB/frame",
                    flush=True,
                )
            last_n, last_b = n, b

    threading.Thread(target=report, daemon=True).start()
    server = ThreadingHTTPServer((args.bind, args.port), make_handler(source))
    print(f"serving MJPEG on http://{args.bind}:{args.port}/", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
