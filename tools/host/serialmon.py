#!/usr/bin/env python3
"""Serial console daemon for the CM5 (macOS and Windows).

Owns the serial port, appends everything received to a log file, and sends
lines to the board. This lets scripts (and Claude) both watch the console and
type commands without fighting over the port. Survives the Debug Probe being
unplugged: it waits for the port to reappear and reconnects.

Input to the board comes only from this machine:
  - lines typed into this program's own window, when it runs in the
    foreground of a terminal (macOS and Windows);
  - lines written to the named pipe ../run/serial.in (macOS and Linux only).
It never opens a network socket.

  macOS, in the background:   tools/.venv/bin/python tools/host/serialmon.py &
                              echo 'ack' > ../run/serial.in
  macOS/Windows, interactive: run it in its own terminal window and type there
  watch:                      tail -f ../run/serial.log
                              (Windows: Get-Content ..\\run\\serial.log -Wait -Tail 20)

With no --port, the Raspberry Pi Debug Probe is found by its USB ID.
"""
import argparse
import glob
import os
import sys
import threading
import time

import serial
from serial.tools import list_ports

# Raspberry Pi Debug Probe (CMSIS-DAP + UART bridge), USB vendor:product.
# Read from list_ports on the Mac, 2026-12-04: "Debug Probe (CMSIS-DAP)" 2e8a:000c.
PROBE_VID = 0x2E8A
PROBE_PID = 0x000C

CHAR_GAP_S = 0.002   # U-Boot drops characters that arrive faster than this
_pace = time.sleep   # character pacing, independent of the main loop's waits


def find_port(spec, comports=None, globber=None):
    """Return the device to open, or None if it is not there (yet).

    spec None: the first port with the Debug Probe's USB ID.
    spec with * ? [: the first match of that glob (e.g. /dev/cu.usbmodem*).
    any other spec: that device name as given (e.g. COM7, /dev/ttyACM0).
    """
    comports = comports or list_ports.comports
    globber = globber or glob.glob
    if spec is None:
        found = sorted(p.device for p in comports()
                       if p.vid == PROBE_VID and p.pid == PROBE_PID)
        return found[0] if found else None
    if any(c in spec for c in "*?["):
        matches = sorted(globber(spec))
        return matches[0] if matches else None
    return spec


def stdin_is_interactive(stdin=None):
    """True if this process may read its terminal: stdin is a terminal and,
    on POSIX, this process is the terminal's foreground job. A background job
    (`serialmon.py &`) that read its terminal would be stopped by SIGTTIN."""
    stdin = stdin if stdin is not None else sys.stdin
    try:
        if stdin is None or not stdin.isatty():
            return False
        if os.name == "nt":
            return True
        fd = stdin.fileno()
        return os.getpgrp() == os.tcgetpgrp(fd)
    except (OSError, ValueError, AttributeError):
        return False


class Monitor:
    def __init__(self, log, name="serialmon"):
        self.log = log
        self.name = name
        self.ser = None
        self._log_lock = threading.Lock()
        self._send_lock = threading.Lock()

    def note(self, msg):
        self.write_log(f"\n=== {self.name} {time.strftime('%Y-%m-%d %H:%M:%S')} {msg} ===\n".encode())

    def write_log(self, data):
        with self._log_lock:
            self.log.write(data)

    def send_line(self, line):
        """Send one line, paced, followed by CR. Dropped (and logged) while
        the port is down: input is never queued for later."""
        text = line.rstrip(b"\r\n")
        with self._send_lock:
            ser = self.ser
            if ser is None:
                self.note("dropped input, port not connected")
                return False
            try:
                for b in text:
                    ser.write(bytes([b]))
                    _pace(CHAR_GAP_S)
                ser.write(b"\r")
                return True
            except (serial.SerialException, OSError):
                self.note("write failed")
                return False

    def feed(self, stream):
        """Send every line read from a binary stream until it ends."""
        for line in stream:
            self.send_line(line)


def fifo_reader(mon, path):
    while True:
        # Blocks until someone opens the FIFO for writing.
        with open(path, "rb") as f:
            mon.feed(f)


def stdin_reader(mon):
    try:
        mon.feed(sys.stdin.buffer)
    except (OSError, ValueError):
        pass


def main(argv=None):
    here = os.path.dirname(os.path.abspath(__file__))
    run = os.path.normpath(os.path.join(here, "..", "..", "..", "run"))   # CM5/run, next to the repo
    ap = argparse.ArgumentParser(description="Serial console daemon for the CM5.")
    ap.add_argument("--port", default=None,
                    help="device (COM7, /dev/cu.usbmodem1102) or glob; "
                         "default: the Raspberry Pi Debug Probe, found by USB ID")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--log", default=os.path.join(run, "serial.log"))
    ap.add_argument("--fifo", default=os.path.join(run, "serial.in"),
                    help="named pipe for input (macOS/Linux only); '' disables it")
    ap.add_argument("--no-stdin", action="store_true",
                    help="never read input from this terminal")
    args = ap.parse_args(argv)
    os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)

    with open(args.log, "ab", buffering=0) as log:
        run_monitor(Monitor(log), args)


def run_monitor(mon, args):
    mon.note("start")

    if args.fifo and hasattr(os, "mkfifo"):
        if not os.path.exists(args.fifo):
            os.mkfifo(args.fifo)
        threading.Thread(target=fifo_reader, args=(mon, args.fifo), daemon=True).start()
    if not args.no_stdin and stdin_is_interactive():
        threading.Thread(target=stdin_reader, args=(mon,), daemon=True).start()
        print("serialmon: type a line and Enter to send it to the board (Ctrl-C to quit)",
              file=sys.stderr)

    wanted = args.port or "the Raspberry Pi Debug Probe"
    waiting_logged = None   # the last "not connected" reason logged, logged once each
    while True:
        port = find_port(args.port)
        ser = None
        why = f"waiting for {wanted}"
        if port is not None:
            try:
                ser = serial.Serial(port, args.baud, timeout=0.1)
            except (serial.SerialException, OSError) as e:
                ser = None
                why = f"cannot open {port} (in use by another program?): {e}"
        if ser is None:
            if waiting_logged != why:
                mon.note(why)
                waiting_logged = why
            time.sleep(1)
            continue
        waiting_logged = None
        mon.ser = ser
        mon.note(f"connected {port}")
        try:
            while True:
                data = ser.read(4096)
                if data:
                    mon.write_log(data)
        except (serial.SerialException, OSError) as e:
            mon.ser = None
            mon.note(f"disconnected: {e}")
            try:
                ser.close()
            except Exception:
                pass
            time.sleep(1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
