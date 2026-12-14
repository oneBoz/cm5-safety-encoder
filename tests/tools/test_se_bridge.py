#!/usr/bin/env python3
"""add-runtime-cross-tolerance 5.1: tools/se_bridge.py against the fake board.
Run from the repo root: python3 -m unittest -v tests/tools/test_se_bridge.py
"""
import http.client
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FAKE = REPO / "tests" / "build" / "fake_board"
BRIDGE = REPO / "tools" / "se_bridge.py"
BOARD_PORT, HTTP_PORT = 15201, 18765


def lan_addresses():
    """Non-loopback IPv4 addresses of this Mac (best effort)."""
    addrs = set()
    for probe in ("192.168.2.49", "10.255.255.255", "8.8.8.8"):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect((probe, 9))
            a = s.getsockname()[0]
            if not a.startswith("127.") and a != "0.0.0.0":
                addrs.add(a)
        except OSError:
            pass
        finally:
            s.close()
    return sorted(addrs)


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class BridgeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        key = os.path.join(cls.tmp.name, "key.bin")
        with open(key, "wb") as f:
            f.write(os.urandom(32))
        cls.log = os.path.join(cls.tmp.name, "serial.log")
        cls.board = subprocess.Popen([str(FAKE), "--port", str(BOARD_PORT), "--key", key, "--mode", "running",
                                      "--distance", "0.03", "--limits", "10000", "200000", "--log", cls.log],
                                     stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
        cls.bridge = subprocess.Popen([sys.executable, str(BRIDGE), "--port", str(HTTP_PORT), "--board-host",
                                       "127.0.0.1", "--board-port", str(BOARD_PORT), "--key", key,
                                       "--log", cls.log],
                                      stdout=subprocess.PIPE, text=True)
        first = cls.bridge.stdout.readline()
        cls.url = first.split("open ", 1)[1].strip()
        cls.token = cls.url.split("#", 1)[1]
        time.sleep(0.2)

    @classmethod
    def tearDownClass(cls):
        cls.bridge.terminate()
        cls.bridge.wait(timeout=5)
        cls.board.stdin.write("quit\n")
        cls.board.stdin.flush()
        cls.board.wait(timeout=5)
        cls.tmp.cleanup()

    def req(self, method, path, headers=None, body=None, host=None):
        c = http.client.HTTPConnection("127.0.0.1", HTTP_PORT, timeout=5)
        c.putrequest(method, path, skip_host=True)
        h = {"Host": host or f"127.0.0.1:{HTTP_PORT}"}
        h.update(headers or {})
        data = json.dumps(body).encode() if body is not None else None
        if data is not None:
            h["Content-Type"] = "application/json"
            h["Content-Length"] = str(len(data))
        for k, v in h.items():
            c.putheader(k, v)
        c.endheaders(data)
        r = c.getresponse()
        out = r.status, r.read(), dict(r.getheaders())
        c.close()
        return out

    def test_url_format(self):
        self.assertTrue(self.url.startswith(f"http://127.0.0.1:{HTTP_PORT}/#"))
        self.assertEqual(len(self.token), 32)          # 128 bits, hex

    def test_page_served_without_secrets(self):
        st, body, hdr = self.req("GET", "/")
        self.assertEqual(st, 200)
        self.assertIn(b"<h1>Safety Monitor</h1>", body)
        self.assertNotIn(self.token.encode(), body)
        self.assertIn("default-src 'none'", hdr.get("Content-Security-Policy", ""))

    def test_status_needs_token(self):
        self.assertEqual(self.req("GET", "/api/status")[0], 403)
        self.assertEqual(self.req("GET", "/api/status", {"X-SE-Token": "0" * 32})[0], 403)
        st, body, _ = self.req("GET", "/api/status", {"X-SE-Token": self.token})
        self.assertEqual(st, 200)
        s = json.loads(body)
        self.assertEqual(s["version"], 4)
        self.assertIsNone(s["zone"])                   # single-axis build: no zone block
        self.assertTrue(s["ok"])
        self.assertEqual(s["limits"], {"min": 10000, "max": 200000})
        self.assertAlmostEqual(s["distance"], 0.03)

    def test_zones_read_only(self):
        self.assertEqual(self.req("GET", "/api/zones")[0], 403)
        st, body, _ = self.req("GET", "/api/zones", {"X-SE-Token": self.token})
        self.assertEqual(st, 200)
        z = json.loads(body)
        self.assertTrue(z["ok"])
        sys.path.insert(0, str(REPO / "tools"))
        import zone_map
        want = zone_map.load(zone_map.ZONES)
        self.assertEqual(z["sha"], want.sha16())       # same hash the board is built with
        # writing zones is not offered, even with the right Origin and token
        st, _, _ = self.req("POST", "/api/zones", {"X-SE-Token": self.token,
                                                    "Origin": f"http://127.0.0.1:{HTTP_PORT}"}, body={})
        self.assertEqual(st, 404)

    def test_foreign_host_rejected(self):
        for host in ("evil.example:%d" % HTTP_PORT, "localhost:%d" % HTTP_PORT, "127.0.0.1"):
            st, _, _ = self.req("GET", "/api/status", {"X-SE-Token": self.token}, host=host)
            self.assertEqual(st, 403, host)
        self.assertEqual(self.req("GET", "/", host="evil.example")[0], 403)

    def test_post_checks(self):
        good = {"X-SE-Token": self.token, "Origin": f"http://127.0.0.1:{HTTP_PORT}"}
        self.assertEqual(self.req("POST", "/api/tol", {"X-SE-Token": self.token}, {"value": 0.05})[0], 403)
        self.assertEqual(self.req("POST", "/api/tol", {"X-SE-Token": self.token, "Origin": "https://evil.example"},
                                  {"value": 0.05})[0], 403)
        self.assertEqual(self.req("POST", "/api/tol", {"Origin": good["Origin"]}, {"value": 0.05})[0], 403)
        self.assertEqual(self.req("POST", "/api/tol", {"Origin": good["Origin"], "X-SE-Token": "x"},
                                  {"value": 0.05})[0], 403)
        self.assertEqual(self.req("POST", "/api/tol", good, {"value": "abc"})[0], 400)
        st, body, _ = self.req("POST", "/api/tol", good, {"value": 0.06})
        self.assertEqual(st, 200, body)
        r = json.loads(body)
        self.assertEqual(r["result"], "applied")
        self.assertEqual(r["tolerance_urad"], 60000)
        st, body, _ = self.req("POST", "/api/tol", good, {"value": 0.2})
        self.assertEqual(st, 200)
        self.assertEqual(json.loads(body)["result"], "running")   # the board decides

    def events(self):
        st, body, _ = self.req("GET", "/api/events", {"X-SE-Token": self.token})
        self.assertEqual(st, 200)
        return json.loads(body)

    def test_events_need_token_and_host(self):
        self.assertEqual(self.req("GET", "/api/events")[0], 403)
        self.assertEqual(self.req("GET", "/api/events", {"X-SE-Token": "0" * 32})[0], 403)
        self.assertEqual(self.req("GET", "/api/events", {"X-SE-Token": self.token},
                                  host="evil.example:%d" % HTTP_PORT)[0], 403)

    def test_events_from_log(self):
        r = self.events()
        self.assertEqual(r["source"], "ok", r)
        titles = [e["title"] for e in r["events"]]
        self.assertIn("Trip: power-up", titles)
        self.assertIn("Acknowledged: running", titles)
        # a new event shows up within 1 s of being logged
        good = {"X-SE-Token": self.token, "Origin": f"http://127.0.0.1:{HTTP_PORT}"}
        st, _, _ = self.req("POST", "/api/tol", good, {"value": 0.07})
        self.assertEqual(st, 200)
        t0 = time.monotonic()
        seen = False
        while time.monotonic() - t0 < 1.0 and not seen:
            seen = any(e["title"].startswith("Tolerance") and "0.070000" in e["title"]
                       for e in self.events()["events"])
            time.sleep(0.05)
        self.assertTrue(seen, "TOL event not listed within 1 s")
        newest = self.events()["events"][0]
        self.assertIsNotNone(newest["time"])
        self.assertLess(abs(newest["time"] - time.time()), 3.0)

    def test_not_reachable_on_lan(self):
        addrs = lan_addresses()
        if not addrs:
            self.skipTest("no LAN address on this Mac")
        for a in addrs:
            with self.assertRaises(OSError, msg=a):
                socket.create_connection((a, HTTP_PORT), timeout=1).close()


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class OtherBootTest(unittest.TestCase):
    """The board restarts with a new boot id, but the bridge still reads the old log."""

    def test_other_boot(self):
        with tempfile.TemporaryDirectory() as d:
            key = os.path.join(d, "key.bin")
            with open(key, "wb") as f:
                f.write(os.urandom(32))
            old_log, new_log = os.path.join(d, "old.log"), os.path.join(d, "new.log")
            port, http_port = 15202, 18767

            def board(boot, log):
                p = subprocess.Popen([str(FAKE), "--port", str(port), "--key", key, "--mode", "tripped",
                                      "--boot-id", boot, "--log", log], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, text=True)
                p.stdout.readline()
                return p

            def stop(p):
                p.stdin.write("quit\n")
                p.stdin.flush()
                p.wait(timeout=5)

            b1 = board("11111111", old_log)
            br = subprocess.Popen([sys.executable, str(BRIDGE), "--port", str(http_port), "--board-host", "127.0.0.1",
                                   "--board-port", str(port), "--key", key, "--log", old_log],
                                  stdout=subprocess.PIPE, text=True)
            token = br.stdout.readline().split("#", 1)[1].strip()
            try:
                time.sleep(0.3)

                def events():
                    c = http.client.HTTPConnection("127.0.0.1", http_port, timeout=5)
                    c.request("GET", "/api/events", headers={"X-SE-Token": token, "Host": f"127.0.0.1:{http_port}"})
                    out = json.loads(c.getresponse().read())
                    c.close()
                    return out

                self.assertEqual(events()["source"], "ok")
                stop(b1)
                b2 = board("22222222", new_log)       # restarted; its lines go to a log the bridge doesn't read
                try:
                    time.sleep(2.5)                   # past the bridge's status cache
                    r = events()
                    self.assertEqual(r["source"], "other-boot", r)
                    self.assertEqual(r["log_boot_id"], "11111111")
                    self.assertEqual(r["board_boot_id"], 0x22222222)
                    self.assertEqual(r["events"], [])
                finally:
                    stop(b2)
            finally:
                br.terminate()
                br.wait(timeout=5)


class _BoardAndBridge:
    """A fake board (extra args) plus a bridge, for one test class."""

    @classmethod
    def start(cls, board_port, http_port, board_args):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.key = os.path.join(cls.tmp.name, "key.bin")
        with open(cls.key, "wb") as f:
            f.write(os.urandom(32))
        cls.log = os.path.join(cls.tmp.name, "serial.log")
        cls.board_port, cls.http_port = board_port, http_port
        cls.board = subprocess.Popen([str(FAKE), "--port", str(board_port), "--key", cls.key, "--mode", "running",
                                      "--log", cls.log] + board_args,
                                     stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
        cls.bridge = subprocess.Popen([sys.executable, str(BRIDGE), "--port", str(http_port), "--board-host",
                                       "127.0.0.1", "--board-port", str(board_port), "--key", cls.key,
                                       "--log", cls.log], stdout=subprocess.PIPE, text=True)
        cls.token = cls.bridge.stdout.readline().split("#", 1)[1].strip()
        time.sleep(0.3)

    @classmethod
    def stop(cls):
        cls.bridge.terminate()
        cls.bridge.wait(timeout=5)
        cls.board.stdin.write("quit\n")
        cls.board.stdin.flush()
        cls.board.wait(timeout=5)
        cls.tmp.cleanup()

    def call(self, method, path, body=None, origin=True, raw=None):
        c = http.client.HTTPConnection("127.0.0.1", self.http_port, timeout=5)
        h = {"X-SE-Token": self.token, "Host": f"127.0.0.1:{self.http_port}"}
        data = raw if raw is not None else (json.dumps(body) if body is not None else None)
        if data is not None:
            h["Content-Type"] = "application/json"
            if origin:
                h["Origin"] = f"http://127.0.0.1:{self.http_port}"
        c.request(method, path, body=data, headers=h)
        r = c.getresponse()
        out = (r.status, json.loads(r.read()))
        c.close()
        return out

    def board_client(self):
        sys.path.insert(0, str(REPO / "tools"))
        import se_protocol as sp
        with open(self.key, "rb") as f:
            key = f.read()
        return sp, sp.Client("127.0.0.1", self.board_port, key=key)


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class ManualElBridgeTest(_BoardAndBridge, unittest.TestCase):
    """add-manual-elevation-test-input 5.1: POST /api/test-el against the
    manual-elevation fake board (make ZONE=1 EL_SOURCE=manual on the board)."""

    @classmethod
    def setUpClass(cls):
        cls.start(15203, 18772, ["--zone", "0", "0", "--el-source", "manual"])

    @classmethod
    def tearDownClass(cls):
        cls.stop()

    def test_test_el(self):
        # spec "No status yet": nothing has asked the board for status, so the
        # bridge does not know the build and sends nothing
        code, r = self.call("POST", "/api/test-el", {"deg": 30})
        self.assertEqual(code, 409, r)
        self.assertIn("no status", r["error"])

        code, s = self.call("GET", "/api/status")
        self.assertEqual(code, 200, s)
        self.assertTrue(s["zone"]["el_manual"])
        self.assertEqual(s["set_not_applied"], 0)
        self.assertAlmostEqual(s["zone"]["el_deg"], 45.0, places=2)    # the start angle

        # the usual POST checks apply
        self.assertEqual(self.call("POST", "/api/test-el", {"deg": 30}, origin=False)[0], 403)
        for bad in ('{"deg": "abc"}', '{"deg": true}', '{"value": 30}', '{"deg": NaN}', '{"deg": 1e9}', 'nope'):
            self.assertEqual(self.call("POST", "/api/test-el", raw=bad)[0], 400, bad)

        # spec "Set from the field", at the API level
        code, r = self.call("POST", "/api/test-el", {"deg": 30})
        self.assertEqual(code, 200, r)
        self.assertEqual((r["result"], r["value_i32"], r["target_deg"]), ("applied", 30000, 30.0))
        gen = r["generation"]
        self.assertGreaterEqual(gen, 1)
        t0 = time.monotonic()
        el = None
        count = 360.0 / 4096                          # one elevation count (12 bits a turn, EL_RATIO 1)
        while time.monotonic() - t0 < 3.0:            # 15 deg at 30 deg/s: 0.5 s
            el = self.call("GET", "/api/status")[1]["zone"]["el_deg"]
            if abs(el - 30.0) <= count / 2:
                break
            time.sleep(0.1)
        self.assertAlmostEqual(el, 30.0, delta=count / 2)   # the nearest count to 30 deg

        # fractional degrees round to the nearest mdeg
        code, r = self.call("POST", "/api/test-el", {"deg": 12.3456})
        self.assertEqual((code, r["result"], r["value_i32"], r["generation"]), (200, "applied", 12346, gen + 1))

        # spec "Board rejects the target": the board decides; target and generation stay
        code, r = self.call("POST", "/api/test-el", {"deg": 95})
        self.assertEqual(code, 200, r)
        self.assertEqual((r["result"], r["value_i32"], r["generation"]), ("out-of-bounds", 12346, gen + 1))
        self.assertAlmostEqual(r["target_deg"], 12.346)

        # the events list shows the TEST BUILD line and the TESTEL lines
        t0 = time.monotonic()
        titles = []
        while time.monotonic() - t0 < 2.0:
            titles = [e["title"] for e in self.call("GET", "/api/events")[1]["events"]]
            if "Test elevation 95° refused: out-of-bounds" in titles:
                break
            time.sleep(0.1)
        self.assertIn("Test build: elevation is manual", titles)
        self.assertIn("Test elevation set to 30°", titles)
        self.assertIn("Test elevation set to 12.346°", titles)
        self.assertIn("Test elevation 95° refused: out-of-bounds", titles)
        self.assertTrue(self.call("GET", "/api/events")[1]["test_build"])

        # tolerance changes still work and share the replay counter
        code, r = self.call("POST", "/api/tol", {"value": 0.06})
        self.assertEqual((code, r["result"]), (200, "applied"))


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class TestElRefusedOnZoneBuildTest(_BoardAndBridge, unittest.TestCase):
    """add-manual-elevation-test-input 5.1, spec "Control hidden on a normal
    build": a plain zone board (no flag 0x10) gets nothing from /api/test-el."""

    @classmethod
    def setUpClass(cls):
        cls.start(15204, 18773, ["--zone", "0", "40"])

    @classmethod
    def tearDownClass(cls):
        cls.stop()

    def test_409_and_nothing_sent(self):
        code, s = self.call("GET", "/api/status")
        self.assertEqual(code, 200, s)
        self.assertFalse(s["zone"]["el_manual"])
        before = s["set_not_applied"]
        code, r = self.call("POST", "/api/test-el", {"deg": 30})
        self.assertEqual(code, 409, r)
        self.assertIn("not a manual-elevation", r["error"])
        self.assertEqual(self.call("GET", "/api/status")[1]["set_not_applied"], before)   # nothing arrived
        # contrast: the same request sent straight to the board does arrive, and is refused there
        sp, client = self.board_client()
        self.assertEqual(client.set_test_el(30000)["result"], "bad-parameter")
        self.assertEqual(self.call("GET", "/api/status")[1]["set_not_applied"], before + 1)
        titles = [e["title"] for e in self.call("GET", "/api/events")[1]["events"]]
        self.assertFalse(any(t.startswith("Test") for t in titles), titles)


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class ExtSourceBridgeTest(_BoardAndBridge, unittest.TestCase):
    """add-switchable-ext-source 3.1: POST /api/ext-source against the switchable
    fake board (make EXT_SWITCH=1 DIAG=extfe on the board: boots on the simulator)."""

    @classmethod
    def setUpClass(cls):
        cls.start(15205, 18774, ["--ext-switch", "sim"])

    @classmethod
    def tearDownClass(cls):
        cls.stop()

    def board_cmd(self, cmd):
        self.board.stdin.write(cmd + "\n")
        self.board.stdin.flush()

    def wait_status(self, pred, timeout=3.0):
        t0 = time.monotonic()
        s = None
        while time.monotonic() - t0 < timeout:
            s = self.call("GET", "/api/status")[1]
            if pred(s):
                return s
            time.sleep(0.05)
        self.fail(f"status never matched: {s}")

    def test_switch(self):
        code, r = self.call("POST", "/api/ext-source", {"source": "real"})
        self.assertEqual(code, 409, r)                       # no status yet: nothing sent
        self.assertIn("no status", r["error"])
        s = self.wait_status(lambda s: s["state"] == "running")
        self.assertEqual(s["ext_switch"], {"source": "sim"})

        # bad bodies and the usual POST checks
        self.assertEqual(self.call("POST", "/api/ext-source", {"source": "sim"}, origin=False)[0], 403)
        for bad in ('{"source": "both"}', '{"src": "sim"}', '{"source": true}', '{"source": 1}', 'nope'):
            self.assertEqual(self.call("POST", "/api/ext-source", raw=bad)[0], 400, bad)

        # spec "Refused while running"
        code, r = self.call("POST", "/api/ext-source", {"source": "real"})
        self.assertEqual(code, 200, r)
        self.assertEqual((r["result"], r["source"], r["generation"]), ("running", "sim", 0))
        self.assertEqual(self.call("GET", "/api/status")[1]["state"], "running")

        # trip it (the channels disagree), then switch while tripped
        self.board_cmd("distance 0.5")
        self.wait_status(lambda s: s["state"] == "tripped")
        self.board_cmd("distance 0")
        code, r = self.call("POST", "/api/ext-source", {"source": "real"})
        self.assertEqual(code, 200, r)
        self.assertEqual((r["result"], r["source"], r["generation"]), ("applied", "real", 1))
        s = self.call("GET", "/api/status")[1]
        self.assertEqual((s["ext_switch"], s["ext_valid"]), ({"source": "real"}, False))   # reconnecting
        self.wait_status(lambda s: s["ext_valid"])

        # spec "New endpoint absent": switched to an endpoint that never answers
        self.board_cmd("absent sim")
        code, r = self.call("POST", "/api/ext-source", {"source": "sim"})
        self.assertEqual((r["result"], r["source"], r["generation"]), ("applied", "sim", 2))
        time.sleep(0.5)
        s = self.call("GET", "/api/status")[1]
        self.assertEqual((s["state"], s["ext_valid"]), ("tripped", False))
        sys.path.insert(0, str(REPO / "tools"))
        import se_events
        time.sleep(1.1)                                     # the next once-a-second STATUS line
        st = se_events.read_serial_status(self.log)         # the reason is only in the serial log
        self.assertEqual((st["ext_invalid"], st["ext_switch"]), ("ext-disconnected", {"source": "sim"}))
        self.board_cmd("ack")
        time.sleep(0.3)
        self.assertEqual(self.call("GET", "/api/status")[1]["state"], "tripped")
        # back to the real encoder; then the ack is accepted
        code, r = self.call("POST", "/api/ext-source", {"source": "real"})
        self.assertEqual((r["result"], r["generation"]), ("applied", 3))
        self.wait_status(lambda s: s["ext_valid"])
        self.board_cmd("ack")
        self.wait_status(lambda s: s["state"] == "running")

        # the events list shows the build line, the switches and the refusal
        t0 = time.monotonic()
        titles = []
        while time.monotonic() - t0 < 2.0:
            titles = [e["title"] for e in self.call("GET", "/api/events")[1]["events"]]
            if titles.count("External encoder switched to the real encoder") == 2:
                break
            time.sleep(0.1)
        self.assertIn("Bench build: external encoder switchable", titles)
        self.assertIn("Encoder switch refused: running", titles)
        self.assertIn("External encoder switched to the simulator", titles)
        self.assertEqual(titles.count("External encoder switched to the real encoder"), 2, titles)


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class ExtSourceRefusedOnNormalBuildTest(_BoardAndBridge, unittest.TestCase):
    """add-switchable-ext-source 3.1, spec "Bridge refuses on a normal build"."""

    @classmethod
    def setUpClass(cls):
        cls.start(15206, 18775, [])

    @classmethod
    def tearDownClass(cls):
        cls.stop()

    def test_409_and_nothing_sent(self):
        code, s = self.call("GET", "/api/status")
        self.assertEqual(code, 200, s)
        self.assertIsNone(s["ext_switch"])
        before = s["set_not_applied"]
        code, r = self.call("POST", "/api/ext-source", {"source": "sim"})
        self.assertEqual(code, 409, r)
        self.assertIn("not a switchable", r["error"])
        self.assertEqual(self.call("GET", "/api/status")[1]["set_not_applied"], before)   # nothing arrived
        # spec "Production build refuses the parameter": sent straight to the board
        sp, client = self.board_client()
        self.assertEqual(client.set_ext_source("sim")["result"], "bad-parameter")
        self.assertEqual(self.call("GET", "/api/status")[1]["set_not_applied"], before + 1)


class LinkDownTest(unittest.TestCase):
    """Board powered off: the Mac's link drops and sendto raises OSError."""

    def test_oserror_is_protocol_error(self):
        sys.path.insert(0, str(REPO / "tools"))
        import se_protocol as sp

        class DeadSocket:
            def sendto(self, *a):
                raise OSError(64, "Host is down")

            def close(self):
                pass

        c = sp.Client("192.168.2.49", 5002)
        c.sock.close()
        c.sock = DeadSocket()
        with self.assertRaises(sp.ProtocolError) as cm:
            c.status(3)
        self.assertIn("Host is down", str(cm.exception))

    def test_events_empty_while_board_silent(self):
        sys.path.insert(0, str(REPO / "tools"))
        import se_bridge
        import se_protocol as sp

        class Down:
            def status(self, version):
                raise sp.ProtocolError("cannot reach 192.168.2.49:5002: Host is down")

        b = se_bridge.Bridge(18797, "127.0.0.1", 1, bytes(range(32)), log_path=__file__)
        b.client = Down()
        b.last_status = (time.monotonic() - 5.0, {"boot_id": 1, "uptime_ms": 1000})   # seen 5 s ago
        r = b.events()
        self.assertEqual(r["source"], "board-not-responding")
        self.assertEqual(r["events"], [])


class V2FallbackTest(unittest.TestCase):
    """Older firmware without v3/v4: the bridge falls back to v2, limits and zone unavailable."""

    def test_fallback_and_retry(self):
        sys.path.insert(0, str(REPO / "tools"))
        import se_bridge
        import se_protocol as sp

        class OldBoard:
            calls = []

            def status(self, version):
                self.calls.append(version)
                if version >= 3:
                    raise sp.ProtocolError("no status reply")
                return {"version": 2, "boot_id": 1, "uptime_ms": 5, "state": "tripped"}

        b = se_bridge.Bridge(18799, "127.0.0.1", 1, bytes(range(32)))
        b.client = OldBoard()
        s = b.status()
        self.assertTrue(s["ok"])
        self.assertIsNone(s["limits"])
        self.assertIsNone(s["zone"])
        self.assertEqual(OldBoard.calls, [4, 3, 2])
        b.status()
        self.assertEqual(OldBoard.calls, [4, 3, 2, 2])     # no v4/v3 attempt until the retry time
        b.version_retry_at = 0
        b.status()
        self.assertEqual(OldBoard.calls, [4, 3, 2, 2, 4, 3, 2])  # retried, still absent

    def test_board_down_raises(self):
        sys.path.insert(0, str(REPO / "tools"))
        import se_bridge
        import se_protocol as sp

        class Down:
            def status(self, version):
                raise sp.ProtocolError("no status reply")

        b = se_bridge.Bridge(18798, "127.0.0.1", 1, bytes(range(32)))
        b.client = Down()
        with self.assertRaises(sp.ProtocolError):
            b.status()
        self.assertEqual(b.version, 4)  # a dead board is not mistaken for old firmware


if __name__ == "__main__":
    unittest.main()


SERIAL_HEAD = """\
00:00:00.13 kernel: safety-encoder SE-0.1.0, built Dec  7 2026 15:49:36
00:00:00.13 kernel: window [10000, 200000] counts, cross tolerance 100000 urad (runtime bounds [10000, 500000]), single NIC: no
00:00:01.11 kernel: boot id 5E941466 (4 hardware random words, 9 samples)
00:00:01.14 safety: [    0.000000] TRIP power-up pos=untrusted
00:00:01.20 safety: [    0.050000] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44
00:00:01.30 safety: [    0.160000] POS above 2048 pos=2049
"""


def status_line(t, running=False):
    st = "running" if running else "tripped: power-up"
    ext = " yaw=+0.500000 pitch=+0.100000" if running else " ext=ext-disconnected"
    return (f"00:00:{int(t) + 1:02d}.14 safety: [{t:12.6f}] STATUS {st} pos=150000{ext} "
            f"ssi_bad=0 ext_rej=0 cyc_max=163us gap_max=1000us tol=0.050000\n")


class SerialStatusParseTest(unittest.TestCase):
    """add-operator-console serial-only mode: se_events.read_serial_status."""

    def parse(self, text):
        sys.path.insert(0, str(REPO / "tools"))
        import se_events
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "serial.log")
            with open(p, "w") as f:
                f.write(text)
            return se_events.read_serial_status(p)

    def test_tripped_line(self):
        s = self.parse(SERIAL_HEAD + status_line(1.0))
        self.assertEqual((s["source"], s["state"], s["reason"]), ("serial", "tripped", "power-up"))
        self.assertEqual((s["ssi_trusted"], s["ssi_position"], s["ext_valid"]), (True, 150000, False))
        self.assertEqual((s["build"], s["boot_id"], s["generation"]), ("SE-0.1.0", 0x5E941466, 1))
        self.assertEqual(s["limits"], {"min": 10000, "max": 200000})
        self.assertEqual(s["tol_bounds"], {"min": 0.01, "max": 0.5})
        self.assertAlmostEqual(s["tolerance"], 0.05)
        self.assertIsNone(s["distance"])

    def test_zone_status_tail(self):
        """add-az-el-zone-inhibit 5.1: the zone build's STATUS tail and az window."""
        zl = ("00:00:00.13 kernel: zone inhibit: el SSI data GPIO10, clock GPIO5; "
              "inhibit GPIO27; az window [-300000, 300000] mdeg\n")    # logged before the boot id
        head = SERIAL_HEAD.replace("00:00:01.11 kernel: boot id", zl + "00:00:01.11 kernel: boot id")
        line = status_line(2.0, running=True).rstrip("\n") + (
            " az=+12.5 el=+40.0 cell=282,40 inhibit=1 cause=zone map=799f9bdd394345e5\n")
        z = self.parse(head + line)["zone"]
        self.assertEqual((z["cell"], z["inhibit"], z["cause"]), ([282, 40], True, "zone"))
        self.assertEqual((z["az_deg"], z["el_deg"], z["el_trusted"]), (12.5, 40.0, True))
        self.assertEqual(z["map_sha"], "799f9bdd394345e5")
        self.assertEqual(z["az_window"], {"min": -300.0, "max": 300.0})
        line = status_line(2.0).rstrip("\n") + (
            " az=+1.0 el=untrusted cell=none inhibit=1 cause=position map=799f9bdd394345e5\n")
        z = self.parse(head + line)["zone"]
        self.assertEqual((z["cell"], z["el_deg"], z["el_trusted"]), (None, None, False))
        self.assertIsNone(self.parse(SERIAL_HEAD + status_line(1.0))["zone"])  # single-axis build

    def test_zone_status_el_src_manual(self):
        """add-manual-elevation-test-input 5.1: el_src=manual ends a manual build's STATUS line."""
        line = status_line(2.0, running=True).rstrip("\n") + (
            " az=+0.0 el=+30.0 cell=300,30 inhibit=0 cause=none map=799f9bdd394345e5")
        self.assertTrue(self.parse(SERIAL_HEAD + line + " el_src=manual\n")["zone"]["el_manual"])
        self.assertFalse(self.parse(SERIAL_HEAD + line + "\n")["zone"]["el_manual"])
        self.assertIsNone(self.parse(SERIAL_HEAD + line + " el_src=bogus\n"))   # unknown tail: not parsed

    def test_status_ext_src(self):
        """add-switchable-ext-source 3.1: ext_src= ends a switchable build's STATUS line."""
        self.assertEqual(self.parse(SERIAL_HEAD + status_line(1.0).rstrip("\n") + " ext_src=sim\n")["ext_switch"],
                         {"source": "sim"})
        zline = status_line(2.0, running=True).rstrip("\n") + (
            " az=+0.0 el=+30.0 cell=300,30 inhibit=0 cause=none map=799f9bdd394345e5 el_src=manual ext_src=real\n")
        s = self.parse(SERIAL_HEAD + zline)
        self.assertEqual(s["ext_switch"], {"source": "real"})
        self.assertTrue(s["zone"]["el_manual"])
        self.assertIsNone(self.parse(SERIAL_HEAD + status_line(1.0))["ext_switch"])          # normal build
        self.assertIsNone(self.parse(SERIAL_HEAD + status_line(1.0).rstrip("\n") + " ext_src=both\n"))

    def test_running_line_with_yaw(self):
        s = self.parse(SERIAL_HEAD + status_line(2.0, running=True))
        self.assertEqual((s["state"], s["reason"], s["ext_valid"]), ("running", "none", True))
        self.assertAlmostEqual(s["yaw"], 0.5)

    def test_untrusted_and_no_window_line(self):
        head = "\n".join(l for l in SERIAL_HEAD.splitlines() if "window" not in l) + "\n"
        line = status_line(1.0).replace("pos=150000", "pos=untrusted")
        s = self.parse(head + line)
        self.assertFalse(s["ssi_trusted"])
        self.assertIsNone(s["limits"])

    def test_no_status_line_or_previous_boot_only(self):
        self.assertIsNone(self.parse(SERIAL_HEAD))
        newer = "00:00:01.11 kernel: boot id 0000ABCD (4 hardware random words, 9 samples)\n"
        self.assertIsNone(self.parse(SERIAL_HEAD + status_line(1.0) + newer))


class SerialOnlyBridgeTest(unittest.TestCase):
    """se_bridge.py --serial-only: status and events from the log, no UDP, no key."""

    def test_serial_only(self):
        with tempfile.TemporaryDirectory() as d:
            log = os.path.join(d, "serial.log")
            with open(log, "w") as f:
                f.write(SERIAL_HEAD + status_line(1.0))
            http_port = 18771
            br = subprocess.Popen([sys.executable, str(BRIDGE), "--serial-only", "--port", str(http_port),
                                   "--log", log, "--key", os.path.join(d, "no-such-key")],
                                  stdout=subprocess.PIPE, text=True)
            token = br.stdout.readline().split("#", 1)[1].strip()
            self.assertIn("SERIAL-ONLY", br.stdout.readline())

            def call(method, path, body=None):
                c = http.client.HTTPConnection("127.0.0.1", http_port, timeout=5)
                h = {"X-SE-Token": token, "Host": f"127.0.0.1:{http_port}"}
                if body is not None:
                    h["Origin"] = f"http://127.0.0.1:{http_port}"
                    h["Content-Type"] = "application/json"
                c.request(method, path, body=body, headers=h)
                r = c.getresponse()
                out = (r.status, json.loads(r.read()))
                c.close()
                return out

            try:
                time.sleep(0.3)
                code, s = call("GET", "/api/status")
                self.assertEqual(code, 200, s)
                self.assertEqual((s["source"], s["board"], s["state"]), ("serial", "serial log", "tripped"))
                code, ev = call("GET", "/api/events")
                self.assertEqual(ev["source"], "ok", ev)
                self.assertIn("Position above 2048", [e["title"] for e in ev["events"]])
                code, r = call("POST", "/api/tol", json.dumps({"value": 0.05}))
                self.assertEqual(code, 409, r)
                code, r = call("POST", "/api/ext-source", json.dumps({"source": "sim"}))   # switch: same
                self.assertEqual(code, 409, r)
                self.assertIn("serial-only", r["error"])
                for t in (2.0, 3.0):                       # new lines keep it fresh
                    time.sleep(1.0)
                    with open(log, "a") as f:
                        f.write(status_line(t))
                    self.assertEqual(call("GET", "/api/status")[0], 200)
                time.sleep(3.0)                            # board silent: no new STATUS line
                code, r = call("GET", "/api/status")
                self.assertEqual(code, 502, r)
            finally:
                br.terminate()
                br.wait(timeout=5)
