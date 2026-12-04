"""emmc_switch.py against the fake U-Boot (task 4.5).

Run: tools/.venv/bin/python -m unittest -v tests/tools/test_emmc_switch.py
"""
import io
import os
import shutil
import sys
import tempfile
import unittest
import zlib
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "host"))
sys.path.insert(0, HERE)

import emmc_switch                                    # noqa: E402
import flash                                          # noqa: E402
import serialmon                                      # noqa: E402
import uboot                                          # noqa: E402
from fake_uboot import FakeUBoot, _read, _write, image   # noqa: E402

A = image("SE-A")


def crc(b):
    return zlib.crc32(b) & 0xFFFFFFFF


class SwitchTest(unittest.TestCase):
    def setUp(self):
        p = mock.patch.object(serialmon, "_pace", lambda s: None)
        p.start()
        self.addCleanup(p.stop)
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.fs = os.path.join(self.tmp, "bootfs")
        self.board_dir = os.path.join(self.tmp, "docs", "board")
        os.makedirs(self.fs)
        _write(os.path.join(self.fs, "kernel_2712.img"), b"other" * 100)
        _write(os.path.join(self.fs, "safety-encoder.img"), A)
        self.board = FakeUBoot(self.fs)
        self.said = []

    def sw(self, may_set=True):
        mon = serialmon.Monitor(io.BytesIO(), name="switch")
        s = uboot.Session(self.board, mon, emmc_switch.make_guard(may_set))
        return emmc_switch.Switch(s, self.board_dir, say=self.said.append,
                                  ask_power_cycle=self.board.power_cycle, countdown_s=2, boot_s=2)

    def records(self):
        b = emmc_switch.parse_env(_read(os.path.join(self.board_dir, "uboot-env-before.txt")).decode())
        a = emmc_switch.parse_env(_read(os.path.join(self.board_dir, "uboot-env-after.txt")).decode())
        return b, a

    def test_switch_changes_exactly_two_settings_and_boots_by_itself(self):
        self.assertEqual(self.sw().switch(crc(A)), "SE-A")
        before, after = self.records()
        changed = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))
        self.assertEqual(changed, ["bootcmd", "web_enable"])
        self.assertEqual(after["bootcmd"], flash.BOOT_CMD)
        self.assertEqual(self.board.saved_env["web_enable"], "0")
        # the last boot: no TFTP or web loader request, and nobody stopped the countdown
        self.assertEqual(self.board.tftp_requests[-1:], ["test.img"])   # only from the first, unswitched boot
        sent = bytes(self.board.received).decode()
        self.assertNotIn("reset", sent.split())
        self.assertNotIn("ack", sent.split())

    def test_missing_command_stops_before_setenv(self):
        orig = self.board.c_help

        def no_mv(a):
            if a == ["mv"]:
                self.board.say("Unknown command 'mv' - try 'help'\n")
                return 1
            return orig(a)
        self.board.c_help = no_mv
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A))
        self.assertEqual(e.exception.step, "commands")
        self.assertFalse(any(l.startswith("setenv") for l in self.board.lines))
        self.assertFalse(os.path.exists(os.path.join(self.board_dir, "uboot-env-before.txt")))

    def test_image_not_matching_release_stops_before_setenv(self):
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A) ^ 1)
        self.assertEqual(e.exception.step, "image")
        self.assertFalse(any(l.startswith(("setenv", "saveenv")) for l in self.board.lines))

    def test_unflashed_board_stops(self):
        os.remove(os.path.join(self.fs, "safety-encoder.img"))
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A))
        self.assertIn("flash", e.exception.msg)

    def test_extra_changed_setting_is_reported(self):
        orig = self.board.c_saveenv

        def sneaky(a):
            self.board.env["bootdelay"] = "0"        # something else changed the environment
            return orig(a)
        self.board.c_saveenv = sneaky
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A))
        self.assertEqual(e.exception.step, "verify")
        self.assertIn("bootdelay", e.exception.msg)

    def test_revert_restores_both_values(self):
        self.sw().switch(crc(A))
        self.sw().revert()
        self.assertEqual(self.board.saved_env["bootcmd"], "run circle_boot_tftp")
        self.assertEqual(self.board.saved_env["web_enable"], "1")

    def test_check_detects_a_changed_bootcmd_and_sets_nothing(self):
        self.sw().switch(crc(A))
        self.sw(may_set=False).check()                       # as recorded: fine
        self.board.saved_env["bootcmd"] = "run circle_boot_tftp"   # another project changed it
        n = len(self.board.lines)
        with self.assertRaises(uboot.UBootError) as e:
            self.sw(may_set=False).check()
        self.assertEqual(e.exception.step, "check")
        self.assertIn("bootcmd", e.exception.msg)
        self.assertFalse(any(l.startswith(("setenv", "saveenv")) for l in self.board.lines[n:]))

    def test_check_mode_guard_refuses_setenv(self):
        g = emmc_switch.make_guard(False)
        for cmd in ("setenv bootcmd x", "saveenv", "fatwrite mmc 0:1 0x1 safety-encoder.img 1", "reset"):
            with self.assertRaises(uboot.UBootError, msg=cmd):
                g(cmd)
        with self.assertRaises(uboot.UBootError):
            emmc_switch.make_guard(True)("setenv bootdelay 0")

    def test_second_switch_refused(self):
        self.sw().switch(crc(A))
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A))
        self.assertEqual(e.exception.step, "record")

    def test_no_secret_lines_saved(self):
        self.board.env["tol_key"] = "deadbeef"
        self.board.saved_env["tol_key"] = "deadbeef"
        with self.assertRaises(uboot.UBootError) as e:
            self.sw().switch(crc(A))
        self.assertEqual(e.exception.step, "record")
        self.assertFalse(os.path.exists(os.path.join(self.board_dir, "uboot-env-before.txt")))


if __name__ == "__main__":
    unittest.main()
