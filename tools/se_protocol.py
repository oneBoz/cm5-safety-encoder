#!/usr/bin/env python3
"""Frontend protocol of the safety monitor (stdlib only).

Status:     XREQ v1..v4 (12 B) -> XRSP v1 (76 B) / v2 (96 B) / v3 (112 B) / v4 (156 B),
            SHA-256 checked (v4: zone inhibit, openspec add-az-el-zone-inhibit)
Tolerance:  XSET (56 B, HMAC)  ->  XSAK (60 B, HMAC)

Spec: openspec/changes/add-runtime-cross-tolerance/specs/frontend-status-interface.
Used by se_tol.py (command line) and se_bridge.py (web page).
"""
import hashlib
import hmac
import socket
import struct
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEFAULT_KEY_PATH = REPO / "secrets" / "tol_key.bin"
DEFAULT_HOST = "192.168.2.49"
DEFAULT_PORT = 5002

REASONS = ["none", "power-up", "under-limit", "over-limit", "encoder-fault", "ext-fault",
           "discrepancy", "overrun", "output-mismatch", "net-stale"]
TOL_RESULTS = ["applied", "out-of-bounds", "running", "bad-boot-id", "replay", "bad-parameter",
               "timeout"]
PARAM_CROSS_TOL = 1
PARAM_TEST_EL = 2      # manual elevation target, int32 mdeg (EL_SOURCE=manual builds)
PARAM_EXT_SOURCE = 3   # external encoder source, 0 real / 1 simulator (EXT_SWITCH=1 builds)
EXT_SOURCES = ("real", "sim")

XREQ = struct.Struct(">4sB3xI")
XRSP_HEAD = struct.Struct(">4sBBBBIIIiiII8s")      # bytes 0..43
XRSP_V2_TAIL = struct.Struct(">IIIII")             # bytes 44..63
XRSP_V3_LIMITS = struct.Struct(">IIII")            # bytes 64..79
XRSP_V4_ZONE = struct.Struct(">BBHHHiiI16sii")     # bytes 80..123 (core/status_codec.h)
XSET_BODY = struct.Struct(">4sBBHIQI")             # bytes 0..23
XSAK_BODY = struct.Struct(">4sBBHIQII")            # bytes 0..27
XRSP_V1_SIZE, XRSP_V2_SIZE, XRSP_V3_SIZE, XSET_SIZE, XSAK_SIZE = 76, 96, 112, 56, 60
XRSP_V4_SIZE = 156
_XRSP_LAYOUT = {1: (XRSP_V1_SIZE, 44), 2: (XRSP_V2_SIZE, 64), 3: (XRSP_V3_SIZE, 80),
                4: (XRSP_V4_SIZE, 124)}  # size, hashed
ZONE_CAUSES = ["none", "zone", "position", "outside", "tripped"]


class ProtocolError(Exception):
    pass


# ------------------------------------------------------------------ key

def load_key(path=None):
    """Reads the 32-byte key; raises ProtocolError naming the file if unusable."""
    p = Path(path) if path else DEFAULT_KEY_PATH
    try:
        key = p.read_bytes()
    except OSError as e:
        raise ProtocolError(f"tolerance key {p}: {e.strerror} (run scripts/gen_tol_key.sh)") from None
    if len(key) != 32:
        raise ProtocolError(f"tolerance key {p}: {len(key)} bytes, must be exactly 32")
    if not any(key):
        raise ProtocolError(f"tolerance key {p}: all zero")
    return key


class Counter:
    """Strictly increasing request counter: microseconds since the epoch, so it
    keeps increasing across tool restarts without a state file (design D6)."""

    def __init__(self):
        self.last = 0

    def next(self):
        self.last = max(self.last + 1, time.time_ns() // 1000)
        return self.last


# ------------------------------------------------------------------ status

def encode_xreq(request_id, version=2):
    return XREQ.pack(b"XREQ", version, request_id & 0xFFFFFFFF)


def decode_xrsp(data, expect_id=None):
    """Returns a dict for a valid v1..v4 response; raises ProtocolError otherwise."""
    if len(data) not in (XRSP_V1_SIZE, XRSP_V2_SIZE, XRSP_V3_SIZE, XRSP_V4_SIZE):
        raise ProtocolError(f"bad length {len(data)}")
    (magic, ver, state, reason, flags, rid, uptime, pos, yaw, pitch,
     ssi_bad, ext_rej, build) = XRSP_HEAD.unpack(data[:44])
    if magic != b"XRSP" or _XRSP_LAYOUT.get(ver, (None,))[0] != len(data):
        raise ProtocolError(f"bad magic/version {magic!r}/{ver} for {len(data)} bytes")
    hashed = _XRSP_LAYOUT[ver][1]
    if not hmac.compare_digest(hashlib.sha256(data[:hashed]).digest(), data[hashed:hashed + 32]):
        raise ProtocolError("HASH MISMATCH")
    if expect_id is not None and rid != expect_id:
        raise ProtocolError(f"request id {rid} != {expect_id}")
    r = dict(version=ver, state="tripped" if state else "running",
             reason=REASONS[reason] if reason < len(REASONS) else f"?{reason}",
             ssi_trusted=bool(flags & 1), ext_valid=bool(flags & 2), request_id=rid,
             uptime_ms=uptime, ssi_position=pos, yaw=yaw / 1e6, pitch=pitch / 1e6,
             ssi_invalid=ssi_bad, ext_rejected=ext_rej, build=build.decode("ascii", "replace"))
    if ver >= 2:
        tol, gen, boot, dist, not_applied = XRSP_V2_TAIL.unpack(data[44:64])
        r.update(cross_evaluated=bool(flags & 4), tolerance=tol / 1e6, tolerance_urad=tol,
                 generation=gen, boot_id=boot, distance=dist / 1e6 if flags & 4 else None,
                 set_not_applied=not_applied)
    if ver >= 3:
        lmin, lmax, tmin, tmax = XRSP_V3_LIMITS.unpack(data[64:80])
        r.update(limits=dict(min=lmin, max=lmax), tol_bounds=dict(min=tmin / 1e6, max=tmax / 1e6),
                 tol_bounds_urad=dict(min=tmin, max=tmax))
    if ver >= 4:
        r["zone"] = decode_zone_block(data[80:124])
        r["ext_switch"] = decode_ext_switch(data[80])
    return r


def decode_ext_switch(flags):
    """v4 flags 0x20/0x40 (add-switchable-ext-source): None unless the build is
    switchable, else {"source": "sim" | "real"}."""
    if not flags & 0x20:
        return None
    return dict(source="sim" if flags & 0x40 else "real")


def decode_zone_block(block):
    """The v4 zone block: None for a single-axis build, else a dict."""
    (zflags, cause, col, row, _res, az, el, el_pos, sha,
     wmin, wmax) = XRSP_V4_ZONE.unpack(block)
    if not zflags & 0x01:
        return None
    inside = bool(zflags & 0x04)
    return dict(el_trusted=bool(zflags & 0x02), cell=[col, row] if inside else None,
                inhibit=bool(zflags & 0x08), el_manual=bool(zflags & 0x10),
                cause=ZONE_CAUSES[cause] if cause < len(ZONE_CAUSES) else f"?{cause}",
                az_deg=az / 1000, el_deg=el / 1000, el_position=el_pos,
                map_sha=sha.decode("ascii", "replace"),
                az_window=dict(min=wmin / 1000, max=wmax / 1000))


# ------------------------------------------------------------------ tolerance

def encode_xset(key, boot_id, counter, value_urad, param=PARAM_CROSS_TOL):
    # The value is u32 on the wire; parameter 2 sends a signed int32 (two's complement).
    body = XSET_BODY.pack(b"XSET", 1, param, 0, boot_id, counter, value_urad & 0xFFFFFFFF)
    return body + hmac.new(key, body, hashlib.sha256).digest()


def decode_xsak(data, key):
    """Returns a dict for an authentic XSAK; raises ProtocolError otherwise."""
    if len(data) != XSAK_SIZE:
        raise ProtocolError(f"bad length {len(data)}")
    body = data[:28]
    if not hmac.compare_digest(hmac.new(key, body, hashlib.sha256).digest(), data[28:]):
        raise ProtocolError("XSAK HMAC mismatch (wrong key or altered reply)")
    magic, ver, result, _res, boot, counter, active, gen = XSAK_BODY.unpack(body)
    if magic != b"XSAK" or ver != 1:
        raise ProtocolError(f"bad magic/version {magic!r}/{ver}")
    return dict(result=TOL_RESULTS[result] if result < len(TOL_RESULTS) else f"?{result}",
                result_code=result, boot_id=boot, counter=counter, tolerance=active / 1e6,
                tolerance_urad=active, generation=gen,
                value_i32=active - (1 << 32) if active & 0x80000000 else active)


def rad_to_urad(rad):
    return int(round(rad * 1e6))


# ------------------------------------------------------------------ client

class Client:
    """UDP client for one board."""

    def __init__(self, host=DEFAULT_HOST, port=DEFAULT_PORT, timeout=0.2, key=None):
        self.addr = (host, port)
        self.timeout = timeout
        self.key = key
        self.counter = Counter()
        self._rid = int(time.time()) & 0xFFFF0000
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    def close(self):
        self.sock.close()

    def _exchange(self, payload, accept, timeout):
        """Sends payload, returns the first reply for which accept() returns a value.
        A network error (link down while the board is off: "Host is down",
        "No route to host") is reported as ProtocolError, like no reply."""
        try:
            self.sock.sendto(payload, self.addr)
        except OSError as e:
            raise ProtocolError(f"cannot reach {self.addr[0]}:{self.addr[1]}: {e.strerror or e}") from None
        deadline = time.monotonic() + timeout
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                return None
            self.sock.settimeout(left)
            try:
                data, _ = self.sock.recvfrom(256)
            except socket.timeout:
                return None
            except OSError as e:
                raise ProtocolError(f"receive from {self.addr[0]}:{self.addr[1]} failed: {e.strerror or e}") from None
            r = accept(data)
            if r is not None:
                return r

    def status(self, version=3):
        """One status request; returns the decoded dict or raises ProtocolError."""
        self._rid = (self._rid + 1) & 0xFFFFFFFF
        rid = self._rid
        errors = []

        def accept(data):
            try:
                return decode_xrsp(data, rid)
            except ProtocolError as e:
                errors.append(str(e))
                return None

        r = self._exchange(encode_xreq(rid, version), accept, self.timeout)
        if r is None:
            raise ProtocolError(errors[-1] if errors else
                                f"no status reply from {self.addr[0]}:{self.addr[1]}")
        return r

    def set_tolerance(self, value_urad, retries=3, boot_id=None):
        """Sends XSET; returns the decoded XSAK dict. Each retry uses a fresh
        counter. Raises ProtocolError if no authentic reply arrives."""
        return self._set(PARAM_CROSS_TOL, value_urad, retries, boot_id)

    def set_test_el(self, mdeg, retries=3, boot_id=None):
        """Sets the manual elevation target (EL_SOURCE=manual builds only).
        The XSAK's value_i32 is the target in mdeg."""
        return self._set(PARAM_TEST_EL, int(mdeg), retries, boot_id)

    def set_ext_source(self, source, retries=3, boot_id=None):
        """Switches the external encoder source ("sim" or "real"; EXT_SWITCH=1
        builds only, accepted only while tripped). The XSAK's value_i32 is the
        source in force (0 real, 1 sim) and generation the switch count."""
        return self._set(PARAM_EXT_SOURCE, EXT_SOURCES.index(source), retries, boot_id)

    def _set(self, param, value, retries, boot_id):
        if self.key is None:
            raise ProtocolError("no key loaded")
        if boot_id is None:
            boot_id = self.status(2)["boot_id"]
        errors = []
        for _ in range(retries):
            counter = self.counter.next()

            def accept(data, counter=counter):
                if data[:4] != b"XSAK":
                    return None
                try:
                    r = decode_xsak(data, self.key)
                except ProtocolError as e:
                    errors.append(str(e))
                    return None
                return r if r["counter"] == counter else None

            r = self._exchange(encode_xset(self.key, boot_id, counter, value, param), accept,
                               self.timeout)
            if r is not None:
                return r
        if errors:
            raise ProtocolError(errors[-1])
        raise ProtocolError("no XSAK reply (wrong key? unauthenticated requests are ignored)")

    def verified_tolerance(self):
        """Signed read (design D8): an out-of-bounds request (value 0) is
        refused, and its authenticated XSAK carries the active tolerance."""
        r = self.set_tolerance(0)
        if r["result"] != "out-of-bounds":
            raise ProtocolError(f"unexpected result {r['result']} for the signed read")
        return r
