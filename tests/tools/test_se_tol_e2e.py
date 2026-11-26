#!/usr/bin/env python3
"""add-runtime-cross-tolerance 4.3: tools/se_tol.py end to end against the
fake board (tests/build/fake_board, `make -C tests fake-board`), which runs
the real core/ code. Run from the repo root:
    python3 -m unittest -v tests/tools/test_se_tol_e2e.py
"""
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FAKE = REPO / "tests" / "build" / "fake_board"
TOOL = REPO / "tools" / "se_tol.py"


class Board:
    def __init__(self, port, key_path, mode, distance):
        self.p = subprocess.Popen([str(FAKE), "--port", str(port), "--key", key_path, "--mode", mode,
                                   "--distance", str(distance)],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.p.stdout.readline()          # banner: socket is bound
        time.sleep(0.1)                   # a few safety cycles (auto-ack at 10 ms)

    def close(self):
        try:
            self.p.stdin.write("quit\n")
            self.p.stdin.flush()
            out, _ = self.p.communicate(timeout=3)
        except Exception:
            self.p.kill()
            out = ""
        return out


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class SeTolE2E(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.key = os.path.join(cls.tmp.name, "key.bin")
        with open(cls.key, "wb") as f:
            f.write(os.urandom(32))
        cls.wrong = os.path.join(cls.tmp.name, "wrong.bin")
        with open(cls.wrong, "wb") as f:
            f.write(os.urandom(32))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def tool(self, port, *args, key=None):
        cmd = [sys.executable, str(TOOL), "--host", "127.0.0.1", "--port", str(port),
               "--key", key or self.key, *args]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=20)
        return r.returncode, r.stdout

    def test_running_board(self):
        b = Board(15101, self.key, "running", 0.03)
        try:
            rc, out = self.tool(15101, "get")
            self.assertEqual(rc, 0, out)
            self.assertIn("tolerance 0.100000 rad (generation 0", out)
            self.assertIn("state running", out)

            rc, out = self.tool(15101, "set", "0.05")      # tighten while running
            self.assertEqual(rc, 0, out)
            self.assertIn("applied: requested 0.050000 rad, active 0.050000 rad (generation 1)", out)

            rc, out = self.tool(15101, "set", "0.2")       # loosen while running
            self.assertEqual(rc, 1, out)
            self.assertIn("running: requested 0.200000 rad, active 0.050000 rad", out)

            rc, out = self.tool(15101, "set", "0.6")       # out of bounds
            self.assertEqual(rc, 1, out)
            self.assertIn("out-of-bounds", out)

            rc, out = self.tool(15101, "set", "0.04", key=self.wrong)   # wrong key
            self.assertEqual(rc, 1, out)
            self.assertIn("no XSAK reply (wrong key?", out)

            rc, out = self.tool(15101, "get", "--verified")
            self.assertEqual(rc, 0, out)
            self.assertIn("tolerance 0.050000 rad (generation 1", out)
            self.assertIn("VERIFIED (HMAC)", out)

            rc, out = self.tool(15101, "watch", "--count", "3", "--rate", "10")
            self.assertEqual(rc, 0, out)
            rows = [l for l in out.splitlines() if "running" in l]
            self.assertEqual(len(rows), 3, out)
            self.assertIn(" 0.030000 ", rows[0])          # distance
            self.assertIn(" 0.050000 ", rows[0])          # active tolerance

            rc, out = self.tool(15101, "set", "0.02")      # below the present distance
            self.assertIn("WARNING: the channels differ by 0.030000 rad", out)
            self.assertIn("applied", out)
            time.sleep(0.1)
            rc, out = self.tool(15101, "get")
            self.assertIn("state tripped (discrepancy)", out)
        finally:
            log = b.close()
        self.assertIn("TOL 0.100000 -> 0.050000 rad (gen 1) from 127.0.0.1", log)
        self.assertIn("not applied: running (active 0.050000)", log)
        self.assertIn("XSET ignored, no reply (bad HMAC", log)
        self.assertIn("TRIP discrepancy", log)

    def test_tripped_board(self):
        b = Board(15102, self.key, "tripped", 0.0)
        try:
            rc, out = self.tool(15102, "set", "0.2")       # loosen while tripped
            self.assertEqual(rc, 0, out)
            self.assertIn("applied: requested 0.200000 rad, active 0.200000 rad (generation 1)", out)
            rc, out = self.tool(15102, "get")
            self.assertIn("state tripped (power-up)", out)  # still tripped
        finally:
            b.close()


if __name__ == "__main__":
    unittest.main()
