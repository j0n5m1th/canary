#!/usr/bin/env python3
"""Serves the page builder (the site/ directory next to this file) on PORT, read-only.

Python's stdlib server already does what a static site needs; this adds the one thing the page
builder requires of it: .wasm answered as application/wasm (WebAssembly.compileStreaming refuses
anything else). The page builder is the root page, and the docs (with their search index) are under /docs/.
"""

import functools
import http.server
import os
import socketserver
import sys

PORT = 5804
SITE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "site")


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".wasm": "application/wasm",
        ".js": "text/javascript",
        ".json": "application/json",
        ".woff2": "font/woff2",
    }

    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main(port=PORT):
    handler = functools.partial(Handler, directory=SITE)
    with Server(("", port), handler) as httpd:
        httpd.serve_forever()


if __name__ == "__main__":
    main(int(sys.argv[1]) if len(sys.argv) > 1 else PORT)
