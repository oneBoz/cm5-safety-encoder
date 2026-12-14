#!/usr/bin/env python3
"""add-runtime-cross-tolerance 4.1: tools/se_protocol.py against the golden
vectors and the C++ parser. Run: python3 -m unittest tests/tools/test_se_protocol.py
(from the repo root; `make -C tests pytools` builds the harness first)."""
import subprocess
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import se_protocol as sp  # noqa: E402

TEST_KEY = bytes(range(32))
HARNESS = REPO / "tests" / "build" / "xset_check"


def golden(name):
    return bytes.fromhex((REPO / "tests" / "golden" / name).read_text().strip())


class Golden(unittest.TestCase):
    def test_v1_golden(self):
        r = sp.decode_xrsp(golden("xrsp_golden.hex"), 42)
        self.assertEqual((r["version"], r["state"], r["reason"], r["ssi_position"]),
                         (1, "tripped", "over-limit", 200001))

    def test_v2_golden(self):
        r = sp.decode_xrsp(golden("xrsp_v2_golden.hex"), 42)
        self.assertEqual(r["version"], 2)
        self.assertEqual(r["tolerance_urad"], 50000)
        self.assertEqual(r["generation"], 3)
        self.assertEqual(r["boot_id"], 0xA1B2C3D4)
        self.assertAlmostEqual(r["distance"], 0.0244)
        self.assertEqual(r["set_not_applied"], 7)
        self.assertTrue(r["cross_evaluated"])

    def test_v3_golden(self):
        r = sp.decode_xrsp(golden("xrsp_v3_golden.hex"), 42)
        self.assertEqual(r["version"], 3)
        self.assertEqual(r["limits"], {"min": 10000, "max": 200000})
        self.assertEqual(r["tol_bounds_urad"], {"min": 10000, "max": 500000})
        self.assertAlmostEqual(r["tol_bounds"]["max"], 0.5)
        self.assertEqual(r["tolerance_urad"], 50000)       # v2 fields still decoded
        self.assertEqual(r["boot_id"], 0xA1B2C3D4)

    def test_xsak_golden(self):
        r = sp.decode_xsak(golden("xsak_golden.hex"), TEST_KEY)
        self.assertEqual(r["result"], "running")
        self.assertEqual(r["counter"], 0x0102030405060708)
        self.assertEqual(r["tolerance_urad"], 100000)
        self.assertEqual(r["generation"], 3)

    def test_every_bit_flip_rejected(self):
        for name, size, dec in (("xrsp_golden.hex", 44, lambda d: sp.decode_xrsp(d)),
                                ("xrsp_v2_golden.hex", 64, lambda d: sp.decode_xrsp(d)),
                                ("xrsp_v3_golden.hex", 80, lambda d: sp.decode_xrsp(d)),
                                ("xsak_golden.hex", 60, lambda d: sp.decode_xsak(d, TEST_KEY))):
            data = golden(name)
            for byte in range(size):
                for bit in range(8):
                    b = bytearray(data)
                    b[byte] ^= 1 << bit
                    with self.assertRaises(sp.ProtocolError, msg=f"{name} byte {byte} bit {bit}"):
                        dec(bytes(b))

    def test_wrong_key_rejected(self):
        with self.assertRaises(sp.ProtocolError):
            sp.decode_xsak(golden("xsak_golden.hex"), bytes(32 * [7]))


class XsetAgainstCpp(unittest.TestCase):
    @unittest.skipUnless(HARNESS.exists(), "build with: make -C tests pytools")
    def test_cpp_parser_accepts_python_xset(self):
        m = sp.encode_xset(TEST_KEY, 0xA1B2C3D4, 0x0102030405060708, 50000)
        self.assertEqual(len(m), 56)
        out = subprocess.run([str(HARNESS), TEST_KEY.hex(), m.hex()], capture_output=True, text=True)
        self.assertEqual(out.stdout.split(), ["OK", "1", str(0xA1B2C3D4), str(0x0102030405060708), "50000"])
        bad = bytearray(m)
        bad[21] ^= 1
        out = subprocess.run([str(HARNESS), TEST_KEY.hex(), bad.hex()], capture_output=True, text=True)
        self.assertTrue(out.stdout.startswith("FAIL"))

    @unittest.skipUnless(HARNESS.exists(), "build with: make -C tests pytools")
    def test_cpp_parser_accepts_test_el_negative(self):
        # add-manual-elevation-test-input: parameter 2 carries a signed int32 in mdeg.
        m = sp.encode_xset(TEST_KEY, 7, 9, -20000, sp.PARAM_TEST_EL)
        out = subprocess.run([str(HARNESS), TEST_KEY.hex(), m.hex()], capture_output=True, text=True)
        self.assertEqual(out.stdout.split(), ["OK", "2", "7", "9", str(-20000 & 0xFFFFFFFF)])
        bad = bytearray(m)
        bad[5] = sp.PARAM_CROSS_TOL   # the parameter byte is signed too
        out = subprocess.run([str(HARNESS), TEST_KEY.hex(), bad.hex()], capture_output=True, text=True)
        self.assertTrue(out.stdout.startswith("FAIL"))


    @unittest.skipUnless(HARNESS.exists(), "build with: make -C tests pytools")
    def test_cpp_parser_accepts_ext_source(self):
        # add-switchable-ext-source: parameter 3 carries 0 (real) or 1 (simulator).
        for source, v in (("real", 0), ("sim", 1)):
            m = sp.encode_xset(TEST_KEY, 7, 10 + v, sp.EXT_SOURCES.index(source), sp.PARAM_EXT_SOURCE)
            out = subprocess.run([str(HARNESS), TEST_KEY.hex(), m.hex()], capture_output=True, text=True)
            self.assertEqual(out.stdout.split(), ["OK", "3", "7", str(10 + v), str(v)])


class Misc(unittest.TestCase):
    def test_ext_switch_flags(self):
        # add-switchable-ext-source: v4 flags 0x20/0x40 in any build kind.
        self.assertIsNone(sp.decode_ext_switch(0x0f))
        self.assertIsNone(sp.decode_ext_switch(0x40))          # 0x40 alone means nothing
        self.assertEqual(sp.decode_ext_switch(0x20), {"source": "real"})
        self.assertEqual(sp.decode_ext_switch(0x6f), {"source": "sim"})
        self.assertIsNone(sp.decode_zone_block(sp.XRSP_V4_ZONE.pack(0x60, 0, 0, 0, 0, 0, 0, 0, b"0" * 16, 0, 0)))

    def test_test_el_xsak_value_and_zone_flag(self):
        # add-manual-elevation-test-input: the XSAK value is the signed target; flag 0x10.
        import hashlib, hmac
        body = sp.XSAK_BODY.pack(b"XSAK", 1, 0, 0, 7, 9, -20000 & 0xFFFFFFFF, 4)
        r = sp.decode_xsak(body + hmac.new(TEST_KEY, body, hashlib.sha256).digest(), TEST_KEY)
        self.assertEqual((r["result"], r["value_i32"], r["generation"]), ("applied", -20000, 4))
        block = sp.XRSP_V4_ZONE.pack(0x13, 0, 1, 2, 0, 0, 45000, 512, b"0" * 16, 0, 0)
        self.assertTrue(sp.decode_zone_block(block)["el_manual"])
        block = sp.XRSP_V4_ZONE.pack(0x03, 0, 1, 2, 0, 0, 45000, 512, b"0" * 16, 0, 0)
        self.assertFalse(sp.decode_zone_block(block)["el_manual"])

    def test_counter_strictly_increasing(self):
        c = sp.Counter()
        vals = [c.next() for _ in range(1000)]
        self.assertTrue(all(b > a for a, b in zip(vals, vals[1:])))

    def test_load_key_errors(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "k.bin"
            with self.assertRaises(sp.ProtocolError):
                sp.load_key(p)
            p.write_bytes(bytes(31))
            with self.assertRaises(sp.ProtocolError):
                sp.load_key(p)
            p.write_bytes(bytes(32))
            with self.assertRaises(sp.ProtocolError):
                sp.load_key(p)
            p.write_bytes(TEST_KEY)
            self.assertEqual(sp.load_key(p), TEST_KEY)


if __name__ == "__main__":
    unittest.main()
