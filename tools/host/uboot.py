"""Talking to the CM5's U-Boot over the Debug Probe, for flash.py and emmc_switch.py.

The session never sends a byte before it has seen U-Boot's autoboot countdown,
so it cannot type into a running safety firmware. Every command goes through a
guard: `ack` and `reset` are always refused (U-Boot `reset` hangs this board),
and each script adds its own rules (allowed commands, file names, settings).
Everything received, and a note for each command sent, is appended to the
serial log, as the serial monitor would.
"""
import re
import time

import serial

import serialmon

COUNTDOWN = b"Hit any key to stop autoboot"
PROMPT = b"U-Boot> "
ALWAYS_FORBIDDEN = {"ack", "reset"}
EMMC = "mmc 0:1"          # the eMMC's FAT boot partition (bootfs), shared with other projects


class UBootError(Exception):
    """A STOP: something did not match. `step` names where."""

    def __init__(self, step, msg, tail=b""):
        super().__init__(f"{step}: {msg}")
        self.step, self.msg, self.tail = step, msg, tail


def words(cmd):
    """The command names in a U-Boot command line (`a x; b y` -> ['a', 'b'])."""
    names = []
    for stmt in re.split(r";", cmd):
        parts = stmt.strip().split()
        while parts and parts[0] in ("if", "then", "else", "fi"):
            parts = parts[1:]
        if parts:
            names.append(parts[0])
    return names


def open_probe(port_spec=None, baud=115200):
    """Open the Debug Probe. Raises UBootError if it is absent or held by another
    program (stop the serial monitor first)."""
    port = serialmon.find_port(port_spec)
    if port is None:
        raise UBootError("serial port", "Debug Probe not found (is it plugged in?)")
    try:
        return port, serial.Serial(port, baud, timeout=0.1)
    except (serial.SerialException, OSError) as e:
        raise UBootError("serial port", f"cannot open {port}: in use by another program? "
                                        f"Stop the serial monitor first. ({e})")


class Session:
    def __init__(self, ser, mon, guard=None, clock=time.monotonic):
        self.ser = ser
        self.mon = mon               # serialmon.Monitor: log writing and paced sending
        self.guard = guard or (lambda cmd: None)
        self.clock = clock
        self.buf = b""
        self.at_prompt = False
        self.mon.ser = ser

    # -- receiving -----------------------------------------------------------
    def _pump(self):
        try:
            data = self.ser.read(4096)
        except (serial.SerialException, OSError) as e:
            raise UBootError("serial port", f"lost the Debug Probe: {e}")
        if data:
            self.buf += data
            self.mon.write_log(data)
        return data

    def wait_for(self, pattern, timeout, step):
        """Read until `pattern` (bytes) is in the buffer; return everything up to
        and including it, and keep the rest."""
        end = self.clock() + timeout
        while True:
            i = self.buf.find(pattern)
            if i >= 0:
                got, self.buf = self.buf[:i + len(pattern)], self.buf[i + len(pattern):]
                return got
            if self.clock() > end:
                raise UBootError(step, f"no {pattern.decode()!r} within {timeout:.0f} s "
                                       "(board off, power lost, or cable out?)", self.buf[-400:])
            self._pump()

    # -- the prompt ----------------------------------------------------------
    def catch_countdown(self, timeout=60.0):
        """Wait for the countdown, then stop it with one key. Nothing is sent
        before the countdown has been seen. The countdown line has no newline,
        so it is matched on the bytes as they arrive."""
        self.buf = b""
        self.wait_for(COUNTDOWN, timeout, "U-Boot countdown")
        self.mon.note("key sent to stop autoboot")
        self.ser.write(b" ")
        self.wait_for(PROMPT, 10, "U-Boot prompt")
        # Let the rest of the countdown redraw arrive, then start clean.
        quiet_until = self.clock() + 0.3
        while self.clock() < quiet_until:
            self._pump()
        self.buf = b""
        self.at_prompt = True

    # -- commands ------------------------------------------------------------
    def check(self, cmd):
        for w in words(cmd):
            if w in ALWAYS_FORBIDDEN:
                raise UBootError("guard", f"refusing to send {w!r}")
        self.guard(cmd)

    def run(self, cmd, timeout=10.0, step=None):
        """Send one command line at the prompt and return its output as text
        (without the echo and the next prompt)."""
        step = step or cmd
        if not self.at_prompt:
            raise UBootError(step, "not at the U-Boot prompt")
        self.check(cmd)
        self.mon.note(f"send: {cmd}")
        self.buf = b""
        if not self.mon.send_line(cmd.encode()):
            raise UBootError(step, "could not write to the Debug Probe")
        got = self.wait_for(b"\n" + PROMPT, timeout, step)
        text = got[:-len(PROMPT)].decode(errors="replace").replace("\r", "")
        lines = text.split("\n")
        return "\n".join(lines[1:]).strip("\n")   # line 0 is U-Boot's echo of the command

    def run_rc(self, cmd, timeout=10.0, step=None):
        """Run a command and return (return code, output)."""
        out = self.run(f"{cmd}; echo rc=$?", timeout, step)
        m = re.search(r"^rc=(\d+)\s*$", out, re.M)
        if not m:
            raise UBootError(step or cmd, "no return code in the answer", out.encode()[-400:])
        return int(m.group(1)), out[:m.start()].rstrip("\n")

    def has_command(self, name):
        out = self.run(f"help {name}")
        return "Unknown command" not in out

    def printenv(self):
        """All settings as (text as printed, {name: value})."""
        out = self.run("printenv", timeout=10)
        lines = [l for l in out.split("\n") if not l.startswith("Environment size")]
        text = "\n".join(lines).strip("\n") + "\n"
        env = {}
        for l in lines:
            if "=" in l:
                k, v = l.split("=", 1)
                env[k] = v
        return text, env

    def fatls(self):
        """{file name: size} of the eMMC boot partition's top folder."""
        out = self.run(f"fatls {EMMC} /")
        files = {}
        for l in out.split("\n"):
            m = re.match(r"^\s*(\d+)\s+(\S.*)$", l)
            if m:
                files[m.group(2).strip()] = int(m.group(1))
        return files

    def crc32(self, addr, size, step):
        out = self.run(f"crc32 {addr:#x} {size:x}", step=step)
        m = re.search(r"==>\s*([0-9a-fA-F]{8})", out)
        if not m:
            raise UBootError(step, "no CRC-32 in the answer", out.encode()[-400:])
        return int(m.group(1), 16)
