#!/usr/bin/env python3
"""add-operator-console 2.1: the fake board answers v3 with --limits, writes a
serial-style log with --log, and stops answering on `stop`; with --zone
(add-az-el-zone-inhibit 5.2) it answers v4 with the zone block.
Run from the repo root: python3 -m unittest -v tests/tools/test_fake_board.py
"""
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FAKE = REPO / "tests" / "build" / "fake_board"
sys.path.insert(0, str(REPO / "tools"))
import se_protocol as sp  # noqa: E402


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
class FakeBoard(unittest.TestCase):
    def test_v3_log_and_stop(self):
        with tempfile.TemporaryDirectory() as d:
            key = os.path.join(d, "key.bin")
            with open(key, "wb") as f:
                f.write(os.urandom(32))
            log = os.path.join(d, "serial.log")
            p = subprocess.Popen([str(FAKE), "--port", "15401", "--key", key, "--mode", "running",
                                  "--limits", "5000", "300000", "--pos", "150000", "--boot-id", "1234ABCD",
                                  "--log", log], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
            try:
                time.sleep(1.3)
                c = sp.Client("127.0.0.1", 15401, timeout=0.3)
                s = c.status(3)
                self.assertEqual(s["limits"], {"min": 5000, "max": 300000})
                self.assertEqual(s["ssi_position"], 150000)
                self.assertEqual(s["state"], "running")
                text = ""
                for _ in range(40):        # first STATUS line after ~1 s of cycles
                    with open(log, encoding="utf-8") as f:
                        text = f.read()
                    if "STATUS" in text:
                        break
                    time.sleep(0.1)
                m = re.search(r"^\d\d:\d\d:\d\d\.\d\d kernel: boot id ([0-9A-F]{8}) \(", text, re.M)
                self.assertIsNotNone(m, text)
                self.assertEqual(int(m.group(1), 16), s["boot_id"])
                self.assertRegex(text, r"(?m)^\d\d:\d\d:\d\d\.\d\d safety: \[ +\d+\.\d{6}\] ACK accepted: running tol=0\.100000")
                self.assertRegex(text, r"(?m)^\d\d:\d\d:\d\d\.\d\d safety: \[ +\d+\.\d{6}\] STATUS running pos=150000")
                p.stdin.write("stop\n")
                p.stdin.flush()
                time.sleep(0.2)
                with self.assertRaises(sp.ProtocolError):
                    c.status(3)
                p.stdin.write("start\n")
                p.stdin.flush()
                time.sleep(0.2)
                self.assertEqual(c.status(3)["state"], "running")
                c.close()
            finally:
                p.stdin.write("quit\n")
                p.stdin.flush()
                p.wait(timeout=5)


    def test_zone_mode(self):
        """add-az-el-zone-inhibit 5.2: --zone answers v4 with the built-in map's
        zone block, logs the map lines before the boot id, and `elbad 1` makes
        the position unknown (inhibit, cause position)."""
        import zone_map
        with tempfile.TemporaryDirectory() as d:
            key = os.path.join(d, "key.bin")
            with open(key, "wb") as f:
                f.write(os.urandom(32))
            log = os.path.join(d, "serial.log")
            p = subprocess.Popen([str(FAKE), "--port", "15402", "--key", key, "--mode", "running",
                                  "--zone", "-200", "40", "--log", log],
                                 stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
            try:
                time.sleep(1.3)
                c = sp.Client("127.0.0.1", 15402, timeout=0.3)
                s = c.status(4)
                z = s["zone"]
                self.assertEqual(s["state"], "running")
                self.assertEqual((z["cell"], z["inhibit"], z["cause"]), ([69, 39], False, "none"))
                self.assertEqual(z["map_sha"], zone_map.load(zone_map.ZONES).sha16())
                self.assertAlmostEqual(z["el_deg"], 40.0, delta=0.1)
                with open(log, encoding="utf-8") as f:
                    text = f.read()
                self.assertLess(text.index("kernel: ZONE map 540x90"), text.index("kernel: boot id"))
                self.assertRegex(text, r"(?m) STATUS running .* az=-200\.0 el=\+40\.0 cell=69,39 inhibit=0 "
                                       r"cause=none map=[0-9a-f]{16}$")
                p.stdin.write("elbad 1\n")
                p.stdin.flush()
                time.sleep(0.2)
                z = c.status(4)["zone"]
                self.assertEqual((z["el_trusted"], z["inhibit"], z["cause"]), (False, True, "position"))
                c.close()
            finally:
                p.stdin.write("quit\n")
                p.stdin.flush()
                p.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
