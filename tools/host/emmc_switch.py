#!/usr/bin/env python3
"""Switch the CM5's autoboot from TFTP to the eMMC, once; revert it; or check it.

Design D9 of add-station-setup-guides. The board is shared with other
projects: make the switch only after they have agreed, because it changes how
the board autoboots for everyone. It changes exactly two U-Boot settings:

  bootcmd    = if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi
  web_enable = 0

and records the full `printenv` before and after in docs/board/, so the board's
settings stay recorded in the repo. Stop the serial monitor first.

  emmc_switch.py --release ../releases/SE-0.2.0   the switch (after flash.py)
  emmc_switch.py --check                          read-only: still switched?
  emmc_switch.py --revert                         back to the recorded settings

Never sends reset, ack, or any setenv other than those two settings.
Exit status: 0 done, 1 stopped or check failed, 2 usage.
"""
import argparse
import os
import re
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash                                              # noqa: E402
import serialmon                                          # noqa: E402
from uboot import EMMC, Session, UBootError, open_probe   # noqa: E402

TARGET = {"bootcmd": flash.BOOT_CMD, "web_enable": "0"}
NEEDED = ("fatwrite", "crc32", "mv", "rm")
# Set by U-Boot on every load (our image check uses fatload). saveenv would store
# them, so they are put back to their recorded values first: the saved settings
# then differ in exactly the two TARGET settings.
TRANSIENT = ("filesize", "fileaddr")
READ_ONLY = {"help", "printenv", "fatls", "fatload", "crc32", "echo", "run"}


def make_guard(may_set):
    def guard(cmd):
        stripped = cmd.strip()
        if stripped.startswith("setenv "):
            name = stripped.split()[1]
            if not may_set or name not in set(TARGET) | set(TRANSIENT):
                raise UBootError("guard", f"refusing to change {name!r}")
            return
        if stripped == "saveenv":
            if not may_set:
                raise UBootError("guard", "refusing saveenv in this mode")
            return
        for stmt in cmd.split(";"):
            argv = stmt.split()
            if argv and argv[0] not in READ_ONLY:
                raise UBootError("guard", f"refusing to send {argv[0]!r}")
    return guard


def setenv_cmd(name, value):
    if value is None:
        return f"setenv {name}"          # deletes the setting
    if "'" in value:
        raise UBootError("setenv", f"value of {name} contains a quote")
    return f"setenv {name} '{value}'"


def parse_env(text):
    env = {}
    for line in text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            env[k] = v
    return env


def no_secrets(text, what):
    for line in text.splitlines():
        if "key" in line.lower():
            raise UBootError("record", f"{what} has a line containing 'key'; not saving it: {line[:40]}")


class Switch:
    def __init__(self, session, board_dir, say=print, ask_power_cycle=None, countdown_s=60.0, boot_s=60.0):
        self.s = session
        self.dir = board_dir
        self.before = os.path.join(board_dir, "uboot-env-before.txt")
        self.after = os.path.join(board_dir, "uboot-env-after.txt")
        self.say = say
        self.ask_power_cycle = ask_power_cycle or (lambda: say(
            "\n>>> Power-cycle the CM5 now (switch it off, then on). Waiting for U-Boot...\n"))
        self.countdown_s, self.boot_s = countdown_s, boot_s

    def _prompt(self):
        self.ask_power_cycle()
        self.s.catch_countdown(self.countdown_s)

    def _set(self, values):
        for name, value in values.items():
            self.s.run(setenv_cmd(name, value), step=f"setenv {name}")
        out = self.s.run("saveenv", step="saveenv")
        if "OK" not in out:
            raise UBootError("saveenv", f"U-Boot did not confirm: {out.strip()}")

    def switch(self, image_crc):
        if os.path.exists(self.before):
            raise UBootError("record", f"{self.before} already exists: the board was switched before. "
                                       "Use --check, or --revert first")
        self._prompt()
        text, env = self.s.printenv()
        if all(env.get(k) == v for k, v in TARGET.items()):
            raise UBootError("switch", "the board is already switched, but there is no 'before' record")
        no_secrets(text, "printenv")
        for c in NEEDED:
            if not self.s.has_command(c):
                raise UBootError("commands", f"this U-Boot has no {c!r}")
        files = self.s.fatls()
        if flash.IMG not in files:
            raise UBootError("image", f"no {flash.IMG} on the eMMC: flash the release first (flash.py)")
        rc, out = self.s.run_rc(f"fatload {EMMC} {flash.CHECK_ADDR:#x} {flash.IMG}", step="image")
        if rc != 0:
            raise UBootError("image", f"cannot read {flash.IMG}: {out.strip()}")
        got = self.s.crc32(flash.CHECK_ADDR, files[flash.IMG], "image")
        if got != image_crc:
            raise UBootError("image", f"{flash.IMG} has CRC-32 {got:08x}, the release {image_crc:08x}: "
                                      "flash the release first")
        os.makedirs(self.dir, exist_ok=True)
        with open(self.before, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        self.say(f"  - recorded {self.before}")
        _t, now = self.s.printenv()
        restore = {k: env.get(k) for k in TRANSIENT if now.get(k) != env.get(k)}
        self._set({**restore, **TARGET})
        after_text, after = self.s.printenv()
        no_secrets(after_text, "printenv")
        with open(self.after, "w", encoding="utf-8", newline="\n") as f:
            f.write(after_text)
        self.say(f"  - recorded {self.after}")
        changed = sorted(k for k in set(env) | set(after) if env.get(k) != after.get(k))
        if changed != sorted(TARGET):
            raise UBootError("verify", f"settings changed: {changed}, expected exactly {sorted(TARGET)}. "
                                       "Run --revert before using the board")
        for k, v in TARGET.items():
            if after[k] != v:
                raise UBootError("verify", f"{k} is {after[k]!r}, expected {v!r}. Run --revert")
        return self._boot_without_prompt()

    def _boot_without_prompt(self):
        """Ask for a power cycle and watch the board autoboot, without touching it."""
        self.say("\n>>> Power-cycle the CM5 again. Do not press any key: it must boot by itself.\n")
        self.ask_power_cycle()
        self.s.buf = b""
        self.s.at_prompt = False
        got = self.s.wait_for(b"Hit any key to stop autoboot", self.boot_s, "autoboot")
        got += self.s.wait_for(b"TRIP power-up", self.boot_s, "autoboot")
        if b"Filename '" in got or b"Web loader: asking" in got:
            raise UBootError("autoboot", "the board still asked for a file over the network")
        m = re.search(rb"safety-encoder (\S+), built", got)
        if not m:
            raise UBootError("autoboot", "no build ID before TRIP power-up")
        return m.group(1).decode()

    def revert(self):
        if not os.path.exists(self.before):
            raise UBootError("record", f"no {self.before}: nothing to revert to")
        before = parse_env(open(self.before, encoding="utf-8").read())
        self._prompt()
        _text, env = self.s.printenv()
        values = {k: before[k] for k in TARGET if k in before}
        self._set(values)
        _t, now = self.s.printenv()
        for k, v in values.items():
            if now.get(k) != v:
                raise UBootError("verify", f"{k} is {now.get(k)!r}, expected {v!r}")
        self.say("  - restored " + ", ".join(f"{k}={v}" for k, v in values.items()))
        self.say("  Power-cycle the CM5 when ready: it autoboots as before the switch.")

    def check(self):
        if not os.path.exists(self.after):
            raise UBootError("record", f"no {self.after}: the board was never switched from this repo")
        after = parse_env(open(self.after, encoding="utf-8").read())
        self._prompt()
        _text, env = self.s.printenv()
        diffs = [f"{k}: board {env.get(k)!r}, recorded {after.get(k)!r}"
                 for k in TARGET if env.get(k) != after.get(k)]
        if diffs:
            raise UBootError("check", "the board's settings changed since the switch: " + "; ".join(diffs))
        self.say("  - bootcmd and web_enable are as recorded; booting")
        self.s.check("run bootcmd")
        self.s.mon.send_line(b"run bootcmd")
        self.s.at_prompt = False


def main(argv=None):
    here = os.path.dirname(os.path.abspath(__file__))
    repo = os.path.normpath(os.path.join(here, "..", ".."))
    run = os.path.normpath(os.path.join(repo, "..", "run"))
    ap = argparse.ArgumentParser(description="Switch the CM5's autoboot to the eMMC; revert; check.")
    what = ap.add_mutually_exclusive_group(required=True)
    what.add_argument("--release", help="the release already flashed (its k.img must match the eMMC)")
    what.add_argument("--image", help="the image already flashed, without a release folder")
    what.add_argument("--revert", action="store_true")
    what.add_argument("--check", action="store_true")
    ap.add_argument("--port", default=None)
    ap.add_argument("--log", default=os.path.join(run, "serial.log"))
    ap.add_argument("--board-dir", default=os.path.join(repo, "docs", "board"))
    ap.add_argument("--wait", type=float, default=60.0,
                    help="seconds to wait for each power cycle; default 60")
    args = ap.parse_args(argv)

    try:
        data = None
        if args.release:
            data, _bid = flash.load_release(args.release)
        elif args.image:
            data = open(args.image, "rb").read()
        port, ser = open_probe(args.port)
    except UBootError as e:
        print(f"STOP at {e.step}: {e.msg}", file=sys.stderr)
        return 1
    os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
    with open(args.log, "ab", buffering=0) as log:
        mon = serialmon.Monitor(log, name="switch")
        mon.note(f"start, port {port}")
        session = Session(ser, mon, make_guard(may_set=data is not None or args.revert))
        sw = Switch(session, args.board_dir, countdown_s=args.wait, boot_s=args.wait)
        try:
            if args.check:
                sw.check()
                print("\nOK: the board autoboots from the eMMC as recorded.")
            elif args.revert:
                sw.revert()
                print("\nDONE: reverted. Commit nothing; docs/board/ keeps the history.")
            else:
                seen = sw.switch(zlib.crc32(data) & 0xFFFFFFFF)
                print(f"\nDONE: the board autoboots {seen} from the eMMC. "
                      "Commit docs/board/uboot-env-before.txt and uboot-env-after.txt.")
            return 0
        except UBootError as e:
            mon.note(f"STOP at {e.step}: {e.msg}")
            print(f"\nSTOP at {e.step}: {e.msg}", file=sys.stderr)
            return 1
        finally:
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
