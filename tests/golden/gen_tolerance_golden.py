#!/usr/bin/env python3
"""Independent (stdlib) encoder for the golden XRSP v2 and XSAK vectors.

Written from the spec tables in
openspec/changes/add-runtime-cross-tolerance/specs/frontend-status-interface/spec.md,
not from the C++ code, so the C++ builders are checked against a second
implementation. Run from the repo root:

    python3 tests/golden/gen_tolerance_golden.py

The key is a fixed TEST key (bytes 0x00..0x1f), never the real one.
"""
import hashlib
import hmac
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
TEST_KEY = bytes(range(32))


def urad(rad):
    u = rad * 1e6
    return int(u + 0.5) if u >= 0 else int(u - 0.5)


def xrsp_v2():
    # Same measurement fields as xrsp_golden.hex (tripped, over-limit, ...),
    # plus the version 2 fields.
    flags = 0x01 | 0x04           # SSI trusted, ext invalid, cross evaluated
    head = struct.pack(">4sBBBBIIIiiII8s",
                       b"XRSP", 2, 1, 3, flags, 42, 123456, 200001,
                       urad(-1.5708), urad(0.125), 7, 4, b"SE-0.1.0")
    tail = struct.pack(">IIIII", 50000, 3, 0xA1B2C3D4, urad(0.0244), 7)
    body = head + tail
    assert len(body) == 64
    return body + hashlib.sha256(body).digest()


def xrsp_v3():
    # v2 fields with version byte 3, then the build-time limits (spec:
    # add-operator-console frontend-status-interface "Status response version 3").
    flags = 0x01 | 0x04
    head = struct.pack(">4sBBBBIIIiiII8s",
                       b"XRSP", 3, 1, 3, flags, 42, 123456, 200001,
                       urad(-1.5708), urad(0.125), 7, 4, b"SE-0.1.0")
    tail = struct.pack(">IIIII", 50000, 3, 0xA1B2C3D4, urad(0.0244), 7)
    limits = struct.pack(">IIII", 10000, 200000, 10000, 500000)
    body = head + tail + limits
    assert len(body) == 80
    return body + hashlib.sha256(body).digest()


def xsak():
    body = struct.pack(">4sBBHIQII", b"XSAK", 1, 2, 0, 0xA1B2C3D4,
                       0x0102030405060708, 100000, 3)
    assert len(body) == 28
    return body + hmac.new(TEST_KEY, body, hashlib.sha256).digest()


def main():
    for name, data in (("xrsp_v2_golden.hex", xrsp_v2()), ("xrsp_v3_golden.hex", xrsp_v3()),
                       ("xsak_golden.hex", xsak())):
        (HERE / name).write_text(data.hex() + "\n")
        print(f"wrote tests/golden/{name} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
