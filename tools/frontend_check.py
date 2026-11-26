#!/usr/bin/env python3
"""Reference frontend for the status interface (XREQ / XRSP), stdlib only.

Sends 12-byte XREQ datagrams to the monitor (default 192.168.2.49:5002),
validates each 76-byte XRSP (length, magic, version, request id, and the
SHA-256 over bytes 0..43), and prints the decoded state.

  frontend_check.py                         one request
  frontend_check.py --count 0 --rate 10     poll forever at 10 Hz
  frontend_check.py --flood 1000            1000 requests in 1 s, count answers
  frontend_check.py --verify-hex FILE       validate a hex-encoded XRSP (no network)

Exit status is non-zero if any received response fails validation.
"""
import argparse
import hashlib
import socket
import struct
import sys
import time

XREQ = struct.Struct(">4sB3xI")
XRSP_HEAD = struct.Struct(">4sBBBBIIIiiII8s")  # bytes 0..43
REASONS = ["none", "power-up", "under-limit", "over-limit", "encoder-fault", "ext-fault",
           "discrepancy", "overrun", "output-mismatch", "net-stale"]


def decode(data, expect_id=None):
    """Returns (ok, text, fields)."""
    if len(data) != 76:
        return False, f"bad length {len(data)}", None
    (magic, ver, state, reason, flags, rid, uptime, pos, yaw, pitch,
     ssi_bad, ext_rej, build) = XRSP_HEAD.unpack(data[:44])
    if magic != b"XRSP" or ver != 1:
        return False, f"bad magic/version {magic!r}/{ver}", None
    if hashlib.sha256(data[:44]).digest() != data[44:76]:
        return False, "HASH MISMATCH", None
    if expect_id is not None and rid != expect_id:
        return False, f"request id {rid} != {expect_id}", None
    f = dict(state="tripped" if state else "running", reason=REASONS[reason] if reason < len(REASONS) else f"?{reason}",
             ssi_trusted=bool(flags & 1), ext_valid=bool(flags & 2), request_id=rid, uptime_ms=uptime,
             ssi_position=pos, yaw=yaw / 1e6, pitch=pitch / 1e6, ssi_invalid=ssi_bad, ext_rejected=ext_rej,
             build=build.decode("ascii", "replace"))
    text = (f"#{rid} {f['state']}" + (f" ({f['reason']})" if state else "") +
            f" up={uptime / 1000:.3f}s pos={pos}{'' if f['ssi_trusted'] else '(untrusted)'}"
            f" yaw={f['yaw']:+.6f} pitch={f['pitch']:+.6f}{'' if f['ext_valid'] else '(ext invalid)'}"
            f" ssi_bad={ssi_bad} ext_rej={ext_rej} build={f['build']} hash=ok")
    return True, text, f


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--host", default="192.168.2.49")
    p.add_argument("--port", type=int, default=5002)
    p.add_argument("--count", type=int, default=1, help="requests to send (0 = forever)")
    p.add_argument("--rate", type=float, default=10.0, help="requests per second")
    p.add_argument("--timeout", type=float, default=0.2, help="reply timeout, s")
    p.add_argument("--flood", type=int, default=0, metavar="N", help="send N requests within 1 s")
    p.add_argument("--verify-hex", metavar="FILE")
    p.add_argument("--quiet", action="store_true")
    a = p.parse_args()

    if a.verify_hex:
        data = bytes.fromhex(open(a.verify_hex).read().strip())
        ok, text, _ = decode(data)
        print(("OK   " if ok else "FAIL ") + text)
        return 0 if ok else 1

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    addr = (a.host, a.port)

    if a.flood:
        s.settimeout(0.0)
        t0 = time.monotonic()
        for i in range(a.flood):
            s.sendto(XREQ.pack(b"XREQ", 1, i), addr)
            target = t0 + (i + 1) / a.flood
            while time.monotonic() < target:
                time.sleep(0.0002)
        s.settimeout(0.3)
        got = bad = 0
        try:
            while True:
                data, _ = s.recvfrom(256)
                ok, _, _ = decode(data)
                got += 1
                bad += not ok
        except (socket.timeout, BlockingIOError):
            pass
        print(f"flood: sent {a.flood} in {time.monotonic() - t0 - 0.3:.2f}s, answered {got}, invalid {bad}")
        return 1 if bad else 0

    s.settimeout(a.timeout)
    failures = sent = 0
    rid = int(time.time()) & 0xFFFF0000
    while a.count == 0 or sent < a.count:
        rid = (rid + 1) & 0xFFFFFFFF
        t = time.monotonic()
        s.sendto(XREQ.pack(b"XREQ", 1, rid), addr)
        sent += 1
        try:
            while True:
                data, _ = s.recvfrom(256)
                ok, text, f = decode(data, rid)
                if ok or f is None and "request id" not in text:
                    break
        except socket.timeout:
            print(f"#{rid} no reply within {a.timeout * 1000:.0f} ms")
            failures += 1
            continue
        dt = (time.monotonic() - t) * 1000
        if not ok:
            failures += 1
            print(f"FAIL #{rid} {text}")
        elif not a.quiet:
            print(f"{text} rtt={dt:.1f}ms")
        if a.count == 0 or sent < a.count:
            time.sleep(max(0.0, 1.0 / a.rate - (time.monotonic() - t)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
