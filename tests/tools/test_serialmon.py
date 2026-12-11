#!/usr/bin/env python3
"""add-station-setup-guides 1.1-1.3: tools/host/serialmon.py on macOS and
Windows (spec operator-station, "Serial console log on macOS and Windows" and
"Console input stays on the station"). Needs pyserial, so run it with the venv:
  tools/.venv/bin/python -m unittest -v tests/tools/test_serialmon.py
"""
import contextlib
import io
import os
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import serial

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "host"))
import serialmon as sm  # noqa: E402

# The tests replace time.sleep (sm.time is the time module); helper threads
# wait with this one, so only the monitor's own sleeps are counted.
real_sleep = time.sleep


def port(device, vid=None, pid=None):
    return SimpleNamespace(device=device, vid=vid, pid=pid)


class Stop(Exception):
    pass


class FakeSerial:
    """Records each write with its time; read() returns nothing until closed."""

    def __init__(self):
        self.writes = []
        self.closed = threading.Event()

    def write(self, data):
        self.writes.append((time.monotonic(), bytes(data)))
        return len(data)

    def read(self, n):
        if self.closed.wait(0.01):
            raise serial.SerialException("gone")
        return b""

    def close(self):
        self.closed.set()

    def sent(self):
        return b"".join(d for _, d in self.writes)


class FindPortTest(unittest.TestCase):
    def test_probe_found_among_other_ports(self):
        ports = [port("COM3", 0x0403, 0x6001), port("COM7", sm.PROBE_VID, sm.PROBE_PID),
                 port("COM1")]
        self.assertEqual(sm.find_port(None, comports=lambda: ports), "COM7")

    def test_probe_absent(self):
        ports = [port("/dev/cu.Bluetooth-Incoming-Port"), port("/dev/cu.usbserial", 0x0403, 0x6001)]
        self.assertIsNone(sm.find_port(None, comports=lambda: ports))

    def test_other_raspberry_pi_device_is_not_the_probe(self):
        ports = [port("COM4", sm.PROBE_VID, 0x0005)]   # e.g. a Pico running MicroPython
        self.assertIsNone(sm.find_port(None, comports=lambda: ports))

    def test_explicit_name_used_as_given(self):
        self.assertEqual(sm.find_port("COM7", comports=lambda: []), "COM7")

    def test_glob(self):
        g = lambda pat: ["/dev/cu.usbmodem2102", "/dev/cu.usbmodem1102"]  # noqa: E731
        self.assertEqual(sm.find_port("/dev/cu.usbmodem*", globber=g), "/dev/cu.usbmodem1102")
        self.assertIsNone(sm.find_port("/dev/cu.usbmodem*", globber=lambda pat: []))


class SendTest(unittest.TestCase):
    def setUp(self):
        self.log = io.BytesIO()
        self.mon = sm.Monitor(self.log)

    def test_line_paced_then_cr(self):
        ser = FakeSerial()
        self.mon.ser = ser
        self.assertTrue(self.mon.send_line(b"ack\n"))
        self.assertEqual(ser.sent(), b"ack\r")
        times = [t for t, _ in ser.writes]
        gaps = [b - a for a, b in zip(times, times[1:])]
        self.assertEqual(len(gaps), 3)
        self.assertTrue(all(g >= 0.002 for g in gaps), gaps)

    def test_crlf_input_from_windows_console(self):
        ser = FakeSerial()
        self.mon.ser = ser
        self.mon.send_line(b"ack\r\n")
        self.assertEqual(ser.sent(), b"ack\r")

    def test_loop_serial_port(self):
        ser = serial.serial_for_url("loop://", timeout=0.2)
        self.mon.ser = ser
        self.mon.feed(io.BytesIO(b"ack\nprintenv\n"))
        self.assertEqual(ser.read(64), b"ack\rprintenv\r")

    def test_dropped_while_disconnected_and_not_sent_later(self):
        self.mon.ser = None
        self.assertFalse(self.mon.send_line(b"ack\n"))
        self.assertIn(b"dropped input, port not connected", self.log.getvalue())
        ser = FakeSerial()
        self.mon.ser = ser
        self.mon.send_line(b"status\n")
        self.assertEqual(ser.sent(), b"status\r")

    def test_two_sources_do_not_interleave(self):
        ser = FakeSerial()
        self.mon.ser = ser
        a = threading.Thread(target=self.mon.send_line, args=(b"aaaa\n",))
        b = threading.Thread(target=self.mon.send_line, args=(b"bbbb\n",))
        a.start(); b.start(); a.join(); b.join()
        self.assertIn(ser.sent(), (b"aaaa\rbbbb\r", b"bbbb\raaaa\r"))


class InteractiveTest(unittest.TestCase):
    def test_not_a_terminal(self):
        self.assertFalse(sm.stdin_is_interactive(io.StringIO("")))

    def test_none(self):
        self.assertFalse(sm.stdin_is_interactive(SimpleNamespace(isatty=lambda: False)))

    @unittest.skipIf(os.name == "nt", "process groups are POSIX only")
    def test_background_job_does_not_read_terminal(self):
        tty = SimpleNamespace(isatty=lambda: True, fileno=lambda: 0)
        with mock.patch.object(sm.os, "tcgetpgrp", return_value=os.getpgrp() + 1):
            self.assertFalse(sm.stdin_is_interactive(tty))
        with mock.patch.object(sm.os, "tcgetpgrp", return_value=os.getpgrp()):
            self.assertTrue(sm.stdin_is_interactive(tty))


class MainTest(unittest.TestCase):
    """main() with the Windows situation: no os.mkfifo, input typed into the
    monitor's own terminal, probe found by USB ID."""

    def test_no_mkfifo_terminal_input_reaches_board(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        logp = os.path.join(tmp.name, "run", "serial.log")
        fifo = os.path.join(tmp.name, "run", "serial.in")
        ser = FakeSerial()
        board_out = [b"00:00:00.99 safety: [    0.000000] TRIP power-up pos=untrusted\r\n"]

        def read(n):
            if board_out:
                return board_out.pop()
            if ser.closed.wait(0.01):
                raise serial.SerialException("unplugged")
            return b""
        ser.read = read

        sleeps = []

        def fake_sleep(s):
            sleeps.append(s)
            if len(sleeps) > 1:
                raise Stop()

        def typed_lines():
            # The operator types once the monitor shows the board as connected.
            deadline = time.monotonic() + 2
            while b"connected COM7" not in Path(logp).read_bytes() and time.monotonic() < deadline:
                real_sleep(0.01)
            yield b"ack\r\n"
        typed = SimpleNamespace(buffer=typed_lines())
        ports = [port("COM7", sm.PROBE_VID, sm.PROBE_PID)]

        def no_socket(*a, **k):
            raise AssertionError("serialmon opened a socket")

        def unplug_later():
            deadline = time.monotonic() + 2
            while ser.sent() != b"ack\r" and time.monotonic() < deadline:
                real_sleep(0.01)
            ser.closed.set()

        had_mkfifo = hasattr(os, "mkfifo")
        threading.Thread(target=unplug_later, daemon=True).start()
        with contextlib.ExitStack() as stack:
            if had_mkfifo:   # POSIX: hide it; Windows has none to hide
                stack.enter_context(mock.patch.object(sm.os, "mkfifo"))
                delattr(sm.os, "mkfifo")
            stack.enter_context(mock.patch.object(sm, "stdin_is_interactive", return_value=True))
            stack.enter_context(mock.patch.object(sm.sys, "stdin", typed))
            stack.enter_context(mock.patch.object(sm.list_ports, "comports", return_value=ports))
            opened = stack.enter_context(mock.patch.object(sm.serial, "Serial", return_value=ser))
            stack.enter_context(mock.patch.object(sm.time, "sleep", side_effect=fake_sleep))
            stack.enter_context(mock.patch.object(socket, "socket", side_effect=no_socket))
            with self.assertRaises(Stop):
                sm.main(["--log", logp, "--fifo", fifo])
        self.assertEqual(hasattr(os, "mkfifo"), had_mkfifo)   # restored by the patch
        self.assertFalse(os.path.exists(fifo))
        opened.assert_called_with("COM7", 115200, timeout=0.1)
        self.assertEqual(ser.sent(), b"ack\r")
        log = Path(logp).read_bytes()
        self.assertIn(b"connected COM7", log)
        self.assertIn(b"TRIP power-up pos=untrusted\r\n", log)
        self.assertIn(b"disconnected: unplugged", log)

    def test_waiting_logged_once(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        logp = os.path.join(tmp.name, "serial.log")
        n = [0]

        def fake_sleep(s):
            n[0] += 1
            if n[0] >= 5:
                raise Stop()
        with mock.patch.object(sm.list_ports, "comports", return_value=[]), \
                mock.patch.object(sm.time, "sleep", side_effect=fake_sleep):
            with self.assertRaises(Stop):
                sm.main(["--log", logp, "--fifo", "", "--no-stdin"])
        log = Path(logp).read_bytes()
        self.assertEqual(log.count(b"waiting for the Raspberry Pi Debug Probe"), 1)


    def test_port_held_by_another_program(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        logp = os.path.join(tmp.name, "serial.log")
        n = [0]

        def fake_sleep(s):
            n[0] += 1
            if n[0] >= 5:
                raise Stop()
        busy = serial.SerialException("could not open port 'COM7': PermissionError(13, 'Access is denied.')")
        with mock.patch.object(sm.list_ports, "comports",
                               return_value=[port("COM7", sm.PROBE_VID, sm.PROBE_PID)]), \
                mock.patch.object(sm.serial, "Serial", side_effect=busy), \
                mock.patch.object(sm.time, "sleep", side_effect=fake_sleep):
            with self.assertRaises(Stop):
                sm.main(["--log", logp, "--fifo", "", "--no-stdin"])
        log = Path(logp).read_bytes()
        self.assertEqual(log.count(b"cannot open COM7 (in use by another program?)"), 1)
        self.assertNotIn(b"waiting for", log)


def cleanup_retrying(tmp, seconds=5.0):
    """Windows releases a killed process's open files a moment after it
    exits, so deleting serial.log can fail briefly: retry until it works."""
    deadline = time.monotonic() + seconds
    while True:
        try:
            tmp.cleanup()
            return
        except PermissionError:
            if time.monotonic() > deadline:
                raise
            real_sleep(0.05)


class DetachedTest(unittest.TestCase):
    """Started like `serialmon.py &` with stdin redirected: keeps logging and
    is not stopped."""

    def test_detached_keeps_running(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(cleanup_retrying, tmp)
        logp = os.path.join(tmp.name, "serial.log")
        kw = {"start_new_session": True} if os.name != "nt" else {}
        p = subprocess.Popen([sys.executable, str(REPO / "tools" / "host" / "serialmon.py"),
                              "--port", os.path.join(tmp.name, "no-such-port*"),
                              "--log", logp, "--fifo", ""],
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                             stderr=subprocess.PIPE, **kw)
        try:
            # Wait for the monitor to log, not a fixed time: start-up through
            # a venv launcher can take seconds on a loaded Windows PC.
            deadline = time.monotonic() + 15
            log = b""
            while b"waiting for" not in log and p.poll() is None and time.monotonic() < deadline:
                real_sleep(0.1)
                log = Path(logp).read_bytes() if os.path.exists(logp) else b""
            real_sleep(0.5)   # still running a moment later: not stopped by its terminal
            self.assertIsNone(p.poll(), p.stderr.read() if p.poll() is not None else "")
            self.assertIn(b"start", log)
            self.assertIn(b"waiting for", log)
        finally:
            if os.name != "nt":
                p.send_signal(signal.SIGINT)
            else:
                # A venv's python.exe is a launcher that runs the real
                # interpreter as its child: stop the whole tree, or the child
                # keeps running and holding serial.log.
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(p.pid)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            p.wait(5)
            p.stderr.close()


if __name__ == "__main__":
    unittest.main()
