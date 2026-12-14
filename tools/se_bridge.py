#!/usr/bin/env python3
"""Operator console bridge for the safety monitor (stdlib only).

  tools/se_bridge.py [--port 8765] [--board-host 192.168.2.49] [--board-port 5002]
                     [--key secrets/tol_key.bin] [--log ../run/serial.log]
  tools/se_bridge.py --serial-only [--log ../run/serial.log]

Serial-only mode reads everything from the serial console log that
tools/host/serialmon.py writes: no Ethernet, no UDP and no key. Status then
comes from the board's once-a-second STATUS line, so it updates at 1 Hz, has
no cross-check distance, and tolerance changes are refused (HTTP 409).

Serves the operator console on http://127.0.0.1:PORT/ and relays to the board:
  GET  /api/status            status v4 as JSON (falls back to v3, then v2, for
                              older firmware: then "zone" and maybe "limits" are null)
  GET  /api/events            the current boot's events from the serial log
  GET  /api/zones             the zone file (zones/az_el.json) as the board's map
                              would be built from it, with its hash (read-only)
  POST /api/tol {"value": rad} signed XSET; returns the XSAK as JSON
  POST /api/test-el {"deg": x} test builds only (make ZONE=1 EL_SOURCE=manual):
                              signed XSET param 2 setting the manual elevation
                              target; returns the XSAK as JSON with "target_deg".
                              409, sending nothing, unless the latest status has
                              zone flag 0x10 (el_manual)
  POST /api/ext-source {"source": "sim"|"real"}  bench builds only (make EXT_SWITCH=1):
                              signed XSET param 3 switching the external encoder;
                              the board applies it only while tripped. Returns the
                              XSAK as JSON with "source". 409, sending nothing,
                              unless the latest status has flag 0x20 (ext_switch)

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
import math
import os
import secrets
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import time

import se_events
import se_protocol as sp
import zone_map

PAGE = Path(__file__).resolve().parent / "se_bridge_page.html"
MAX_BODY = 1024
MAX_VERSION = 4            # status version asked for first
VERSION_RETRY_S = 10.0     # after falling back to an older version, try the newest again this often
EVENTS_CACHE_S = 0.5       # read the log at most twice per second
SERIAL_STALE_S = 2.5       # serial-only: no new STATUS line (1 Hz) for this long = no reply


class Bridge:
    def __init__(self, port, board_host, board_port, key, token=None, log_path=None,
                 serial_only=False, zones_path=None):
        self.port = port
        self.serial_only = serial_only
        self.serial_seen = None        # (STATUS key, monotonic time it first appeared)
        self.log_path = Path(log_path) if log_path else se_events.DEFAULT_LOG
        self.version = MAX_VERSION     # lower after the board ignored newer requests
        self.version_retry_at = 0.0
        self.zones_path = Path(zones_path) if zones_path else zone_map.ZONES
        self.zones_cache = (None, None)    # (mtime, api dict)
        self.last_status = None        # (monotonic time, status dict) of the latest valid reply
        self.events_cache = (0.0, None)
        self.token = token or secrets.token_hex(16)
        self.host_header = f"127.0.0.1:{port}"
        self.origin = f"http://127.0.0.1:{port}"
        self.client = None if serial_only else sp.Client(board_host, board_port, timeout=0.2, key=key)
        self.board = "serial log" if serial_only else f"{board_host}:{board_port}"
        self.lock = threading.Lock()       # one UDP exchange at a time

    def url(self):
        return f"http://127.0.0.1:{self.port}/#{self.token}"

    def serial_status(self):
        """Serial-only mode: the latest STATUS line, while it is fresh.

        A line counts as fresh until SERIAL_STALE_S after it first appeared, and
        only while the log itself is being written. Raises sp.ProtocolError."""
        try:
            age = time.time() - os.stat(self.log_path).st_mtime
        except OSError:
            raise sp.ProtocolError(f"serial log {self.log_path} missing (is serialmon.py running?)") from None
        s = se_events.read_serial_status(self.log_path)
        if s is None:
            raise sp.ProtocolError("no STATUS line in the serial log yet")
        now = time.monotonic()
        key = (s["boot_id"], s["board_s"])
        if self.serial_seen is None or self.serial_seen[0] != key:
            self.serial_seen = (key, now if age <= SERIAL_STALE_S else now - SERIAL_STALE_S - 1)
        if age > SERIAL_STALE_S or now - self.serial_seen[1] > SERIAL_STALE_S:
            raise sp.ProtocolError("no new STATUS line in the serial log")
        s["ok"] = True
        s["board"] = self.board
        self.last_status = (self.serial_seen[1], s)    # when this line appeared
        return s

    def status(self):
        """A fresh status (v4, else v3, else v2); raises sp.ProtocolError. Never
        repeats an old one. A lower version is kept only once the board answered
        it, so a board that does not answer is not mistaken for old firmware."""
        if self.serial_only:
            return self.serial_status()
        with self.lock:
            now = time.monotonic()
            if self.version < MAX_VERSION and now >= self.version_retry_at:
                self.version = MAX_VERSION
            err = None
            for v in range(self.version, 1, -1):
                try:
                    s = self.client.status(v)
                except sp.ProtocolError as e:
                    err = e
                    continue
                if v < self.version:            # older firmware
                    self.version = v
                    self.version_retry_at = now + VERSION_RETRY_S
                break
            else:
                raise err
            if s["version"] < 3:
                s["limits"] = None
                s["tol_bounds"] = None
            if s["version"] < 4:
                s["zone"] = None
                s["ext_switch"] = None
            s["ok"] = True
            s["board"] = self.board
            self.last_status = (time.monotonic(), s)
            return s

    def zones(self):
        """The zone file as the operator panel draws it (design D9); raises
        zone_map.ZoneError if it cannot be read. Rebuilt only when the file changes."""
        try:
            mtime = os.stat(self.zones_path).st_mtime_ns
        except OSError:
            raise zone_map.ZoneError(f"zone file not found: {self.zones_path}") from None
        if self.zones_cache[0] != mtime:
            self.zones_cache = (mtime, zone_map.load(self.zones_path).to_api())
        return self.zones_cache[1]

    def events(self):
        now = time.monotonic()
        at, cached = self.events_cache
        if cached is not None and now - at < EVENTS_CACHE_S:
            return cached
        fresh_s = SERIAL_STALE_S if self.serial_only else 2.0
        if self.last_status is None or now - self.last_status[0] > fresh_s:
            try:
                self.status()
            except sp.ProtocolError:
                pass
        boot = uptime = None
        if self.last_status is not None and time.monotonic() - self.last_status[0] <= fresh_s:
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
            if self.path == "/api/zones":
                if not self.token_ok():
                    return
                try:
                    self.send(200, dict(bridge.zones(), ok=True))
                except zone_map.ZoneError as e:
                    self.send(404, {"ok": False, "error": str(e)})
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
            if self.path == "/api/tol":
                self.post_tol()
            elif self.path == "/api/test-el":
                self.post_test_el()
            elif self.path == "/api/ext-source":
                self.post_ext_source()
            else:
                self.send(404, {"error": "not found"})

        def read_number(self, field, lo, hi):
            """The JSON body's finite number `field` in [lo, hi); raises ValueError
            (and friends) for a bad body."""
            n = int(self.headers.get("Content-Length", "0"))
            if n <= 0 or n > MAX_BODY:
                raise ValueError("bad body length")
            value = json.loads(self.rfile.read(n))[field]
            if isinstance(value, bool):
                raise ValueError(f"{field} is not a number")
            value = float(value)
            if not (math.isfinite(value) and lo <= value < hi):
                raise ValueError(f"{field} out of range")
            return value

        def post_tol(self):
            if bridge.serial_only:
                self.send(409, {"error": "tolerance changes are not available in serial-only mode"})
                return
            try:
                value = self.read_number("value", 0.0, 10.0)
            except (ValueError, KeyError, TypeError, json.JSONDecodeError) as e:
                self.send(400, {"error": f"bad request: {e}"})
                return
            try:
                with bridge.lock:
                    r = bridge.client.set_tolerance(sp.rad_to_urad(value))
                self.send(200, r)
            except sp.ProtocolError as e:
                self.send(502, {"error": str(e)})

        def post_test_el(self):
            # Only a board whose latest status says "manual elevation" (zone flag
            # 0x10) gets the request; otherwise nothing is sent (spec "Control
            # hidden on a normal build", "No status yet"). The board still checks
            # the travel bounds and refuses param 2 in any other build.
            if bridge.serial_only:
                self.send(409, {"error": "test elevation is not available in serial-only mode"})
                return
            last = bridge.last_status
            if last is None:
                self.send(409, {"error": "no status from the board yet"})
                return
            zone = last[1].get("zone")
            if not zone or not zone.get("el_manual"):
                self.send(409, {"error": "the board is not a manual-elevation test build"})
                return
            try:
                deg = self.read_number("deg", -360.0, 360.0 + 1e-9)
            except (ValueError, KeyError, TypeError, json.JSONDecodeError) as e:
                self.send(400, {"error": f"bad request: {e}"})
                return
            try:
                with bridge.lock:
                    r = bridge.client.set_test_el(int(round(deg * 1000)))
                r["target_deg"] = r["value_i32"] / 1000.0
                self.send(200, r)
            except sp.ProtocolError as e:
                self.send(502, {"error": str(e)})

        def post_ext_source(self):
            # Only a board whose latest status says "switchable" (flag 0x20) gets
            # the request (spec "Bridge refuses on a normal build"). The board
            # still decides: only while tripped, and refuses param 3 elsewhere.
            if bridge.serial_only:
                self.send(409, {"error": "switching the encoder is not available in serial-only mode"})
                return
            last = bridge.last_status
            if last is None:
                self.send(409, {"error": "no status from the board yet"})
                return
            if not last[1].get("ext_switch"):
                self.send(409, {"error": "the board is not a switchable bench build"})
                return
            try:
                n = int(self.headers.get("Content-Length", "0"))
                if n <= 0 or n > MAX_BODY:
                    raise ValueError("bad body length")
                source = json.loads(self.rfile.read(n))["source"]
                if source not in sp.EXT_SOURCES:
                    raise ValueError("source must be \"sim\" or \"real\"")
            except (ValueError, KeyError, TypeError, json.JSONDecodeError) as e:
                self.send(400, {"error": f"bad request: {e}"})
                return
            try:
                with bridge.lock:
                    r = bridge.client.set_ext_source(source)
                v = r["value_i32"]
                r["source"] = sp.EXT_SOURCES[v] if v in (0, 1) else None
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
    p.add_argument("--serial-only", action="store_true",
                   help="read status and events from the serial log only (no Ethernet, no key)")
    p.add_argument("--zones", default=None, help="zone file for the zone map panel "
                   "(default zones/az_el.json)")
    a = p.parse_args(argv)
    key = None
    if not a.serial_only:
        try:
            key = sp.load_key(a.key)
        except sp.ProtocolError as e:
            print(f"error: {e}", file=sys.stderr)
            return 1
    bridge = Bridge(a.port, a.board_host, a.board_port, key, log_path=a.log, serial_only=a.serial_only,
                    zones_path=a.zones)
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(bridge))
    print(f"se_bridge: open {bridge.url()}", flush=True)
    if a.serial_only:
        print(f"se_bridge: SERIAL-ONLY: status and events from {bridge.log_path} (1 Hz); Ctrl-C to stop",
              flush=True)
    else:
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
