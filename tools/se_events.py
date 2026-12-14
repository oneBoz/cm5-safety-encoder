#!/usr/bin/env python3
"""Board events from the serial console log (stdlib only).

tools/serialmon.py appends everything the board prints to ../run/serial.log,
each line prefixed with the board's logger time:

    00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)
    00:00:20.16 safety: [   19.168000] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44

read_events() returns the events of the boot the board currently reports
(spec operator-console, "Event list from the serial console log"; design D4).
Lines that match no pattern are ignored, never guessed at.
"""
import os
import re
import time
from pathlib import Path

DEFAULT_LOG = Path(__file__).resolve().parents[2] / "run" / "serial.log"
TAIL_BYTES = 512 * 1024
STALE_S = 10.0
MAX_EVENTS = 50

LINE_RE = re.compile(r"^(\d\d):(\d\d):(\d\d)\.(\d\d) ([A-Za-z0-9_-]+): (.*)$")
STAMP_RE = re.compile(r"^\[\s*(\d+\.\d+)\] (.*)$")
BOOT_RE = re.compile(r"^boot id ([0-9A-F]{8}) \(")
CYCLE_RE = re.compile(r"^STATUS .* cyc_max=(\d+)us gap_max=(\d+)us")
DIAG_BOOT_RE = re.compile(r"^diag: boot id ([0-9A-F]{8}),")


def _rest(s):
    return s.strip()


def _src(s):
    return "simulator" if s == "sim" else "real encoder"


def _deg(s):
    """"+30.000" -> "30", "-2.500" -> "-2.5": a logged angle without padding."""
    v = float(s)
    return f"{v:.3f}".rstrip("0").rstrip(".") if v != 0 else "0"


# (pattern, kind, title(match), detail(match)); anchored on the message text.
PATTERNS = [
    (re.compile(r"^TRIP (\S+)(.*)$"), "trip",
     lambda m: f"Trip: {m.group(1)}", lambda m: _rest(m.group(2))),
    (re.compile(r"^also (\S+) \(latched reason unchanged\)(.*)$"), "fault",
     lambda m: f"Also: {m.group(1)}", lambda m: _rest(m.group(2))),
    (re.compile(r"^ACK accepted: running tol=(\d+\.\d+)(.*)$"), "ack",
     lambda m: "Acknowledged: running",
     lambda m: _rest(f"tolerance {m.group(1)} rad {m.group(2).strip()}")),
    (re.compile(r"^ack rejected: (\S+)(.*)$"), "ack-refused",
     lambda m: f"Acknowledgement refused: {m.group(1)}", lambda m: _rest(m.group(2))),
    (re.compile(r"^ack ignored: not tripped(.*)$"), "ack-ignored",
     lambda m: "Acknowledgement ignored: not tripped", lambda m: _rest(m.group(1))),
    (re.compile(r"^TOL (\d+\.\d+) -> (\d+\.\d+) rad \(gen (\d+)\) from (\S+)$"), "tolerance",
     lambda m: f"Tolerance {m.group(1)} → {m.group(2)} rad",
     lambda m: f"generation {m.group(3)} · from {m.group(4)}"),
    (re.compile(r"^TOL request (\d+\.\d+) rad from (\S+) not applied: (\S+) \(active (\d+\.\d+)\)$"),
     "tolerance-refused",
     lambda m: f"Tolerance {m.group(1)} refused: {m.group(3)}",
     lambda m: f"active {m.group(4)} rad · from {m.group(2)}"),
    (re.compile(r"^external channel valid$"), "channel",
     lambda m: "External channel valid", lambda m: ""),
    (re.compile(r"^external channel invalid: (\S+)$"), "channel",
     lambda m: f"External channel invalid: {m.group(1)}", lambda m: ""),
    (re.compile(r"^POS above (\d+) pos=(\d+)$"), "position",
     lambda m: f"Position above {m.group(1)}", lambda m: f"position {m.group(2)}"),
    (re.compile(r"^POS back at or below (\d+) pos=(\d+)$"), "position-back",
     lambda m: f"Position back at or below {m.group(1)}", lambda m: f"position {m.group(2)}"),
    (re.compile(r"^encoder fault declared \((\S+)\)(.*)$"), "encoder",
     lambda m: f"Encoder fault: {m.group(1)}", lambda m: _rest(m.group(2))),
    # zone inhibit (openspec add-az-el-zone-inhibit)
    (re.compile(r"^ZONE inhibit az=(\S+) el=(\S+) cell=(\d+,\d+)$"), "zone",
     lambda m: "Zone: inhibit", lambda m: f"az {m.group(1)}° · el {m.group(2)}° · cell {m.group(3)}"),
    (re.compile(r"^ZONE clear az=(\S+) el=(\S+) cell=(\d+,\d+)$"), "zone-clear",
     lambda m: "Zone: clear", lambda m: f"az {m.group(1)}° · el {m.group(2)}° · cell {m.group(3)}"),
    # manual elevation test build (openspec add-manual-elevation-test-input, D6)
    (re.compile(r"^TESTEL target=([+-]\d+\.\d+) gen=(\d+) from (\S+)$"), "test-el",
     lambda m: f"Test elevation set to {_deg(m.group(1))}°",
     lambda m: f"generation {m.group(2)} · from {m.group(3)}"),
    (re.compile(r"^TESTEL request ([+-]\d+\.\d+) from (\S+) not applied: (\S+) "
                r"\(target ([+-]\d+\.\d+)\)$"), "test-el-refused",
     lambda m: f"Test elevation {_deg(m.group(1))}° refused: {m.group(3)}",
     lambda m: f"target {_deg(m.group(4))}° · from {m.group(2)}"),
    # switchable external encoder (openspec add-switchable-ext-source, D5)
    (re.compile(r"^EXTSRC source=(sim|real) gen=(\d+) from (\S+)$"), "ext-source",
     lambda m: f"External encoder switched to the {_src(m.group(1))}",
     lambda m: f"switch {m.group(2)} · from {m.group(3)}"),
    (re.compile(r"^EXTSRC refused: (\S+) source=(sim|real) from (\S+)$"), "ext-source-refused",
     lambda m: f"Encoder switch refused: {m.group(1)}",
     lambda m: f"stays on the {_src(m.group(2))} · from {m.group(3)}"),
]

# Logged by the kernel before the boot id line; read_events turns it into an
# event at board time 0 of that boot.
# Logged by the kernel just after the boot id line (switchable bench build).
EXT_SWITCH_BUILD_RE = re.compile(r"^BENCH BUILD: external encoder switchable \(boot source (sim|real)\)$")
TEST_BUILD_RE = re.compile(r"^TEST BUILD: elevation is manual \(start ([+-]\d+\.\d+) deg, "
                           r"slew (\d+\.\d+) deg/s\)$")


def classify(message):
    """Returns (kind, title, detail) for an event message, or None."""
    for rx, kind, title, detail in PATTERNS:
        m = rx.match(message)
        if m:
            return kind, title(m), detail(m)
    return None


def _read_tail(path, nbytes):
    with open(path, "rb") as f:
        f.seek(0, os.SEEK_END)
        size = f.tell()
        f.seek(max(0, size - nbytes))
        data = f.read()
    text = data.decode("utf-8", errors="replace")
    lines = text.splitlines()
    if size > nbytes and lines:
        lines = lines[1:]          # first line is probably cut
    return lines


# Serial-only status (se_bridge.py --serial-only): the latest STATUS line of the
# newest boot, plus the build, window and tolerance-generation lines.
STATUS_RE = re.compile(
    r"^STATUS (?:running|tripped: (\S+)) pos=(\d+|untrusted)"
    r"(?: yaw=([+-]\d+\.\d+) pitch=([+-]\d+\.\d+)| ext=(\S+))"
    r" ssi_bad=(\d+) ext_rej=(\d+) cyc_max=(\d+)us gap_max=(\d+)us tol=(\d+\.\d+)"
    # zone build only (openspec add-az-el-zone-inhibit, design D8)
    r"(?: az=([+-]\d+\.\d|untrusted) el=([+-]\d+\.\d|untrusted) cell=(\d+,\d+|none)"
    r" inhibit=([01]) cause=(\S+) map=([0-9a-f]{16})( el_src=manual)?)?"
    # switchable external encoder (openspec add-switchable-ext-source)
    r"(?: ext_src=(sim|real))?$")
BUILD_RE = re.compile(r"^safety-encoder (\S+), built ")
WINDOW_RE = re.compile(r"^window \[(\d+), (\d+)\] counts, cross tolerance \d+ urad "
                       r"\(runtime bounds \[(\d+), (\d+)\]\)")
TOL_GEN_RE = re.compile(r"^TOL .*\(gen (\d+)\)")
ZONE_CFG_RE = re.compile(r"^zone inhibit: .* az window \[(-?\d+), (-?\d+)\] mdeg")


def read_serial_status(path=DEFAULT_LOG, tail_bytes=TAIL_BYTES):
    """The newest boot's latest STATUS line as a status dict shaped like the
    status interface's (se_protocol.decode_xrsp), or None if there is none.

    Fields the serial line does not carry are None: distance (the cross-check
    distance is not logged), and limits/tol_bounds when the start-up "window"
    line was not captured. "board_s" is the STATUS line's board time, used by
    the caller to tell a new line from a repeated one.
    """
    try:
        lines = _read_tail(path, tail_bytes)
    except OSError:
        return None
    build = window = zwin = None   # seen since the last boot id line (they precede it)
    boot = boot_build = boot_window = boot_zwin = None
    status = None
    gen = 0
    for line in lines:
        m = LINE_RE.match(line)
        if not m:
            continue
        source, msg = m.group(5), m.group(6)
        if source == "kernel":
            b = BUILD_RE.match(msg)
            if b:
                build = b.group(1)
                continue
            w = WINDOW_RE.match(msg)
            if w:
                window = tuple(int(x) for x in w.groups())
                continue
            z = ZONE_CFG_RE.match(msg)
            if z:
                zwin = (int(z.group(1)), int(z.group(2)))
                continue
            b = BOOT_RE.match(msg)
            if b:
                boot, boot_build, boot_window, boot_zwin = b.group(1), build, window, zwin
                build = window = zwin = None
                status, gen = None, 0
            continue
        if source != "safety" or boot is None:
            continue
        st_m = STAMP_RE.match(msg)
        if not st_m:
            continue
        board_s, msg = float(st_m.group(1)), st_m.group(2)
        g = TOL_GEN_RE.match(msg)
        if g:
            gen = int(g.group(1))
            continue
        s = STATUS_RE.match(msg)
        if s:
            status = (board_s, s.groups())
    if status is None:
        return None
    board_s, (reason, pos, yaw, pitch, ext, ssi_bad, ext_rej, _cyc, _gap, tol,
              z_az, z_el, z_cell, z_inh, z_cause, z_map, z_manual, ext_src) = status
    trusted = pos != "untrusted"
    ext_valid = ext is None
    r = dict(version="serial", source="serial", state="tripped" if reason else "running",
             reason=reason or "none", ssi_trusted=trusted, ext_valid=ext_valid,
             ext_invalid=ext, uptime_ms=int(round(board_s * 1000)), board_s=board_s,
             ssi_position=int(pos) if trusted else 0,
             yaw=float(yaw) if ext_valid else 0.0, pitch=float(pitch) if ext_valid else 0.0,
             ssi_invalid=int(ssi_bad), ext_rejected=int(ext_rej), build=boot_build or "?",
             cross_evaluated=False, distance=None, tolerance=float(tol),
             tolerance_urad=int(round(float(tol) * 1e6)), generation=gen,
             boot_id=int(boot, 16), set_not_applied=0, limits=None, tol_bounds=None)
    if boot_window:
        lmin, lmax, tmin, tmax = boot_window
        r["limits"] = dict(min=lmin, max=lmax)
        r["tol_bounds"] = dict(min=tmin / 1e6, max=tmax / 1e6)
    r["ext_switch"] = dict(source=ext_src) if ext_src else None
    r["zone"] = None
    if z_inh is not None:
        r["zone"] = dict(
            el_trusted=z_el != "untrusted",
            cell=[int(v) for v in z_cell.split(",")] if z_cell != "none" else None,
            inhibit=z_inh == "1", cause=z_cause,
            az_deg=float(z_az) if z_az != "untrusted" else None,
            el_deg=float(z_el) if z_el != "untrusted" else None,
            el_position=None, map_sha=z_map, el_manual=z_manual is not None,
            az_window=dict(min=boot_zwin[0] / 1000, max=boot_zwin[1] / 1000) if boot_zwin else None)
    return r


def read_events(board_boot_id, board_uptime_ms=None, path=DEFAULT_LOG, now=None,
                max_events=MAX_EVENTS, tail_bytes=TAIL_BYTES, stale_s=STALE_S):
    """Events of the board's current boot, newest first.

    Returns {"source", "log_boot_id", "board_boot_id", "events"} where source is
    "ok", "missing", "not-updating", "no-boot-line" or "other-boot"; events are
    only returned for "ok". Each event: {"time" (epoch s or None), "board_s",
    "kind", "title", "detail"}. "cycle" holds {"cyc_max_us", "gap_max_us"} from
    the boot's latest STATUS line (not on the status wire), or None.
    "test_build" is True when the boot's start-up log has the manual-elevation
    TEST BUILD line (that line is also listed as the boot's first event).
    """
    now = time.time() if now is None else now
    out = {"source": "ok", "log_boot_id": None, "board_boot_id": board_boot_id, "events": [],
           "log": str(path)}
    try:
        st = os.stat(path)
    except OSError:
        out["source"] = "missing"
        return out
    if now - st.st_mtime > stale_s:
        out["source"] = "not-updating"
        out["age_s"] = round(now - st.st_mtime, 1)
        return out

    current = None          # boot id of the lines being collected
    events = []
    test_build = None       # TEST BUILD match seen since the last boot id line (it precedes it)
    boot_test_build = False
    cycle = None
    offset = 1.0            # logger prefix time - safety stamp, refined from the log
    for line in _read_tail(path, tail_bytes):
        m = LINE_RE.match(line)
        if not m:
            continue                                   # line noise, partial lines
        hh, mm, ss, cc, source, msg = m.groups()
        prefix_s = int(hh) * 3600 + int(mm) * 60 + int(ss) + int(cc) / 100
        if source == "kernel":
            tb = TEST_BUILD_RE.match(msg)
            if tb:
                test_build = tb
                continue
            b = BOOT_RE.match(msg)
            if b:                                      # a new boot starts here
                current, events, cycle = b.group(1), [], None
                boot_test_build = test_build is not None
                if test_build is not None:
                    events.append({"board_s": 0.0, "kind": "test-build",
                                   "title": "Test build: elevation is manual",
                                   "detail": f"start {_deg(test_build.group(1))}° · "
                                             f"slew {_deg(test_build.group(2))}°/s"})
                test_build = None
                continue
            xb = EXT_SWITCH_BUILD_RE.match(msg)
            if xb and current is not None:
                events.append({"board_s": 0.0, "kind": "ext-switch-build",
                               "title": "Bench build: external encoder switchable",
                               "detail": f"boot source: {_src(xb.group(1))}"})
                continue
            b = DIAG_BOOT_RE.match(msg)
            if b and b.group(1) != current:
                if current is not None:                # boot boundary whose start line we missed
                    events, cycle = [], None
                    boot_test_build = False
                current = b.group(1)
            continue
        if source != "safety":
            continue
        st_m = STAMP_RE.match(msg)
        board_s = None
        if st_m:
            board_s = float(st_m.group(1))
            msg = st_m.group(2)
            offset = prefix_s - board_s
        cm = CYCLE_RE.match(msg)
        if cm:
            cycle = {"cyc_max_us": int(cm.group(1)), "gap_max_us": int(cm.group(2))}
            continue
        c = classify(msg)
        if c is None:
            continue                                   # STATUS and anything unknown
        if board_s is None:
            board_s = prefix_s - offset
        kind, title, detail = c
        events.append({"board_s": round(board_s, 3), "kind": kind, "title": title, "detail": detail})

    out["log_boot_id"] = current
    out["cycle"] = None
    out["test_build"] = False
    if current is None:
        out["source"] = "no-boot-line"
        return out
    if board_boot_id is None or int(current, 16) != int(board_boot_id):
        out["source"] = "other-boot"
        return out
    for e in events:
        e["time"] = (now - (board_uptime_ms / 1000.0 - e["board_s"])) if board_uptime_ms is not None else None
    out["events"] = list(reversed(events))[:max_events]
    out["cycle"] = cycle
    out["test_build"] = boot_test_build
    return out
