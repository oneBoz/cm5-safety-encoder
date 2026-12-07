"""flash.py and the U-Boot session against the fake U-Boot (tasks 4.2-4.4).

Run: tools/.venv/bin/python -m unittest -v tests/tools/test_flash.py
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
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "host"))
sys.path.insert(0, HERE)

import fake_uboot                                    # noqa: E402
import flash                                         # noqa: E402
import serialmon                                     # noqa: E402
import tftpd                                         # noqa: E402
import uboot                                         # noqa: E402
from fake_uboot import FakeUBoot, _read, _write, image   # noqa: E402

OTHERS = {"kernel_2712.img": b"other project kernel" * 1000,
          "k.img": b"someone else's image" * 500,
          "u-boot.bin": b"u-boot" * 3000,
          "config.txt": b"[pi5]\nkernel=u-boot.bin\n"}


def crc(b):
    return zlib.crc32(b) & 0xFFFFFFFF


class Bench:
    """A fake board, a one-file TFTP server on localhost and a Flasher."""

    def __init__(self, tc, data=None, build_id="SE-T1"):
        self.tmp = tempfile.mkdtemp()
        tc.addCleanup(shutil.rmtree, self.tmp, True)
        self.fs = os.path.join(self.tmp, "bootfs")
        self.srv_dir = os.path.join(self.tmp, "srv")
        os.makedirs(self.fs)
        os.makedirs(self.srv_dir)
        for n, b in OTHERS.items():
            _write(os.path.join(self.fs, n), b)
        self.server = None
        self.board = FakeUBoot(self.fs)
        self.log = io.BytesIO()
        self.said = []
        self.mon = serialmon.Monitor(self.log, name="flash")
        self.session = uboot.Session(self.board, self.mon, flash.guard)
        self.fl = flash.Flasher(self.session, say=self.said.append,
                                ask_power_cycle=self.board.power_cycle,
                                countdown_s=2, boot_s=2)
        tc.addCleanup(self.stop_server)

    def serve(self, data):
        name = f"flash-{crc(data):08x}.img"
        _write(os.path.join(self.srv_dir, name), data)
        self.stop_server()
        self.server = tftpd.OneFileServer(self.srv_dir, name, bind="127.0.0.1", port=0).start()
        self.board.tftp_addr = ("127.0.0.1", self.server.port)
        return name

    def stop_server(self):
        if self.server:
            self.server.stop()
            self.server = None

    def flash(self, data, build_id):
        name = self.serve(data)
        try:
            return self.fl.flash(data, build_id, name)
        finally:
            self.stop_server()

    def files(self):
        return {n: _read(os.path.join(self.fs, n)) for n in os.listdir(self.fs)}

    def others_unchanged(self, tc):
        f = self.files()
        for n, b in OTHERS.items():
            tc.assertEqual(crc(f[n]), crc(b), n)


def fast_pace():
    return mock.patch.object(serialmon, "_pace", lambda s: None)


class FakeUBootTest(unittest.TestCase):
    """Task 4.2: the fake behaves like the board's U-Boot as read on 2026-12-04."""

    def setUp(self):
        self.p = fast_pace()
        self.p.start()
        self.addCleanup(self.p.stop)
        self.b = Bench(self)

    def prompt(self):
        self.b.board.power_cycle()
        self.b.session.catch_countdown(2)

    def test_countdown_stops_on_a_key_and_nothing_sent_before(self):
        self.prompt()
        self.assertEqual(self.b.board.state, "prompt")
        self.assertEqual(bytes(self.b.board.received), b" ")

    def test_countdown_expires_into_bootcmd(self):
        board = self.b.board
        board.power_cycle()
        out = b""
        for _ in range(200):
            out += board.read()
        self.assertIn(b"Filename 'k.img'", out)          # bootcmd = run circle_boot_tftp
        self.assertTrue(out.endswith(b"U-Boot> "))       # no server: back at the prompt
        self.assertEqual(board.state, "prompt")

    def test_file_commands(self):
        self.prompt()
        s = self.b.session
        rc, _ = s.run_rc("fatload mmc 0:1 0x4000000 k.img")
        self.assertEqual(rc, 0)
        self.assertEqual(s.crc32(0x4000000, len(OTHERS["k.img"]), "t"), crc(OTHERS["k.img"]))
        self.assertEqual(s.fatls()["k.img"], len(OTHERS["k.img"]))
        rc, out = s.run_rc("fatload mmc 0:1 0x4000000 safety-encoder.img")
        self.assertEqual((rc, "Failed to load" in out), (1, True))

    def test_mv_replaces_silently_and_rm_reports_missing(self):
        self.prompt()
        s, fs = self.b.session, self.b.fs
        _write(os.path.join(fs, "safety-encoder.a"), b"A")
        _write(os.path.join(fs, "safety-encoder.b"), b"BB")
        self.assertEqual(s.run_rc("mv mmc 0:1 safety-encoder.a safety-encoder.b")[0], 0)
        self.assertEqual(_read(os.path.join(fs, "safety-encoder.b")), b"A")
        self.assertEqual(s.run_rc("mv mmc 0:1 safety-encoder.x safety-encoder.y")[0], 1)
        rc, out = s.run_rc("rm mmc 0:1 safety-encoder.x")
        self.assertEqual(rc, 1)
        self.assertIn("doesn't exist", out)

    def test_if_else(self):
        self.prompt()
        out = self.b.session.run("if fatload mmc 0:1 0x4000000 nothere; then echo yes; else echo no; fi")
        self.assertIn("no", out.split("\n"))

    def test_unknown_command(self):
        self.prompt()
        self.assertFalse(self.b.session.has_command("hash"))
        self.assertTrue(self.b.session.has_command("fatwrite"))

    def test_power_loss_leaves_half_a_file_and_silence(self):
        self.prompt()
        board = self.b.board
        board.ram[0x1000000] = b"x" * 1000
        board.faults["power_loss_at"] = "fatwrite"
        with self.assertRaises(uboot.UBootError):
            self.b.session.run("fatwrite mmc 0:1 0x1000000 safety-encoder.new 3e8", timeout=0.5)
        self.assertEqual(len(self.b.files()["safety-encoder.new"]), 500)
        self.assertEqual(board.state, "dead")


class FlashTest(unittest.TestCase):
    """Task 4.3."""

    def setUp(self):
        self.p = fast_pace()
        self.p.start()
        self.addCleanup(self.p.stop)
        self.b = Bench(self)
        self.A, self.B = image("SE-A"), image("SE-B", 310000)

    def test_flash_then_flash_again(self):
        b = self.b
        self.assertEqual(b.flash(self.A, "SE-A"), "SE-A")
        f = b.files()
        self.assertEqual(f["safety-encoder.img"], self.A)
        self.assertNotIn("safety-encoder.prev", f)           # first flash: nothing to keep
        self.assertFalse(any("mv mmc 0:1 safety-encoder.img" in l for l in b.board.lines))

        self.assertEqual(b.flash(self.B, "SE-B"), "SE-B")
        f = b.files()
        self.assertEqual(f["safety-encoder.img"], self.B)
        self.assertEqual(f["safety-encoder.prev"], self.A)
        self.assertNotIn("safety-encoder.new", f)
        self.assertEqual(b.board.boots, ["SE-A", "SE-B"])
        b.others_unchanged(self)

    def test_steps_in_order_and_nothing_forbidden_sent(self):
        b = self.b
        b.flash(self.A, "SE-A")
        verbs = [l.split()[0] for l in b.board.lines]
        order = [verbs.index(v) for v in ("fatls", "usb", "tftp", "crc32", "fatwrite", "fatload", "mv", "if")]
        self.assertEqual(order, sorted(order))
        sent = bytes(b.board.received).decode()
        for word in ("ack", "reset", "setenv", "saveenv"):
            self.assertNotIn(word, sent.split(), word)
        self.assertEqual(bytes(b.board.received_before_countdown), b"")
        self.assertTrue(any("bootcircle 0x80000" in l and "fatload mmc 0:1 0x80000 safety-encoder.img" in l
                            for l in b.board.lines))
        for l in b.board.lines:                               # never loaded to the run address unverified
            if l.startswith("tftp"):
                self.assertIn("0x1000000", l)

    def test_switched_board_starts_usb_before_tftp(self):
        # 2026-12-07: after emmc_switch (web_enable=0) the preboot no longer
        # starts USB, and tftp failed at once with rc=1 and no output.
        b = self.b
        b.board.saved_env["web_enable"] = "0"
        b.flash(self.A, "SE-A")
        self.assertEqual(b.board.boots, ["SE-A"])
        b.others_unchanged(self)

    def test_first_tftp_arp_miss_is_retried(self):
        # 2026-12-07: right after "usb start" the first tftp hit
        # "ARP Retry count exceeded"; a second attempt is only a RAM load.
        b = self.b
        b.board.saved_env["web_enable"] = "0"
        b.board.faults["arp_first"] = True
        b.flash(self.A, "SE-A")
        self.assertEqual(b.board.boots, ["SE-A"])
        self.assertEqual(sum(l.startswith("tftp") for l in b.board.lines), 2)
        b.others_unchanged(self)

    def test_wrong_build_id_stops(self):
        with self.assertRaises(uboot.UBootError) as e:
            self.b.flash(self.A, "SE-OTHER")
        self.assertEqual(e.exception.step, "boot")

    def test_cut_transfer_stops_before_any_write(self):
        b = self.b
        b.flash(self.A, "SE-A")
        b.board.faults["cut_tftp"] = True
        with self.assertRaises(uboot.UBootError) as e:
            b.flash(self.B, "SE-B")
        self.assertEqual(e.exception.step, "TFTP transfer")
        self.assertEqual(b.files()["safety-encoder.img"], self.A)
        self.assertEqual(sum(l.startswith("fatwrite") for l in b.board.lines), 1)   # only the first flash's

    def test_corrupted_transfer_stops_before_any_write(self):
        b = self.b
        b.board.faults["corrupt_ram"] = True
        with self.assertRaises(uboot.UBootError) as e:
            b.flash(self.A, "SE-A")
        self.assertEqual(e.exception.step, "TFTP CRC-32")
        self.assertFalse(any(l.startswith("fatwrite") for l in b.board.lines))

    def test_readback_mismatch_removes_new_and_keeps_img(self):
        b = self.b
        b.flash(self.A, "SE-A")
        b.board.faults["readback_wrong"] = "safety-encoder.new"
        with self.assertRaises(uboot.UBootError) as e:
            b.flash(self.B, "SE-B")
        self.assertEqual(e.exception.step, "read back new image")
        f = b.files()
        self.assertEqual(f["safety-encoder.img"], self.A)
        self.assertNotIn("safety-encoder.new", f)
        self.assertEqual(b.board.boots, ["SE-A"])            # the new image was not booted

    def test_no_countdown_sends_nothing(self):
        b = self.b
        b.board.faults["no_countdown"] = True
        with self.assertRaises(uboot.UBootError) as e:
            b.flash(self.A, "SE-A")
        self.assertEqual(e.exception.step, "U-Boot countdown")
        self.assertEqual(bytes(b.board.received), b"")

    def test_interrupted_rename_is_reported_and_completed(self):
        b = self.b
        b.flash(self.A, "SE-A")
        b.flash(self.B, "SE-B")
        b.board.faults["power_loss_at"] = "mv mmc 0:1 safety-encoder.new"
        C = image("SE-C")
        with self.assertRaises(uboot.UBootError):
            b.flash(C, "SE-C")
        f = b.files()
        self.assertNotIn("safety-encoder.img", f)            # the window between the renames
        self.assertEqual(f["safety-encoder.prev"], self.B)
        # Switched bootcmd: with no .img the board stops at the prompt.
        b.board.faults.clear()
        b.board.saved_env["bootcmd"] = flash.BOOT_CMD
        self.assertEqual(b.flash(C, "SE-C"), "SE-C")
        self.assertTrue(any("interrupted" in s for s in b.said))
        self.assertEqual(b.files()["safety-encoder.img"], C)
        b.others_unchanged(self)

    def test_guard_refuses_other_files_and_commands(self):
        b = self.b
        b.board.power_cycle()
        b.session.catch_countdown(2)
        before = list(b.board.lines)
        for cmd in ("rm mmc 0:1 kernel_2712.img", "fatwrite mmc 0:1 0x1000000 k.img 10",
                    "mv mmc 0:1 safety-encoder.img u-boot.bin", "setenv bootcmd x", "saveenv",
                    "reset", "ack", "fatls mmc 0:1 /; reset", "usb reset", "usb stop"):
            with self.assertRaises(uboot.UBootError, msg=cmd):
                b.session.run(cmd)
        self.assertEqual(b.board.lines, before)

    def test_server_serves_only_its_file_and_closes(self):
        b = self.b
        b.serve(self.A)
        b.board.power_cycle()
        b.session.catch_countdown(2)
        rc, _ = b.session.run_rc("tftp 0x1000000 k.img", timeout=10)
        self.assertEqual(rc, 1)
        sock = b.server.sock
        b.stop_server()
        self.assertEqual(sock.fileno(), -1)


class MainTest(unittest.TestCase):
    """flash.py's command line: what happens before the board is touched."""

    def make_release(self, data, build_id="SE-R1", bad_sum=False):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d, True)
        _write(os.path.join(d, "k.img"), data)
        import hashlib
        h = hashlib.sha256(data + (b"x" if bad_sum else b"")).hexdigest()
        _write(os.path.join(d, "SHA256SUMS"), f"{h}  k.img\n".encode())
        _write(os.path.join(d, "RELEASE.txt"), f"build id: {build_id}\nbuilt: now\n".encode())
        return d

    def test_release_loads(self):
        d = self.make_release(image("SE-R1"))
        data, bid = flash.load_release(d)
        self.assertEqual(bid, "SE-R1")

    def test_bad_sha_stops_before_port_and_server(self):
        d = self.make_release(image("SE-R1"), bad_sum=True)
        with mock.patch.object(flash, "open_probe", side_effect=AssertionError("port opened")), \
             mock.patch.object(flash.tftpd, "OneFileServer", side_effect=AssertionError("server started")):
            self.assertEqual(flash.main(["--release", d, "--log", os.path.join(d, "log")]), 1)

    def test_port_busy_stops_before_server(self):
        d = self.make_release(image("SE-R1"))
        busy = uboot.UBootError("serial port", "cannot open COM7: in use by another program?")
        with mock.patch.object(flash, "open_probe", side_effect=busy), \
             mock.patch.object(flash.tftpd, "OneFileServer", side_effect=AssertionError("server started")):
            self.assertEqual(flash.main(["--release", d, "--log", os.path.join(d, "log")]), 1)

    def test_mac_guide_section_7_flash(self):
        """Task 2.5: setup-mac.md §7 word for word against the fake board: a release
        folder packaged as §7 does (several files in SHA256SUMS), then
        `flash.py --release "$REL"`; it ends with DONE and the release's build ID."""
        import hashlib
        rel = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, rel, True)
        data = image("SE-0.2.0")
        files = {"k.img": data, "source.zip": b"PK\x05\x06" + b"\0" * 18, "COMMIT": b"0123abcd\n",
                 "RELEASE.txt": b"build id: SE-0.2.0\nbuilt:    2026-12-04 10:00\ncommit:   0123abcd\n"}
        for n, b in files.items():
            _write(os.path.join(rel, n), b)
        sums = "".join(f"{hashlib.sha256(files[n]).hexdigest()}  {n}\n" for n in sorted(files))
        _write(os.path.join(rel, "SHA256SUMS"), sums.encode())

        fs = os.path.join(rel, "..", os.path.basename(rel) + "-bootfs")
        os.makedirs(fs)
        self.addCleanup(shutil.rmtree, fs, True)
        for n, b in OTHERS.items():
            _write(os.path.join(fs, n), b)
        board = FakeUBoot(fs)
        real_server, real_flasher = tftpd.OneFileServer, flash.Flasher

        def server(root, name, bind, port=69):            # localhost, any port, and tell the board
            s = real_server(root, name, bind="127.0.0.1", port=0)
            board.tftp_addr = ("127.0.0.1", s.port)
            return s

        def flasher(session, countdown_s):                 # the "power-cycle now" prompt cycles the fake
            return real_flasher(session, say=lambda *_: None, ask_power_cycle=board.power_cycle,
                                countdown_s=2, boot_s=2)

        with fast_pace(), \
             mock.patch.object(flash, "open_probe", return_value=("fake", board)), \
             mock.patch.object(flash.tftpd, "OneFileServer", server), \
             mock.patch.object(flash, "Flasher", flasher), \
             mock.patch("sys.stdout", new_callable=io.StringIO) as out:
            rc = flash.main(["--release", rel, "--log", os.path.join(fs, "..", "flash.log")])
        self.addCleanup(lambda: os.path.exists(os.path.join(fs, "..", "flash.log"))
                        and os.remove(os.path.join(fs, "..", "flash.log")))
        self.assertEqual(rc, 0, out.getvalue())
        self.assertIn("DONE: the board runs SE-0.2.0", out.getvalue())
        self.assertEqual(_read(os.path.join(fs, "safety-encoder.img")), data)
        for n, b in OTHERS.items():
            self.assertEqual(_read(os.path.join(fs, n)), b, n)

    def test_real_port_busy_message(self):
        with mock.patch.object(uboot.serialmon, "find_port", return_value="COM7"), \
             mock.patch.object(uboot.serial, "Serial", side_effect=uboot.serial.SerialException("busy")):
            with self.assertRaises(uboot.UBootError) as e:
                uboot.open_probe(None)
        self.assertIn("Stop the serial monitor", e.exception.msg)


class RollbackTest(unittest.TestCase):
    """Task 4.4."""

    def setUp(self):
        self.p = fast_pace()
        self.p.start()
        self.addCleanup(self.p.stop)
        self.b = Bench(self)
        self.A, self.B = image("SE-A"), image("SE-B", 310000)

    def test_rollback_swaps_and_swaps_back(self):
        b = self.b
        b.flash(self.A, "SE-A")
        b.flash(self.B, "SE-B")
        self.assertEqual(b.fl.rollback(), "SE-A")
        f = b.files()
        self.assertEqual((f["safety-encoder.img"], f["safety-encoder.prev"]), (self.A, self.B))
        self.assertEqual(b.fl.rollback(), "SE-B")
        f = b.files()
        self.assertEqual((f["safety-encoder.img"], f["safety-encoder.prev"]), (self.B, self.A))
        b.others_unchanged(self)

    def test_no_previous_image(self):
        b = self.b
        b.flash(self.A, "SE-A")
        with self.assertRaises(uboot.UBootError) as e:
            b.fl.rollback()
        self.assertEqual(e.exception.step, "rollback")
        self.assertEqual(b.files()["safety-encoder.img"], self.A)

    def test_rollback_readback_mismatch_stops_before_boot(self):
        b = self.b
        b.flash(self.A, "SE-A")
        b.flash(self.B, "SE-B")
        b.board.faults["readback_wrong"] = "safety-encoder.img"
        with self.assertRaises(uboot.UBootError) as e:
            b.fl.rollback()
        self.assertEqual(e.exception.step, "read back restored image")
        self.assertEqual(b.board.boots, ["SE-A", "SE-B"])


if __name__ == "__main__":
    unittest.main()
