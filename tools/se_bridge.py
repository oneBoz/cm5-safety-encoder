#!/usr/bin/env python3
"""Operator console bridge for the safety monitor (stdlib only).

  tools/se_bridge.py [--port 8765] [--board-host 192.168.2.49] [--board-port 5002]
                     [--key secrets/tol_key.bin] [--log ../run/serial.log]

Serves the operator console on http://127.0.0.1:PORT/ and relays to the board:
  GET  /api/status            status v3 as JSON (v2 if the firmware has no v3:
                              then "limits" is null, "limits unavailable")
  GET  /api/events            the current boot's events from the serial log
  POST /api/tol {"value": rad} signed XSET; returns the XSAK as JSON

The bridge holds the key; the browser never sees it. Protections (design D10):
  - binds 127.0.0.1 only;
  - API calls need the X-SE-Token header: a random 128-bit token printed at
    start as the URL fragment (#token), which the page reads and sends;
  - Host must be exactly 127.0.0.1:PORT (blocks DNS rebinding);
  - POST needs Origin http://127.0.0.1:PORT (blocks other sites' forms/fetches).
The board still decides everything: loosening while running is refused there.
"""
import argparse
import hmac
import json
import secrets
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import time

import se_events
import se_protocol as sp

PAGE = Path(__file__).resolve().parent / "se_bridge_page.html"
MAX_BODY = 1024
V3_RETRY_S = 10.0          # after falling back to v2, try v3 again this often
EVENTS_CACHE_S = 0.5       # read the log at most twice per second


class Bridge:
    def __init__(self, port, board_host, board_port, key, token=None, log_path=None):
        self.port = port
        self.log_path = Path(log_path) if log_path else se_events.DEFAULT_LOG
        self.v3 = True                 # False after the board ignored a v3 request
        self.v3_retry_at = 0.0
        self.last_status = None        # (monotonic time, status dict) of the latest valid reply
        self.events_cache = (0.0, None)
        self.token = token or secrets.token_hex(16)
        self.host_header = f"127.0.0.1:{port}"
        self.origin = f"http://127.0.0.1:{port}"
        self.client = sp.Client(board_host, board_port, timeout=0.2, key=key)
        self.board = f"{board_host}:{board_port}"
        self.lock = threading.Lock()       # one UDP exchange at a time

    def url(self):
        return f"http://127.0.0.1:{self.port}/#{self.token}"

    def status(self):
        """A fresh status (v3, else v2); raises sp.ProtocolError. Never repeats an old one."""
        with self.lock:
            now = time.monotonic()
            if not self.v3 and now >= self.v3_retry_at:
                self.v3 = True
            try:
                s = self.client.status(3 if self.v3 else 2)
            except sp.ProtocolError:
                if not self.v3:
                    raise
                s = self.client.status(2)       # older firmware: no v3
                self.v3 = False
                self.v3_retry_at = now + V3_RETRY_S
            if s["version"] < 3:
                s["limits"] = None
                s["tol_bounds"] = None
            s["ok"] = True
            s["board"] = self.board
            self.last_status = (time.monotonic(), s)
            return s

    def events(self):
        now = time.monotonic()
        at, cached = self.events_cache
        if cached is not None and now - at < EVENTS_CACHE_S:
            return cached
        if self.last_status is None or now - self.last_status[0] > 2.0:
            try:
                self.status()
            except sp.ProtocolError:
                pass
        boot = uptime = None
        if self.last_status is not None and time.monotonic() - self.last_status[0] <= 2.0:
            t, s = self.last_status
            boot = s["boot_id"]
            uptime = s["uptime_ms"] + (time.monotonic() - t) * 1000.0
        if boot is None:
            # The board's boot id is unknown or unconfirmed: no event can be
            # shown as belonging to the current boot.
            r = {"source": "board-not-responding" if self.last_status is not None else "no-boot-line",
                 "log_boot_id": None, "board_boot_id": None, "events": [], "log": str(self.log_path)}
        else:
            r = se_events.read_events(boot, uptime, path=self.log_path)
        self.events_cache = (now, r)
        return r


def make_handler(bridge):
    class Handler(BaseHTTPRequestHandler):
        server_version = "se-bridge"
        sys_version = ""

        def log_message(self, fmt, *args):   # quiet; errors still go to stderr
            pass

        def send(self, code, body, ctype="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("X-Frame-Options", "DENY")
            self.send_header("Referrer-Policy", "no-referrer")
            if ctype.startswith("text/html"):
                self.send_header("Content-Security-Policy",
                                 "default-src 'none'; script-src 'unsafe-inline'; "
                                 "style-src 'unsafe-inline'; connect-src 'self'; "
                                 "frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
            self.end_headers()
            self.wfile.write(data)

        def host_ok(self):
            if self.headers.get("Host") != bridge.host_header:
                self.send(403, {"error": "forbidden host"})
                return False
            return True

        def token_ok(self):
            t = self.headers.get("X-SE-Token", "")
            if not hmac.compare_digest(t.encode(), bridge.token.encode()):
                self.send(403, {"error": "missing or wrong token"})
                return False
            return True

        def do_GET(self):
            if not self.host_ok():
                return
            if self.path in ("/", "/index.html"):
                self.send(200, PAGE.read_bytes(), "text/html; charset=utf-8")
                return
            if self.path == "/api/status":
                if not self.token_ok():
                    return
                try:
                    self.send(200, bridge.status())
                except sp.ProtocolError as e:
                    self.send(502, {"ok": False, "error": str(e)})
                return
            if self.path == "/api/events":
                if not self.token_ok():
                    return
                self.send(200, bridge.events())
                return
            self.send(404, {"error": "not found"})

        def do_POST(self):
            if not self.host_ok():
                return
            if self.headers.get("Origin") != bridge.origin:
                self.send(403, {"error": "forbidden origin"})
                return
            if not self.token_ok():
                return
            if self.path != "/api/tol":
                self.send(404, {"error": "not found"})
                return
            try:
                n = int(self.headers.get("Content-Length", "0"))
                if n <= 0 or n > MAX_BODY:
                    raise ValueError("bad body length")
                value = float(json.loads(self.rfile.read(n))["value"])
                if not (0.0 <= value < 10.0):
                    raise ValueError("value out of range")
            except (ValueError, KeyError, TypeError, json.JSONDecodeError) as e:
                self.send(400, {"error": f"bad request: {e}"})
                return
            try:
                with bridge.lock:
                    r = bridge.client.set_tolerance(sp.rad_to_urad(value))
                self.send(200, r)
            except sp.ProtocolError as e:
                self.send(502, {"error": str(e)})

        def do_PUT(self):
            self.send(405, {"error": "method not allowed"})

        do_DELETE = do_PATCH = do_PUT

    return Handler


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", type=int, default=8765)
    p.add_argument("--board-host", default=sp.DEFAULT_HOST)
    p.add_argument("--board-port", type=int, default=sp.DEFAULT_PORT)
    p.add_argument("--key", default=None, help="key file (default secrets/tol_key.bin)")
    p.add_argument("--log", default=None, help=f"serial console log (default {se_events.DEFAULT_LOG})")
    a = p.parse_args(argv)
    try:
        key = sp.load_key(a.key)
    except sp.ProtocolError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    bridge = Bridge(a.port, a.board_host, a.board_port, key, log_path=a.log)
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(bridge))
    print(f"se_bridge: open {bridge.url()}", flush=True)
    print(f"se_bridge: board {a.board_host}:{a.board_port}, events from {bridge.log_path}; Ctrl-C to stop",
          flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
