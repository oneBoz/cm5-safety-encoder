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


class Misc(unittest.TestCase):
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
