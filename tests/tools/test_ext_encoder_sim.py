#!/usr/bin/env python3
"""add-manual-elevation-test-input 5.3: tools/ext_encoder_sim.py --pitch-follow
and the offsetp command, against the manual-elevation fake board.

The simulator needs pyzmq, so it (and a small SUB reader) run under
tools/.venv/bin/python; this test itself is stdlib only.
Run from the repo root: python3 -m unittest -v tests/tools/test_ext_encoder_sim.py
"""
import json
import math
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FAKE = REPO / "tests" / "build" / "fake_board"
SIM = REPO / "tools" / "ext_encoder_sim.py"
VENV_PY = REPO / "tools" / ".venv" / "bin" / "python"
BOARD_PORT = 15231
ONE_COUNT = 2 * math.pi / 4096           # elevation SSI resolution, rad

SUB = """
import sys, zmq
s = zmq.Context().socket(zmq.SUB)
s.setsockopt(zmq.SUBSCRIBE, b"")
s.connect(sys.argv[1])
while True:
    print(s.recv().decode(), flush=True)
"""

sys.path.insert(0, str(REPO / "tools"))
import se_protocol as sp  # noqa: E402


def have_zmq():
    if not VENV_PY.exists():
        return False
    return subprocess.run([str(VENV_PY), "-c", "import zmq"], capture_output=True).returncode == 0


@unittest.skipUnless(FAKE.exists(), "build with: make -C tests fake-board")
@unittest.skipUnless(have_zmq(), "needs tools/.venv with pyzmq")
class PitchFollowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.key = os.path.join(cls.tmp.name, "key.bin")
        with open(cls.key, "wb") as f:
            f.write(os.urandom(32))
        cls.board = subprocess.Popen([str(FAKE), "--port", str(BOARD_PORT), "--key", cls.key, "--mode", "running",
                                      "--zone", "0", "0", "--el-source", "manual"],
                                     stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
        time.sleep(0.3)
        with open(cls.key, "rb") as f:
            cls.client = sp.Client("127.0.0.1", BOARD_PORT, key=f.read())

    @classmethod
    def tearDownClass(cls):
        cls.client.close()
        cls.board.stdin.write("quit\n")
        cls.board.stdin.flush()
        cls.board.wait(timeout=5)
        cls.tmp.cleanup()

    def start_sim(self, zmq_port, extra, rate="50"):
        endpoint = f"tcp://127.0.0.1:{zmq_port}"
        sim = subprocess.Popen([str(VENV_PY), str(SIM), "--bind", endpoint, "--rate", rate, "--follow", "127.0.0.1",
                                "--status-port", str(BOARD_PORT), "--pitch-follow"] + extra,
                               stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        sub = subprocess.Popen([str(VENV_PY), "-c", SUB, endpoint], stdout=subprocess.PIPE, text=True)
        q = queue.Queue()

        def reader():
            for line in sub.stdout:
                q.put(json.loads(line))
        threading.Thread(target=reader, daemon=True).start()

        def stop():
            sim.stdin.write("quit\n")
            sim.stdin.flush()
            sim.wait(timeout=5)
            sim.stdin.close()
            sim.stderr.close()
            sub.terminate()
            sub.wait(timeout=5)
            sub.stdout.close()
        self.addCleanup(stop)
        return sim, q

    @staticmethod
    def latest(q, settle=0.3):
        """The newest message after waiting `settle` s (older ones are dropped)."""
        time.sleep(settle)
        m = q.get(timeout=3)
        while True:
            try:
                m = q.get_nowait()
            except queue.Empty:
                return m

    def wait_pitch(self, q, want, timeout=3.0):
        t0 = time.monotonic()
        m = None
        while time.monotonic() - t0 < timeout:
            m = self.latest(q, 0.1)
            if abs(m["pitch"] - want) <= ONE_COUNT:
                return m
        return m

    def board_el_rad(self):
        z = self.client.status(4)["zone"]
        return (z["el_position"] % 4096) * 2 * math.pi / 4096

    def test_pitch_tracks_elevation_and_offsetp(self):
        self.assertEqual(self.client.set_test_el(45000)["result"], "applied")
        sim, q = self.start_sim(15561, [])
        m = self.wait_pitch(q, math.radians(45))
        self.assertAlmostEqual(m["pitch"], math.radians(45), delta=ONE_COUNT)
        self.assertAlmostEqual(m["pitch"], self.board_el_rad(), delta=1e-9)

        # the target moves 45 -> 15 deg (1 s at 30 deg/s): pitch follows
        self.assertEqual(self.client.set_test_el(15000)["result"], "applied")
        m = self.latest(q, 0.5)
        self.assertTrue(math.radians(15) + 2 * ONE_COUNT < m["pitch"] < math.radians(45) - 2 * ONE_COUNT,
                        f"mid-slew pitch {m['pitch']}")
        m = self.wait_pitch(q, math.radians(15))
        self.assertAlmostEqual(m["pitch"], math.radians(15), delta=ONE_COUNT)
        self.assertAlmostEqual(m["pitch"], self.board_el_rad(), delta=1e-9)

        # offsetp 0.2 shifts every published pitch by 0.2 rad
        sim.stdin.write("offsetp 0.2\n")
        sim.stdin.flush()
        m = self.wait_pitch(q, self.board_el_rad() + 0.2)
        self.assertAlmostEqual(m["pitch"], self.board_el_rad() + 0.2, delta=1e-9)
        sim.stdin.write("offsetp 0\n")
        sim.stdin.flush()
        m = self.wait_pitch(q, self.board_el_rad())
        self.assertAlmostEqual(m["pitch"], self.board_el_rad(), delta=1e-9)

    def test_pitch_sign_and_offset(self):
        """pitch = (theta_el - PITCH_OFFSET) / PITCH_SIGN, so the CM5 maps it back to theta_el."""
        self.assertEqual(self.client.set_test_el(30000)["result"], "applied")
        sim, q = self.start_sim(15562, ["--pitch-sign", "-1", "--pitch-offset", "0.1"])
        time.sleep(1.2)                                    # any slew from the previous test is over
        theta = self.board_el_rad()
        m = self.wait_pitch(q, -(theta - 0.1))
        self.assertAlmostEqual(m["pitch"], -(theta - 0.1), delta=1e-9)
        self.assertAlmostEqual(-1 * m["pitch"] + 0.1, theta, delta=1e-9)   # core MapYaw


    def test_poll_leaves_the_status_budget(self):
        """The board answers 100 status requests a second in total. At the default
        200 messages a second the simulator polls at --follow-rate (20 Hz), so a
        console polling at 10 Hz still gets every reply, and a set still works."""
        sim, q = self.start_sim(15564, [], rate="200")
        time.sleep(1.2)                                    # past the first 1 s rate window
        ok = 0
        for _ in range(20):
            try:
                self.client.status(4)
                ok += 1
            except sp.ProtocolError:
                pass
            time.sleep(0.1)
        self.assertEqual(ok, 20)
        self.assertEqual(self.client.set_test_el(20000)["result"], "applied")
        self.assertGreater(len([self.latest(q, 0.2)]), 0)  # still publishing


@unittest.skipUnless(have_zmq(), "needs tools/.venv with pyzmq")
class PitchFollowUsageTest(unittest.TestCase):
    def run_sim(self, args):
        return subprocess.run([str(VENV_PY), str(SIM), "--bind", "tcp://127.0.0.1:15563", "--no-stdin",
                               "--count", "5"] + args, capture_output=True, text=True, timeout=10)

    def test_needs_follow(self):
        r = self.run_sim(["--pitch-follow"])
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertIn("--pitch-follow needs --follow", r.stderr)
        self.assertNotIn("PUB bound", r.stderr)          # nothing was published

    def test_follow_rate_bounds(self):
        r = self.run_sim(["--follow", "127.0.0.1", "--follow-rate", "200"])
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertIn("--follow-rate", r.stderr)

    def test_not_with_sweep(self):
        r = self.run_sim(["--follow", "127.0.0.1", "--pitch-follow", "--pitch-sweep", "0.1"])
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertNotIn("PUB bound", r.stderr)


if __name__ == "__main__":
    unittest.main()
