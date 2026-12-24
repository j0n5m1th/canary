#!/usr/bin/env python3
import argparse
import base64
import hashlib
import socket
import sys


def parse_args():
    parser = argparse.ArgumentParser(description="Listen for a NetworkTables WS handshake and print the payload.")
    parser.add_argument("--host", default="0.0.0.0", help="Host address to bind (default: 0.0.0.0, every interface)")
    parser.add_argument("--port", type=int, default=5810, help="TCP port to listen on (default: 5810)")
    return parser.parse_args()


def read_http_request(conn):
    data = b""
    while b"\r\n\r\n" not in data:
        chunk = conn.recv(4096)
        if not chunk:
            raise RuntimeError("connection closed before HTTP request completed")
        data += chunk
    return data.decode("latin-1", errors="replace")


def decode_masked_message(frame):
    if len(frame) < 2:
        raise ValueError("frame too short")
    b2 = frame[1]
    masked = bool(b2 & 0x80)
    length = b2 & 0x7F
    offset = 2
    if length == 126:
        if len(frame) < 4:
            raise ValueError("extended length missing")
        length = int.from_bytes(frame[2:4], "big")
        offset = 4
    elif length == 127:
        if len(frame) < 10:
            raise ValueError("large frame length missing")
        length = int.from_bytes(frame[2:10], "big")
        offset = 10
    if not masked:
        raise ValueError("server expected a masked client frame")
    if len(frame) < offset + 4 + length:
        raise ValueError("masked payload not fully present")
    mask = frame[offset : offset + 4]
    payload = frame[offset + 4 : offset + 4 + length]
    decoded = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return decoded.decode("utf-8", errors="replace")


def main():
    args = parse_args()
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as srv:
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind((args.host, args.port))
        srv.listen(1)
        print(f"Listening for NT4 WebSocket handshake on {args.host}:{args.port} ...")
        conn, addr = srv.accept()
        with conn:
            print(f"Connection from {addr}")
            request = read_http_request(conn)
            print("\n--- HTTP request ---\n" + request)

            if "Upgrade: websocket" not in request:
                raise RuntimeError("request did not include websocket upgrade")
            if "Sec-WebSocket-Protocol: v4.1.networktables.first.wpi.edu" not in request:
                raise RuntimeError("request did not include expected NT4 subprotocol")

            key = "dGhlIHNhbXBsZSBub25jZQ=="
            expected = base64.b64encode(
                hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
            ).decode("ascii")
            response = (
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                f"Sec-WebSocket-Accept: {expected}\r\n"
                "Sec-WebSocket-Protocol: v4.1.networktables.first.wpi.edu\r\n"
                "\r\n"
            )
            conn.sendall(response.encode("ascii"))
            print("\n--- HTTP response ---\n" + response)

            frame = b""
            while len(frame) < 2:
                frame += conn.recv(4096)
            payload = decode_masked_message(frame)
            print("\n--- decoded client message ---\n" + payload)
            print("\nValidation complete. The board sent a valid masked NT4 websocket frame.")


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:  # pragma: no cover - CLI utility
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
