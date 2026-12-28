#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The settings app finds an island server among others on the network (src/settings/cloud_islands.cpp)."""
import http.server
import os
import socket
import subprocess
import tempfile
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CERTIFICATE = b"\x30\x82\x03\x20" + bytes(800)


def server(address, port, answers):
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            body = answers.get(self.path)
            self.send_response(200 if body else 404)
            self.send_header("Content-Length", str(len(body or b"")))
            self.end_headers()
            self.wfile.write(body or b"")

        def log_message(self, *_):
            pass

    one = http.server.ThreadingHTTPServer((address, port), Handler)
    threading.Thread(target=one.serve_forever, daemon=True).start()
    return one.server_address[1]


def main():
    time = b'{"now": 1, "offset": 0, "version": 0}'
    port = server("127.0.0.1", 0, {"/pkp/ca.der": CERTIFICATE, "/pkp/island-time": time})
    server("127.0.0.2", port, {"/pkp/island-time": time})
    server("127.0.0.3", port, {"/": b"hello"})
    server("127.0.0.4", port, {"/pkp/ca.der": b"<html>no</html>", "/pkp/island-time": b"<html>no</html>"})
    silent = socket.create_server(("127.0.0.5", port))
    game = server("127.0.0.1", 0, {})
    with tempfile.TemporaryDirectory() as d:
        program = os.path.join(d, "t")
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-g", "-fsanitize=address,undefined",
                        "-I", ROOT + "/src/settings", "-I", ROOT + "/include", ROOT + "/tests/cloud_islands.cpp",
                        ROOT + "/src/settings/cloud_islands.cpp", "-o", program], check=True)
        card = os.path.join(d, "card")
        os.mkdir(card)
        subprocess.run([program, card, str(port), str(game)], check=True, timeout=60)
    silent.close()
    print("CLOUD_ISLANDS_PASS")


if __name__ == "__main__":
    main()
