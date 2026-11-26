#!/usr/bin/env python3
"""Serial console daemon for the CM5.

Owns the serial port, appends everything received to a log file, and forwards
lines written to a named pipe (FIFO) to the board. This lets scripts (and
Claude) both watch the console and type U-Boot commands without fighting
over the port. Survives the Debug Probe being unplugged: it waits for the
port to reappear and reconnects.

  start:  tools/.venv/bin/python tools/host/serialmon.py &   (from the repo)
  send:   echo 'printenv' > ../run/serial.in
  watch:  tail -f ../run/serial.log
"""
import argparse
import glob
import os
import threading
import time

import serial


def find_port(pattern):
    ports = sorted(glob.glob(pattern))
    return ports[0] if ports else None


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    run = os.path.join(here, "..", "..", "..", "run")   # CM5/run, next to the repo
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/cu.usbmodem*",
                    help="device path or glob (Raspberry Pi Debug Probe)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--log", default=os.path.join(run, "serial.log"))
    ap.add_argument("--fifo", default=os.path.join(run, "serial.in"))
    args = ap.parse_args()
    os.makedirs(os.path.dirname(args.log), exist_ok=True)
    if not os.path.exists(args.fifo):
        os.mkfifo(args.fifo)

    log = open(args.log, "ab", buffering=0)

    def note(msg):
        log.write(f"\n=== serialmon {time.strftime('%F %T')} {msg} ===\n".encode())

    state = {"ser": None}

    def writer():
        while True:
            # Blocks until someone opens the FIFO for writing.
            with open(args.fifo, "rb") as f:
                for line in f:
                    ser = state["ser"]
                    if ser is None:
                        note("dropped input, port not connected")
                        continue
                    try:
                        # U-Boot drops chars if they arrive too fast; pace them.
                        for b in line.rstrip(b"\r\n"):
                            ser.write(bytes([b]))
                            time.sleep(0.002)
                        ser.write(b"\r")
                    except (serial.SerialException, OSError):
                        note("write failed")

    threading.Thread(target=writer, daemon=True).start()
    note("start")

    waiting_logged = False
    while True:
        port = find_port(args.port)
        if port is None:
            if not waiting_logged:
                note(f"waiting for {args.port}")
                waiting_logged = True
            time.sleep(1)
            continue
        try:
            ser = serial.Serial(port, args.baud, timeout=0.1)
        except (serial.SerialException, OSError):
            time.sleep(1)
            continue
        waiting_logged = False
        state["ser"] = ser
        note(f"connected {port}")
        try:
            while True:
                data = ser.read(4096)
                if data:
                    log.write(data)
        except (serial.SerialException, OSError) as e:
            state["ser"] = None
            note(f"disconnected: {e}")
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
