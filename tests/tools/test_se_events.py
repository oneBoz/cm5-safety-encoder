#!/usr/bin/env python3
"""add-operator-console 3.1: tools/se_events.py against lines copied from the
real board's ../run/serial.log (2026-11-25) plus the fake board's ACK line.
Run from the repo root: python3 -m unittest -v tests/tools/test_se_events.py
"""
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import se_events as ev  # noqa: E402

BOOT = 0x257EF03A
REAL = """\
00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)
00:00:00.99 safety: [    0.000000] TRIP power-up pos=untrusted
00:00:00.99 safety: [    0.000000] external channel invalid: ext-disconnected
00:00:00.99 safety: [    0.000000] also encoder-fault (latched reason unchanged) (idle-low) pos=untrusted
00:00:00.99 safety: [    0.002000] encoder fault declared (idle-low) pos=untrusted
00:00:01.99 safety: [    1.001000] STATUS tripped: power-up pos=untrusted ext=ext-disconnected ssi_bad=1002 ext_rej=0 cyc_max=163us gap_max=1000us tol=0.100000
00:00:06.74 safety: [    5.752000] external channel valid
00:00:10.99 kernel: diag: boot id 257EF03A, XSET forwarded 0, not applied 0 (bad HMAC 0, malformed 0, rate-limited 0, rejected 0), timeouts 0
00:00:20.16 safety: [   19.168000] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44
00:00:20.27 safety: [   19.279000] TOL request 0.600000 rad from 192.168.2.44 not applied: out-of-bounds (active 0.200000)
00:00:26.61 status: XSET from 192.168.2.44 ignored, no reply (bad HMAC 0, malformed 0, rate-limited 5)
00:00:28.50 safety: [   27.851750] ack rejected: encoder-fault (idle-low) pos=untrusted
00:00:29.00 safety: [   28.010000] ACK accepted: running tol=0.200000 pos=100000
00:00:30.00 safety: [   29.010000] ack ignored: not tripped
00:00:30.50 safety: [   29.500000] POS above two pos=x
00:00:31.00 safety: [   30.004000] POS above 2048 pos=2049
00:00:32.00 safety: [   31.120000] POS back at or below 2032 pos=2030
"""


class EventsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "serial.log")

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, text, mode="w", binary=False):
        with open(self.path, mode + ("b" if binary else "")) as f:
            f.write(text)

    def test_each_kind_classified(self):
        self.write(REAL)
        r = ev.read_events(BOOT, board_uptime_ms=30000, path=self.path)
        self.assertEqual(r["source"], "ok")
        got = [(e["kind"], e["title"]) for e in reversed(r["events"])]
        self.assertEqual(got, [
            ("trip", "Trip: power-up"),
            ("channel", "External channel invalid: ext-disconnected"),
            ("fault", "Also: encoder-fault"),
            ("encoder", "Encoder fault: idle-low"),
            ("channel", "External channel valid"),
            ("tolerance", "Tolerance 0.100000 → 0.050000 rad"),
            ("tolerance-refused", "Tolerance 0.600000 refused: out-of-bounds"),
            ("ack-refused", "Acknowledgement refused: encoder-fault"),
            ("ack", "Acknowledged: running"),
            ("ack-ignored", "Acknowledgement ignored: not tripped"),
            ("position", "Position above 2048"),
            ("position-back", "Position back at or below 2032"),
        ])
        first = r["events"][-1]
        self.assertEqual(first["detail"], "pos=untrusted")
        tol = [e for e in r["events"] if e["kind"] == "tolerance"][0]
        self.assertEqual(tol["detail"], "generation 1 · from 192.168.2.44")
        ack = [e for e in r["events"] if e["kind"] == "ack"][0]
        self.assertEqual(ack["detail"], "tolerance 0.200000 rad pos=100000")

    def test_zone_events(self):
        """add-az-el-zone-inhibit 5.1: ZONE lines and the axis named on trips."""
        self.write("00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)\n"
                   "00:00:01.00 safety: [    0.100000] ZONE inhibit az=+4.5 el=+2.5 cell=4,2\n"
                   "00:00:01.10 safety: [    0.200000] ZONE clear az=+6.5 el=+2.5 cell=6,2\n"
                   "00:00:01.20 safety: [    0.300000] TRIP encoder-fault on el pos=untrusted\n"
                   "00:00:01.30 safety: [    0.400000] TRIP output-mismatch on inhibit output pos=1\n")
        r = ev.read_events(BOOT, board_uptime_ms=1000, path=self.path)
        got = [(e["kind"], e["title"], e["detail"]) for e in reversed(r["events"])]
        self.assertEqual(got, [
            ("zone", "Zone: inhibit", "az +4.5° · el +2.5° · cell 4,2"),
            ("zone-clear", "Zone: clear", "az +6.5° · el +2.5° · cell 6,2"),
            ("trip", "Trip: encoder-fault", "on el pos=untrusted"),
            ("trip", "Trip: output-mismatch", "on inhibit output pos=1"),
        ])

    def test_test_el_events(self):
        """add-manual-elevation-test-input 5.1: the TEST BUILD line (logged by the
        kernel before the boot id) and the TESTEL lines, as the firmware writes them."""
        self.write("00:00:00.90 kernel: zone inhibit: el from the console (no SSI); inhibit GPIO27; "
                   "az window [-300000, 300000] mdeg\n"
                   "00:00:00.91 kernel: TEST BUILD: elevation is manual (start +45.000 deg, slew 30.000 deg/s)\n"
                   "00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)\n"
                   "00:00:01.00 safety: [    0.100000] TESTEL target=+30.000 gen=1 from 192.168.2.44\n"
                   "00:00:01.10 safety: [    0.200000] TESTEL request +95.000 from 192.168.2.44 "
                   "not applied: out-of-bounds (target +30.000)\n"
                   "00:00:01.20 safety: [    0.300000] TESTEL target=-2.500 gen=2 from 192.168.2.44\n"
                   "00:00:01.30 safety: [    0.400000] TESTEL target=+0.000 gen=3 from 192.168.2.44\n"
                   "00:00:01.40 safety: [    0.500000] STATUS running pos=1 yaw=+0.000000 pitch=+0.523599 "
                   "ssi_bad=0 ext_rej=0 cyc_max=40us gap_max=1000us tol=0.100000 az=+0.0 el=+30.0 "
                   "cell=300,30 inhibit=0 cause=none map=799f9bdd394345e5 el_src=manual\n")
        r = ev.read_events(BOOT, board_uptime_ms=1000, path=self.path)
        self.assertEqual(r["source"], "ok")
        self.assertTrue(r["test_build"])
        got = [(e["kind"], e["title"], e["detail"], e["board_s"]) for e in reversed(r["events"])]
        self.assertEqual(got, [
            ("test-build", "Test build: elevation is manual", "start 45° · slew 30°/s", 0.0),
            ("test-el", "Test elevation set to 30°", "generation 1 · from 192.168.2.44", 0.1),
            ("test-el-refused", "Test elevation 95° refused: out-of-bounds", "target 30° · from 192.168.2.44", 0.2),
            ("test-el", "Test elevation set to -2.5°", "generation 2 · from 192.168.2.44", 0.3),
            ("test-el", "Test elevation set to 0°", "generation 3 · from 192.168.2.44", 0.4),
        ])
        self.assertEqual(r["cycle"], {"cyc_max_us": 40, "gap_max_us": 1000})   # STATUS still read

    def test_ext_source_events(self):
        """add-switchable-ext-source 3.1: the BENCH BUILD line (kernel, after the
        boot id) and the EXTSRC lines, as the firmware writes them."""
        self.write("00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)\n"
                   "00:00:00.97 kernel: BENCH BUILD: external encoder switchable (boot source sim)\n"
                   "00:00:01.00 safety: [    0.100000] EXTSRC refused: running source=sim from 192.168.2.44\n"
                   "00:00:01.10 safety: [    0.200000] EXTSRC source=real gen=1 from 192.168.2.44\n"
                   "00:00:01.20 safety: [    0.300000] EXTSRC refused: out-of-bounds source=real from 192.168.2.44\n"
                   "00:00:01.30 safety: [    0.400000] EXTSRC source=sim gen=2 from 192.168.2.44\n")
        r = ev.read_events(BOOT, board_uptime_ms=1000, path=self.path)
        self.assertEqual(r["source"], "ok")
        got = [(e["kind"], e["title"], e["detail"], e["board_s"]) for e in reversed(r["events"])]
        self.assertEqual(got, [
            ("ext-switch-build", "Bench build: external encoder switchable", "boot source: simulator", 0.0),
            ("ext-source-refused", "Encoder switch refused: running", "stays on the simulator · from 192.168.2.44", 0.1),
            ("ext-source", "External encoder switched to the real encoder", "switch 1 · from 192.168.2.44", 0.2),
            ("ext-source-refused", "Encoder switch refused: out-of-bounds",
             "stays on the real encoder · from 192.168.2.44", 0.3),
            ("ext-source", "External encoder switched to the simulator", "switch 2 · from 192.168.2.44", 0.4),
        ])

    def test_test_build_belongs_to_its_boot(self):
        """A TEST BUILD line before one boot does not mark the next boot."""
        self.write("00:00:00.91 kernel: TEST BUILD: elevation is manual (start +45.000 deg, slew 30.000 deg/s)\n"
                   "00:00:00.96 kernel: boot id 7DFC39CA (4 hardware random words, 9 samples)\n" + REAL)
        r = ev.read_events(BOOT, path=self.path)
        self.assertFalse(r["test_build"])
        self.assertNotIn("test-build", [e["kind"] for e in r["events"]])
        self.assertTrue(ev.read_events(0x7DFC39CA, path=self.path)["test_build"] is False)  # other boot
        self.write(REAL)
        self.assertFalse(ev.read_events(BOOT, path=self.path)["test_build"])

    def test_cycle_figures_from_status_line(self):
        self.write(REAL)
        r = ev.read_events(BOOT, path=self.path)
        self.assertEqual(r["cycle"], {"cyc_max_us": 163, "gap_max_us": 1000})
        self.assertIsNone(ev.read_events(0x7DFC39CA, path=self.path)["cycle"])   # other boot: nothing

    def test_status_diag_and_unknown_skipped(self):
        self.write(REAL)
        r = ev.read_events(BOOT, path=self.path)
        titles = " ".join(e["title"] for e in r["events"])
        self.assertNotIn("STATUS", titles)
        self.assertNotIn("diag", titles)
        self.assertNotIn("XSET", titles)

    def test_wall_clock_mapping(self):
        self.write(REAL)
        now = time.time()
        r = ev.read_events(BOOT, board_uptime_ms=40000, path=self.path, now=now)
        tol = [e for e in r["events"] if e["kind"] == "tolerance"][0]
        self.assertAlmostEqual(tol["time"], now - (40.0 - 19.168), places=3)

    def test_garbage_tolerated(self):
        self.write(b"\x00\xff\xfe garbage from a power cycle\n\x1b[0m", binary=True)
        self.write(REAL.encode(), mode="a", binary=True)
        self.write(b"\xff\xfe\n00:00:31.00 safety: [   30.0] TRIP discrepancy pos=150000\n", mode="a", binary=True)
        r = ev.read_events(BOOT, path=self.path)
        self.assertEqual(r["source"], "ok")
        self.assertEqual(r["events"][0]["title"], "Trip: discrepancy")
        self.assertEqual(len(r["events"]), 13)   # the 12 REAL events + the appended trip

    def test_only_current_boot(self):
        self.write(REAL + "00:00:00.96 kernel: boot id 7DFC39CA (4 hardware random words, 9 samples)\n"
                          "00:00:00.99 safety: [    0.000000] TRIP power-up pos=untrusted\n")
        r = ev.read_events(0x7DFC39CA, path=self.path)
        self.assertEqual(r["source"], "ok")
        self.assertEqual([e["title"] for e in r["events"]], ["Trip: power-up"])

    def test_other_boot(self):
        self.write(REAL)
        r = ev.read_events(0x7DFC39CA, path=self.path)
        self.assertEqual(r["source"], "other-boot")
        self.assertEqual(r["log_boot_id"], "257EF03A")
        self.assertEqual(r["events"], [])

    def test_missing(self):
        self.assertEqual(ev.read_events(BOOT, path=self.path)["source"], "missing")

    def test_not_updating(self):
        self.write(REAL)
        old = time.time() - 30
        os.utime(self.path, (old, old))
        r = ev.read_events(BOOT, path=self.path)
        self.assertEqual(r["source"], "not-updating")
        self.assertEqual(r["events"], [])

    def test_no_boot_line(self):
        self.write("00:00:20.16 safety: [   19.168000] TRIP power-up pos=untrusted\n")
        self.assertEqual(ev.read_events(BOOT, path=self.path)["source"], "no-boot-line")

    def test_boot_from_diag_when_start_line_scrolled_out(self):
        lines = REAL.splitlines()[1:]          # no start line in the tail
        self.write("\n".join(lines) + "\n")
        r = ev.read_events(BOOT, path=self.path)
        self.assertEqual(r["source"], "ok")
        self.assertEqual(r["log_boot_id"], "257EF03A")
        # a later diag line with another id is a boot boundary we missed
        self.write("00:00:10.99 kernel: diag: boot id 7DFC39CA, XSET forwarded 0, not applied 0\n"
                   "00:00:12.00 safety: [   11.000000] TRIP power-up pos=untrusted\n", mode="a")
        r = ev.read_events(0x7DFC39CA, path=self.path)
        self.assertEqual([e["title"] for e in r["events"]], ["Trip: power-up"])

    def test_newest_fifty(self):
        body = "".join(f"00:01:{i % 60:02d}.00 safety: [ {60 + i}.000000] TRIP discrepancy pos={i}\n"
                       for i in range(80))
        self.write(REAL + body)
        r = ev.read_events(BOOT, path=self.path)
        self.assertEqual(len(r["events"]), 50)
        self.assertEqual(r["events"][0]["detail"], "pos=79")

    def test_tail_only(self):
        filler = "00:00:40.00 safety: [   39.000000] STATUS running pos=1\n" * 20000   # ~1.1 MB
        self.write(REAL + filler)
        r = ev.read_events(BOOT, path=self.path, tail_bytes=512 * 1024)
        # the start line and early events are outside the tail: no boot id known
        self.assertEqual(r["source"], "no-boot-line")


if __name__ == "__main__":
    unittest.main()
