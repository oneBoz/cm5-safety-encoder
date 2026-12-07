#!/usr/bin/env python3
"""Flash a release onto the CM5's eMMC, or roll back to the previous image.

The board boots safety-encoder.img from its eMMC (mmc 0:1). This script is the
only way that file changes (design D10 of add-station-setup-guides):

  1. check the release's SHA-256 (before the board is touched);
  2. open the Debug Probe (stop the serial monitor first) and serve the image,
     only it, over TFTP as flash-<sha8>.img;
  3. you power-cycle the board; the script stops U-Boot's countdown;
  4. start USB (the boot cable's adapter), tftp the image to 0x1000000 and
     check its size and CRC-32;
  5. write it as safety-encoder.new, read it back, check the CRC-32;
  6. rename: safety-encoder.img -> .prev, .new -> .img; read back again;
  7. boot it and wait for its build ID and `TRIP power-up`.

Any mismatch stops with the step named. Until step 6, safety-encoder.img is
untouched. Only files named safety-encoder.* are ever written, renamed or
removed: the boot partition is shared with other projects. The script never
sends ack, reset, setenv or saveenv.

  flash.py --release ../releases/SE-0.2.0        Windows: py tools\\host\\flash.py --release ...
  flash.py --image ../tftpboot/k.img --build-id SE-0.2.0     (Mac bench work)
  flash.py --rollback

Exit status: 0 done, 1 stopped (the message names the step), 2 usage.
"""
import argparse
import hashlib
import os
import re
import sys
import tempfile
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serialmon                                        # noqa: E402
import tftpd                                            # noqa: E402
from uboot import EMMC, Session, UBootError, open_probe  # noqa: E402

PREFIX = "safety-encoder."
IMG, PREV, NEW = PREFIX + "img", PREFIX + "prev", PREFIX + "new"
LOAD_ADDR, CHECK_ADDR, RUN_ADDR = 0x1000000, 0x4000000, 0x80000
TFTP_ATTEMPTS = 3
BOOT_CMD = f"if fatload {EMMC} {RUN_ADDR:#x} {IMG}; then bootcircle {RUN_ADDR:#x}; fi"
ALLOWED = {"help", "fatls", "usb", "tftp", "crc32", "fatwrite", "fatload", "mv", "rm", "echo", "bootcircle"}
FILE_ARG = {"fatwrite": [4], "mv": [3, 4], "rm": [3]}   # word positions of file names: fatwrite mmc 0:1 <addr> <name>


def guard(cmd):
    """Only the fixed command list; every file written, renamed or removed is ours."""
    for stmt in cmd.split(";"):
        argv = stmt.split()
        while argv and argv[0] in ("if", "then", "else", "fi"):
            argv = argv[1:]
        if not argv:
            continue
        if argv[0] not in ALLOWED:
            raise UBootError("guard", f"refusing to send {argv[0]!r}: not in flash.py's command list")
        if argv[0] == "usb" and argv[1:] != ["start"]:
            raise UBootError("guard", f"refusing to send {stmt.strip()!r}: only 'usb start'")
        for i in FILE_ARG.get(argv[0], []):
            if i >= len(argv) or not argv[i].startswith(PREFIX):
                raise UBootError("guard", f"refusing to touch {argv[i] if i < len(argv) else '?'!r}: "
                                          f"only {PREFIX}* files are ours")


# -- the release ------------------------------------------------------------------
def load_release(folder):
    """(image bytes, build ID) of a release folder, after checking SHA256SUMS."""
    img_path = os.path.join(folder, "k.img")
    sums = os.path.join(folder, "SHA256SUMS")
    notes = os.path.join(folder, "RELEASE.txt")
    for p in (img_path, sums, notes):
        if not os.path.isfile(p):
            raise UBootError("release", f"missing {p}")
    with open(img_path, "rb") as f:
        data = f.read()
    with open(sums, encoding="utf-8", errors="replace") as f:
        sum_lines = f.read().splitlines()
    with open(notes, encoding="utf-8") as f:
        notes_text = f.read()
    want = None
    for line in sum_lines:
        parts = line.split()
        if len(parts) == 2 and parts[1].lstrip("*") == "k.img":
            want = parts[0].lower()
    if want is None:
        raise UBootError("release", "SHA256SUMS has no line for k.img")
    got = hashlib.sha256(data).hexdigest()
    if got != want:
        raise UBootError("release", f"k.img SHA-256 {got} does not match SHA256SUMS {want}: "
                                    "copy the release again")
    m = re.search(r"^build id:\s*(\S+)", notes_text, re.M)
    if not m:
        raise UBootError("release", "RELEASE.txt has no 'build id:' line")
    return data, m.group(1)


# -- the flash --------------------------------------------------------------------
class Flasher:
    def __init__(self, session, say=print, ask_power_cycle=None,
                 countdown_s=60.0, boot_s=30.0):
        self.s = session
        self.say = say
        self.ask_power_cycle = ask_power_cycle or (lambda: say(
            "\n>>> Power-cycle the CM5 now (switch it off, then on). Waiting for U-Boot...\n"))
        self.countdown_s, self.boot_s = countdown_s, boot_s

    def step(self, text):
        self.say(f"  - {text}")
        self.s.mon.note(f"step: {text}")

    def _ours(self):
        files = self.s.fatls()
        return {n: files[n] for n in (IMG, PREV, NEW) if n in files}

    def _report_leftovers(self, ours):
        if NEW in ours and IMG not in ours:
            self.say(f"  ! found {NEW} without {IMG}: an earlier flash was interrupted "
                     "between its renames; this run completes it")
        elif NEW in ours:
            self.say(f"  ! found a leftover {NEW} from an interrupted flash; it will be replaced")
        if IMG not in ours and PREV in ours and NEW not in ours:
            self.say(f"  ! found {PREV} without {IMG}: an earlier rename was interrupted")

    def _readback(self, name, crc, size, step):
        rc, out = self.s.run_rc(f"fatload {EMMC} {CHECK_ADDR:#x} {name}", step=step)
        if rc != 0:
            raise UBootError(step, f"cannot read {name} back: {out.strip()}")
        m = re.search(r"(\d+) bytes read", out)
        if not m or int(m.group(1)) != size:
            raise UBootError(step, f"{name} read back as {m.group(1) if m else '?'} bytes, expected {size}")
        got = self.s.crc32(CHECK_ADDR, size, step)
        if got != crc:
            raise UBootError(step, f"{name} read back with CRC-32 {got:08x}, expected {crc:08x}")

    def _mv(self, a, b, step):
        rc, out = self.s.run_rc(f"mv {EMMC} {a} {b}", step=step)
        if rc != 0:
            raise UBootError(step, f"mv {a} {b} failed: {out.strip()}")

    def _boot(self, expect_id):
        self.step("boot it from the eMMC")
        self.s.check(BOOT_CMD)
        self.s.mon.note(f"send: {BOOT_CMD}")
        self.s.at_prompt = False
        self.s.buf = b""
        self.s.mon.send_line(BOOT_CMD.encode())
        got = self.s.wait_for(b"TRIP power-up", self.boot_s, "boot")
        m = re.search(rb"safety-encoder (\S+), built", got)
        seen = m.group(1).decode() if m else None
        if seen is None:
            raise UBootError("boot", "no build ID before TRIP power-up")
        if expect_id is not None and seen != expect_id:
            raise UBootError("boot", f"the board runs {seen}, expected {expect_id}")
        return seen

    def flash(self, data, build_id, tftp_name):
        size, crc = len(data), zlib.crc32(data) & 0xFFFFFFFF
        self.ask_power_cycle()
        self.s.catch_countdown(self.countdown_s)
        self.step("at the U-Boot prompt")
        ours = self._ours()
        self._report_leftovers(ours)

        self.step(f"TFTP {tftp_name} into RAM at {LOAD_ADDR:#x}")
        # The USB Ethernet adapter only exists once USB is started. U-Boot's
        # preboot does that only while web_enable=1; a board switched to eMMC
        # boot (web_enable=0) has no network until this. Harmless if started.
        rc, out = self.s.run_rc("usb start", timeout=30, step="start USB")
        if rc != 0:
            raise UBootError("start USB", "usb start failed", out.encode()[-400:])
        # A freshly started adapter (and the station's port, which renegotiates
        # with it) can miss the first ARP exchanges: retry. Only RAM is written.
        for _ in range(TFTP_ATTEMPTS):
            rc, out = self.s.run_rc(f"tftp {LOAD_ADDR:#x} {tftp_name}", timeout=60, step="TFTP transfer")
            if rc == 0:
                break
        m = re.search(r"Bytes transferred = (\d+)", out)
        if rc != 0 or not m:
            raise UBootError("TFTP transfer", "the transfer failed (boot cable in the USB adapter? "
                                              "firewall allows UDP 69?)", out.encode()[-400:])
        if int(m.group(1)) != size:
            raise UBootError("TFTP transfer", f"{m.group(1)} bytes arrived, expected {size}")
        got = self.s.crc32(LOAD_ADDR, size, "TFTP CRC-32")
        if got != crc:
            raise UBootError("TFTP CRC-32", f"CRC-32 in RAM {got:08x}, expected {crc:08x}")

        self.step(f"write {NEW} and read it back")
        rc, out = self.s.run_rc(f"fatwrite {EMMC} {LOAD_ADDR:#x} {NEW} {size:x}", timeout=30,
                                step="write new image")
        if rc != 0:
            raise UBootError("write new image", f"fatwrite failed: {out.strip()}")
        try:
            self._readback(NEW, crc, size, "read back new image")
        except UBootError:
            self.s.run_rc(f"rm {EMMC} {NEW}", step="remove bad new image")
            raise

        self.step(f"rename: {IMG} -> {PREV}, {NEW} -> {IMG}")
        if IMG in ours:
            self._mv(IMG, PREV, "keep previous image")
        self._mv(NEW, IMG, "install new image")
        self._readback(IMG, crc, size, "read back installed image")

        seen = self._boot(build_id)
        self.step(f"the board runs {seen} and is tripped (power-up); it needs ack to run")
        return seen

    def rollback(self):
        self.ask_power_cycle()
        self.s.catch_countdown(self.countdown_s)
        self.step("at the U-Boot prompt")
        ours = self._ours()
        self._report_leftovers(ours)
        if PREV not in ours:
            raise UBootError("rollback", f"no {PREV} on the eMMC: nothing to roll back to")
        size = ours[PREV]
        rc, out = self.s.run_rc(f"fatload {EMMC} {CHECK_ADDR:#x} {PREV}", step="read previous image")
        if rc != 0:
            raise UBootError("read previous image", out.strip())
        crc = self.s.crc32(CHECK_ADDR, size, "read previous image")

        self.step(f"swap {IMG} and {PREV}")
        if IMG in ours:
            self._mv(IMG, NEW, "swap: set aside current image")
            self._mv(PREV, IMG, "swap: restore previous image")
            self._mv(NEW, PREV, "swap: keep current as previous")
        else:
            self._mv(PREV, IMG, "restore previous image")
        self._readback(IMG, crc, size, "read back restored image")
        seen = self._boot(None)
        self.step(f"the board runs {seen} and is tripped (power-up); it needs ack to run")
        return seen


def main(argv=None):
    here = os.path.dirname(os.path.abspath(__file__))
    run = os.path.normpath(os.path.join(here, "..", "..", "..", "run"))
    ap = argparse.ArgumentParser(description="Flash a release onto the CM5's eMMC, or roll back.")
    what = ap.add_mutually_exclusive_group(required=True)
    what.add_argument("--release", help="release folder (k.img, SHA256SUMS, RELEASE.txt)")
    what.add_argument("--image", help="an image without a release folder (bench work); needs --build-id")
    what.add_argument("--rollback", action="store_true", help=f"swap {IMG} and {PREV}")
    ap.add_argument("--build-id", help="the build ID the --image reports")
    ap.add_argument("--port", default=None, help="serial port; default: the Debug Probe, by USB ID")
    ap.add_argument("--log", default=os.path.join(run, "serial.log"))
    ap.add_argument("--bind", default="0.0.0.0", help="TFTP listen address")
    ap.add_argument("--wait", type=float, default=60.0,
                    help="seconds to wait for the power cycle (U-Boot's countdown); default 60")
    args = ap.parse_args(argv)
    if args.image and not args.build_id:
        ap.error("--image needs --build-id")

    try:
        data = build_id = None
        if args.release:
            data, build_id = load_release(args.release)
            print(f"release {build_id}: SHA-256 OK ({len(data)} bytes)")
        elif args.image:
            with open(args.image, "rb") as f:
                data, build_id = f.read(), args.build_id
        port, ser = open_probe(args.port)
    except UBootError as e:
        print(f"STOP at {e.step}: {e.msg}", file=sys.stderr)
        return 1

    os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
    with open(args.log, "ab", buffering=0) as log, tempfile.TemporaryDirectory() as tmp:
        mon = serialmon.Monitor(log, name="flash")
        mon.note(f"start, port {port}")
        session = Session(ser, mon, guard)
        fl = Flasher(session, countdown_s=args.wait)
        server = None
        try:
            if args.rollback:
                print("rollback:")
                seen = fl.rollback()
            else:
                name = f"flash-{hashlib.sha256(data).hexdigest()[:8]}.img"
                with open(os.path.join(tmp, name), "wb") as f:
                    f.write(data)
                try:
                    server = tftpd.OneFileServer(tmp, name, bind=args.bind).start()
                except OSError as e:
                    raise UBootError("TFTP server", f"cannot listen on UDP 69: {e} "
                                                    "(is tftpd.py still running? stop it)")
                print(f"flash {build_id}:")
                seen = fl.flash(data, build_id, name)
            mon.note(f"done, the board runs {seen}")
            print(f"\nDONE: the board runs {seen}. Restart the serial monitor, then check and ack.")
            return 0
        except UBootError as e:
            mon.note(f"STOP at {e.step}: {e.msg}")
            print(f"\nSTOP at {e.step}: {e.msg}", file=sys.stderr)
            if e.tail:
                print("last lines from the board:\n" + e.tail.decode(errors="replace"), file=sys.stderr)
            return 1
        finally:
            if server:
                server.stop()
            try:
                ser.close()
            except Exception:
                pass


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("\ninterrupted", file=sys.stderr)
        sys.exit(1)
