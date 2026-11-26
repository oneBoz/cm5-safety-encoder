#!/usr/bin/env python3
"""Cross-check tolerance tool for the safety monitor (stdlib only).

  se_tol.py get                 active tolerance from a status v2 reply (unsigned)
  se_tol.py get --verified      the same, confirmed by an HMAC-signed reply
  se_tol.py set 0.05            request a new tolerance in rad
  se_tol.py watch               live view: theta_ssi, raw yaw, distance (from the board), tolerance

Rules enforced by the board (spec position-cross-check):
  - a tighter (smaller) value is applied at any time;
  - a looser value only while the system is tripped (else result "running");
  - running again after a trip needs `ack` on the serial console;
  - the value returns to the build-time default at every restart.

Options: --host (default 192.168.2.49), --port (5002), --key (secrets/tol_key.bin).
Exit status: 0 on success / applied, 1 on any failure or refusal.
"""
import argparse
import math
import sys
import time

import se_protocol as sp


def theta_ssi(position):
    return (position % 4096) * 2 * math.pi / 4096


def cmd_get(c, a):
    s = c.status(2)
    line = (f"tolerance {s['tolerance']:.6f} rad (generation {s['generation']}, boot id "
            f"{s['boot_id']:08X}) state {s['state']}" + (f" ({s['reason']})" if s['state'] == "tripped" else ""))
    if a.verified:
        c.key = sp.load_key(a.key)
        v = c.verified_tolerance()
        if v["tolerance_urad"] != s["tolerance_urad"] and v["generation"] == s["generation"]:
            print(f"MISMATCH: status says {s['tolerance']:.6f}, signed reply says {v['tolerance']:.6f}")
            return 1
        line = (f"tolerance {v['tolerance']:.6f} rad (generation {v['generation']}, boot id "
                f"{v['boot_id']:08X}) VERIFIED (HMAC) state {s['state']}")
    print(line)
    return 0


def cmd_set(c, a):
    c.key = sp.load_key(a.key)
    want = sp.rad_to_urad(a.value)
    s = c.status(2)
    if s.get("distance") is not None and a.value < s["distance"]:
        print(f"WARNING: the channels differ by {s['distance']:.6f} rad now; a tolerance of "
              f"{a.value:.6f} will trip `discrepancy` after 20 ms" +
              (" (system is running)" if s["state"] == "running" else ""))
    if want > s["tolerance_urad"] and s["state"] == "running":
        print("note: loosening is only applied while tripped; the board will refuse it")
    r = c.set_tolerance(want, retries=a.retries, boot_id=s["boot_id"])
    print(f"{r['result']}: requested {want / 1e6:.6f} rad, active {r['tolerance']:.6f} rad "
          f"(generation {r['generation']})")
    if r["result"] == "timeout":
        s = c.status(2)
        print(f"outcome checked by status: active {s['tolerance']:.6f} rad, generation {s['generation']}")
    return 0 if r["result"] == "applied" else 1


def cmd_watch(c, a):
    period = 1.0 / a.rate
    n = 0
    print("  time   state       theta_ssi  yaw (raw)   distance   tolerance  margin   gen")
    try:
        while a.count == 0 or n < a.count:
            t = time.monotonic()
            try:
                s = c.status(2)
            except sp.ProtocolError as e:
                print(f"  {e}")
            else:
                ts = theta_ssi(s["ssi_position"]) if s["ssi_trusted"] else float("nan")
                te = s["yaw"] if s["ext_valid"] else float("nan")
                d = s["distance"]
                dist = f"{d:9.6f}" if d is not None else "     n/a "
                margin = f"{s['tolerance'] - d:+.4f}" if d is not None else "   n/a "
                state = s["state"] if s["state"] == "running" else s["reason"][:11]
                print(f"{s['uptime_ms'] / 1000:7.2f}  {state:<11} {ts:9.6f}  {te:+9.6f}  {dist}  "
                      f"{s['tolerance']:9.6f}  {margin}  {s['generation']:4d}", flush=True)
            n += 1
            time.sleep(max(0.0, period - (time.monotonic() - t)))
    except KeyboardInterrupt:
        pass
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--host", default=sp.DEFAULT_HOST)
    p.add_argument("--port", type=int, default=sp.DEFAULT_PORT)
    p.add_argument("--key", default=None, help="key file (default secrets/tol_key.bin)")
    p.add_argument("--timeout", type=float, default=0.2, help="reply timeout, s")
    sub = p.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("get")
    g.add_argument("--verified", action="store_true", help="confirm with an HMAC-signed reply")
    s = sub.add_parser("set")
    s.add_argument("value", type=float, help="tolerance in rad")
    s.add_argument("--retries", type=int, default=3)
    w = sub.add_parser("watch")
    w.add_argument("--rate", type=float, default=20.0, help="polls per second")
    w.add_argument("--count", type=int, default=0, help="stop after N polls (0 = forever)")
    a = p.parse_args(argv)

    c = sp.Client(a.host, a.port, timeout=a.timeout)
    try:
        return {"get": cmd_get, "set": cmd_set, "watch": cmd_watch}[a.cmd](c, a)
    except sp.ProtocolError as e:
        print(f"error: {e}")
        return 1
    finally:
        c.close()


if __name__ == "__main__":
    sys.exit(main())
