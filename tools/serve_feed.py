#!/usr/bin/env python3
"""Tiny local static HTTP server used to test the online update feed.

Usage: python serve_feed.py <directory> <port>
Serves files from <directory> on 127.0.0.1:<port> (bound to loopback only).
"""
from __future__ import annotations

import functools
import http.server
import socketserver
import sys
from pathlib import Path


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):  # noqa: A003
        sys.stderr.write("[feed] " + (fmt % args) + "\n")


class ReusableServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    directory = Path(sys.argv[1]).resolve()
    port = int(sys.argv[2])
    handler = functools.partial(QuietHandler, directory=str(directory))
    with ReusableServer(("127.0.0.1", port), handler) as srv:
        print(f"serving {directory} at http://127.0.0.1:{port}/", flush=True)
        srv.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
