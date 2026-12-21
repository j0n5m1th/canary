"""Throwaway MJPEG server that serves frames too big for the board's frame buffer.

For testing the camera page's skipped-frame warning (docs/nt4-api.md, camera section). It takes one
real frame from an existing CameraServer-style stream, pads it with JPEG comment (COM) segments to a
chosen size (the padded frames are still valid JPEGs), and serves them as multipart/x-mixed-replace
on its own port.

Run it ON the Systemcore (it reads the source stream from 127.0.0.1:5819 and listens on 0.0.0.0, so
the board reaches it through the Systemcore's address):

    python3 oversize-camera-server.py PORT MODE SECONDS

MODE is one of:
    big    every frame 30000 B (over the 16 KiB buffer: all skipped, the centered message shows)
    mixed  alternating 30000 B and the original ~4 KB frame (pictures draw, the caption shows the
           short warning in place of the name)
    fit    every frame 14000 B (fits the buffer: no warning)

To make the board show it, publish a temporary camera into the Systemcore's NT4 from a dev host
(each of these holds the topic only while the client stays connected):

    python scripts/nt4-client.py --host <systemcore> set --type "string[]" --hold N \
        /CameraPublisher/<name>/streams '["mjpg:http://<systemcore eth0 address>:PORT"]'
    python scripts/nt4-client.py --host <systemcore> set --type string --hold N \
        /CameraPublisher/<name>/source 'ip:http://<systemcore eth0 address>:PORT'

The board then offers a page "Cam:<name>". Use a fresh port per run (the server does not set
SO_REUSEPORT and a previous run may still hold the port).
"""

import socket
import struct
import sys
import threading
import time

SRC = ("127.0.0.1", 5819)
BOUNDARY = b"boundarydonotcross"


def grab_frame():
    """Return one JPEG frame from the source stream."""
    s = socket.create_connection(SRC, timeout=5)
    s.sendall(b"GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    buf = b""
    end = time.time() + 6
    while time.time() < end:
        buf += s.recv(65536)
        a = buf.find(b"\xff\xd8")
        if a >= 0:
            b = buf.find(b"\xff\xd9", a + 2)
            if b >= 0:
                s.close()
                return buf[a : b + 2]
    raise SystemExit("no frame from source")


def pad(jpg, target):
    """Insert COM segments after SOI until the frame is at least `target` bytes."""
    if len(jpg) >= target:
        return jpg
    need = target - len(jpg)
    out = jpg[:2]
    while need > 0:
        n = max(min(need, 65000), 6)
        payload = n - 4  # marker (2) and length (2) are overhead
        out += b"\xff\xfe" + struct.pack(">H", payload + 2) + b"\x00" * payload
        need -= n
    return out + jpg[2:]


def main():
    port = int(sys.argv[1])
    mode = sys.argv[2]
    seconds = float(sys.argv[3])
    base = grab_frame()
    big = pad(base, 30000)
    fit = pad(base, 14000)
    print(f"base={len(base)} big={len(big)} fit={len(fit)}", flush=True)
    frames = {"big": [big], "mixed": [big, base], "fit": [fit]}[mode]
    stop = time.time() + seconds

    def serve(conn):
        try:
            conn.recv(4096)
            conn.sendall(
                b"HTTP/1.0 200 OK\r\nContent-Type: multipart/x-mixed-replace;boundary="
                + BOUNDARY
                + b"\r\nConnection: close\r\n\r\n"
            )
            i = 0
            while time.time() < stop:
                f = frames[i % len(frames)]
                i += 1
                conn.sendall(
                    b"--"
                    + BOUNDARY
                    + b"\r\nContent-Type: image/jpeg\r\nContent-Length: "
                    + str(len(f)).encode()
                    + b"\r\n\r\n"
                    + f
                    + b"\r\n"
                )
                time.sleep(1 / 12)
        except OSError:
            pass
        finally:
            conn.close()

    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", port))
    srv.listen(4)
    srv.settimeout(1)
    print("serving", port, mode, flush=True)
    while time.time() < stop:
        try:
            c, _ = srv.accept()
        except socket.timeout:
            continue
        threading.Thread(target=serve, args=(c,), daemon=True).start()


if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] in ("-h", "--help"):
        print(__doc__)
        sys.exit(0 if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help") else 2)
    main()
