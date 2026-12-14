#!/usr/bin/env python3
"""External encoder simulator: a ZeroMQ PUB that publishes {"pitch","yaw"}.

Binds like the real external encoder (default tcp://*:5556) and publishes one
JSON body per message at --rate Hz. This is the reference publisher for the
message format in specs/external-encoder-input.

Yaw sources:
  --yaw V             fixed value (rad)
  --ramp W            yaw ramps at W rad/s, wrapped to (-pi, pi]
  --follow HOST       yaw copied from the CM5's status reply (XREQ to HOST:5002),
                      converted from the SSI position: yaw = (theta_ssi - OFFSET) / SIGN.
                      Polled at --follow-rate (default 20 Hz), not per message: the
                      CM5 answers at most 100 status requests a second in total, and
                      the operator console needs its share
Pitch sources:
  --pitch V           fixed value (rad)
  --pitch-sweep A     sine sweep, amplitude A rad, 0.2 Hz
  --pitch-follow      (zone builds, with --follow) pitch copied from the CM5's
                      status v4 elevation, converted from the elevation SSI
                      position: pitch = (theta_el - PITCH_OFFSET) / PITCH_SIGN.
                      With a manual-elevation test build (make ZONE=1
                      EL_SOURCE=manual) this keeps the elevation cross-check
                      satisfied while the elevation is set from the console.

Fault injection (flags, or typed on stdin while running):
  offset X     add X rad to every published yaw (cross-check discrepancy)
  offsetp X    add X rad to every published pitch (elevation cross-check discrepancy)
  pause S      stop publishing for S seconds, keep TCP open (ext-timeout)
  stop/start   stop / resume publishing, keep TCP open
  bad          publish one malformed JSON body (format)
  range        publish one out-of-range body (range)
  big          publish one 300-byte body (size)
  disconnect   close the PUB socket for 3 s, then rebind (ext-disconnected)
  quit         exit

Requires pyzmq: tools/.venv/bin/python tools/ext_encoder_sim.py ...
"""
import argparse
import json
import math
import socket
import struct
import sys
import threading
import time

import zmq

import se_protocol as sp

XREQ = struct.Struct(">4sB3xI")
TWO_PI = 2.0 * math.pi


def wrap_pi(a):
    a = math.fmod(a + math.pi, TWO_PI)
    if a <= 0:
        a += TWO_PI
    return a - math.pi


def ssi_angle(pos):
    """The single-turn angle the CM5 compares against (core SsiAngle)."""
    return (pos % 4096) * TWO_PI / 4096.0


class FollowSource:
    """Polls the CM5 status interface and derives yaw from the SSI position."""

    def __init__(self, host, port, sign, offset, rate=20.0):
        self.addr = (host, port)
        self.sign, self.offset = sign, offset
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.settimeout(0.05)
        self.req = 0
        self.last_yaw = 0.0
        self.period = 1.0 / rate
        self.next_poll = 0.0

    def poll(self):
        self.req = (self.req + 1) & 0xFFFFFFFF
        self.sock.sendto(XREQ.pack(b"XREQ", 1, self.req), self.addr)
        try:
            data, _ = self.sock.recvfrom(128)
            if len(data) == 76 and data[:4] == b"XRSP":
                pos = struct.unpack(">I", data[16:20])[0]
                self.last_yaw = wrap_pi((ssi_angle(pos) - self.offset) / self.sign)
        except socket.timeout:
            pass

    def yaw(self):
        now = time.monotonic()
        if now >= self.next_poll:          # between polls, repeat the last value
            self.next_poll = now + self.period
            self.poll()
        return self.last_yaw


class FollowV4Source(FollowSource):
    """--pitch-follow: polls status v4 (zone build) and derives yaw from the
    azimuth SSI position and pitch from the elevation SSI position, inverting
    the CM5's mapping theta = SIGN * value + OFFSET for each. Keeps the last
    value while the board does not answer or the elevation is not trusted."""

    def __init__(self, host, port, sign, offset, pitch_sign, pitch_offset, rate=20.0):
        super().__init__(host, port, sign, offset, rate)
        self.client = sp.Client(host, port, timeout=0.05)
        self.pitch_sign, self.pitch_offset = pitch_sign, pitch_offset
        self.last_pitch = 0.0
        self.warned = False

    def poll(self):
        try:
            s = self.client.status(4)
        except sp.ProtocolError:
            return
        if s["ssi_trusted"]:
            self.last_yaw = wrap_pi((ssi_angle(s["ssi_position"]) - self.offset) / self.sign)
        z = s.get("zone")
        if z is None:
            if not self.warned:
                log("--pitch-follow: the board has no zone block (not a zone build); pitch stays "
                    f"{self.last_pitch}")
                self.warned = True
            return
        if z["el_trusted"]:
            self.last_pitch = wrap_pi((ssi_angle(z["el_position"]) - self.pitch_offset) / self.pitch_sign)

    def pitch(self):
        return self.last_pitch     # updated by the yaw() poll of the same message


class Sim:
    def __init__(self, args):
        self.a = args
        self.ctx = zmq.Context()
        self.pub = None
        self.lock = threading.Lock()
        self.offset = args.offset
        self.offsetp = 0.0         # pitch fault offset (offsetp X)
        self.paused_until = 0.0
        self.stopped = False
        self.inject = []          # one-shot bodies to send next
        self.reconnect_at = None
        self.running = True
        self.seq = 0
        if args.pitch_follow:
            self.follow = FollowV4Source(args.follow, args.status_port, args.yaw_sign, args.yaw_offset,
                                         args.pitch_sign, args.pitch_offset, args.follow_rate)
        elif args.follow:
            self.follow = FollowSource(args.follow, args.status_port, args.yaw_sign, args.yaw_offset,
                                       args.follow_rate)
        else:
            self.follow = None

    def bind(self):
        self.pub = self.ctx.socket(zmq.PUB)
        self.pub.setsockopt(zmq.LINGER, 0)
        self.pub.bind(self.a.bind)
        log(f"PUB bound at {self.a.bind}")

    def unbind(self):
        if self.pub is not None:
            self.pub.close(linger=0)
            self.pub = None
            log("PUB closed")

    def body(self, t):
        if self.follow:
            yaw = self.follow.yaw()
        elif self.a.ramp is not None:
            yaw = wrap_pi(self.a.ramp * t)
        else:
            yaw = self.a.yaw
        yaw = yaw + self.offset
        if self.a.pitch_follow:
            pitch = self.follow.pitch()
        elif self.a.pitch_sweep is not None:
            pitch = self.a.pitch_sweep * math.sin(TWO_PI * 0.2 * t)
        else:
            pitch = self.a.pitch
        pitch = pitch + self.offsetp
        msg = {"pitch": pitch, "yaw": yaw}
        if self.a.seq:
            msg["seq"] = self.seq
        return json.dumps(msg).encode()

    def send(self, body):
        if self.pub is None:
            return
        if self.a.topic:
            self.pub.send_multipart([self.a.topic.encode(), body])
        else:
            self.pub.send(body)

    def command(self, line):
        parts = line.split()
        if not parts:
            return
        c = parts[0]
        with self.lock:
            if c == "offset":
                self.offset = float(parts[1]) if len(parts) > 1 else 0.0
                log(f"yaw offset {self.offset} rad")
            elif c == "offsetp":
                self.offsetp = float(parts[1]) if len(parts) > 1 else 0.0
                log(f"pitch offset {self.offsetp} rad")
            elif c == "pause":
                d = float(parts[1]) if len(parts) > 1 else 1.0
                self.paused_until = time.monotonic() + d
                log(f"paused {d} s")
            elif c == "stop":
                self.stopped = True
                log("publishing stopped (TCP kept open)")
            elif c == "start":
                self.stopped = False
                log("publishing resumed")
            elif c == "bad":
                self.inject.append(b'{"pitch": 0.1, "yaw": ')
            elif c == "range":
                self.inject.append(b'{"pitch": 0.0, "yaw": 7.0}')
            elif c == "big":
                self.inject.append(b'{"pitch": 0.0, "yaw": 0.0, "pad": "' + b"x" * 262 + b'"}')
            elif c == "disconnect":
                self.unbind()
                self.reconnect_at = time.monotonic() + 3.0
            elif c == "quit":
                self.running = False
            else:
                log(f"unknown command {c!r}")

    def stdin_loop(self):
        for line in sys.stdin:
            self.command(line)
            if not self.running:
                break

    def run(self):
        self.bind()
        if not self.a.no_stdin:
            threading.Thread(target=self.stdin_loop, daemon=True).start()
        for _ in range(self.a.bad):
            self.inject.append(b"hello")
        period = 1.0 / self.a.rate
        t0 = time.monotonic()
        nxt = t0 + self.a.delay
        sent = 0
        while self.running:
            now = time.monotonic()
            if now < nxt:
                time.sleep(min(nxt - now, 0.01))
                continue
            nxt += period
            with self.lock:
                if self.reconnect_at and now >= self.reconnect_at:
                    self.reconnect_at = None
                    self.bind()
                if self.inject:
                    b = self.inject.pop(0)
                    self.send(b)
                    log(f"injected {b[:40]!r}... ({len(b)} B)")
                    continue
                if self.stopped or now < self.paused_until:
                    continue
                self.send(self.body(now - t0))
                self.seq += 1
            sent += 1
            if self.a.count and sent >= self.a.count:
                break
        time.sleep(0.2)
        self.unbind()
        self.ctx.term()


def log(s):
    print(f"[sim {time.strftime('%H:%M:%S')}] {s}", file=sys.stderr, flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--bind", default="tcp://*:5556")
    p.add_argument("--rate", type=float, default=200.0, help="messages per second")
    p.add_argument("--yaw", type=float, default=0.0)
    p.add_argument("--ramp", type=float, default=None, help="yaw ramp rate, rad/s")
    p.add_argument("--follow", metavar="HOST", help="derive yaw from the CM5 status reply")
    p.add_argument("--status-port", type=int, default=5002)
    p.add_argument("--follow-rate", type=float, default=20.0, metavar="HZ",
                   help="status polls per second with --follow (the CM5 answers 100/s in total)")
    p.add_argument("--yaw-sign", type=int, default=1, choices=(1, -1), help="must match YAW_SIGN")
    p.add_argument("--yaw-offset", type=float, default=0.0, help="must match YAW_OFFSET_RAD")
    p.add_argument("--pitch", type=float, default=0.0)
    p.add_argument("--pitch-sweep", type=float, default=None, metavar="AMPL")
    p.add_argument("--pitch-follow", action="store_true",
                   help="derive pitch from the CM5's status v4 elevation (needs --follow)")
    p.add_argument("--pitch-sign", type=int, default=1, choices=(1, -1), help="must match PITCH_SIGN")
    p.add_argument("--pitch-offset", type=float, default=0.0, help="must match PITCH_OFFSET_RAD")
    p.add_argument("--offset", type=float, default=0.0, help="initial yaw fault offset, rad")
    p.add_argument("--topic", default="", help="send a topic frame before the body")
    p.add_argument("--seq", action="store_true", help='add an extra "seq" member')
    p.add_argument("--bad", type=int, default=0, help="send N malformed bodies first")
    p.add_argument("--count", type=int, default=0, help="stop after N messages (0 = forever)")
    p.add_argument("--delay", type=float, default=0.0, help="wait before first message, s")
    p.add_argument("--no-stdin", action="store_true")
    args = p.parse_args()
    if not 0.5 <= args.follow_rate <= 50:
        p.error("--follow-rate must be 0.5 to 50 Hz (the CM5 answers 100 status requests a second in total)")
    if args.pitch_follow and not args.follow:
        p.error("--pitch-follow needs --follow HOST (the status poll that also gives the elevation)")
    if args.pitch_follow and args.pitch_sweep is not None:
        p.error("--pitch-follow and --pitch-sweep both set the pitch: choose one")
    Sim(args).run()


if __name__ == "__main__":
    main()
