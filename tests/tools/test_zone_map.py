#!/usr/bin/env python3
"""add-az-el-zone-inhibit: tools/zone_map.py (design D4, D7). Run from the repo root:
python3 -m unittest -v tests/tools/test_zone_map.py
"""
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import zone_map as zm  # noqa: E402


def small(polygon, margin=0.0, travel=((0, 10), (0, 5)), cell=1.0):
    return zm.build({"travel": {"az_deg": list(travel[0]), "el_deg": list(travel[1])},
                     "cell_deg": cell, "margin_deg": margin,
                     "zones": [{"name": "t", "polygon": polygon}]}, "test")


TRI = [[1.2, 1.2], [3.4, 1.2], [1.2, 3.4]]   # long edge: az + el = 4.6 deg


def cells(grid):
    return {(c, r) for r, row in enumerate(grid) for c, v in enumerate(row) if v}


class RasterTest(unittest.TestCase):
    def test_partly_covered_cell_is_inhibit(self):
        # Spec "Partly covered cell": the triangle covers 18 % of cell (2, 2)
        # (deg 2..3 x 2..3), a corner sliver; the cell's centre lies outside it.
        m = small(TRI)
        self.assertIn((2, 2), cells(m.enter))
        self.assertFalse(zm.point_in_polygon((2500, 2500), [(1200, 1200), (3400, 1200), (1200, 3400)]))

    def test_cell_outside_polygon_is_allowed(self):
        m = small(TRI)
        self.assertEqual(cells(m.enter), {(1, 1), (2, 1), (3, 1), (1, 2), (2, 2), (1, 3)})

    def test_border_contact_counts(self):
        # A vertex exactly on a cell corner touches all four cells around it.
        m = small([[2.0, 2.0], [2.5, 1.5], [2.5, 2.5]], travel=((0, 10), (0, 5)))
        self.assertTrue({(1, 1), (1, 2), (2, 1), (2, 2)} <= cells(m.enter))

    def test_polygon_inside_one_cell(self):
        m = small([[4.2, 2.2], [4.8, 2.2], [4.5, 2.8]])
        self.assertEqual(cells(m.enter), {(4, 2)})

    def test_margin_and_ring_widths(self):
        # One cell, margin 1.5 deg -> grown by ceil(1.5/1) = 2 cells; ring 1 more.
        m = small([[4.2, 2.2], [4.8, 2.2], [4.5, 2.8]], margin=1.5,
                  travel=((0, 12), (0, 8)))
        self.assertEqual(cells(m.enter), {(c, r) for c in range(2, 7) for r in range(0, 5)})
        self.assertEqual(cells(m.exit), {(c, r) for c in range(1, 8) for r in range(0, 6)})

    def test_travel_must_be_whole_cells(self):
        with self.assertRaises(zm.ZoneError):
            small([[1, 1], [2, 1], [1, 2]], travel=((0, 10.5), (0, 5)))


class HashTest(unittest.TestCase):
    def test_canonical_bytes_and_hash(self):
        # 10 x 5 map with only cell (0, 0) set and no margin: the layout is
        # header <iiiHH, then the enter bits, then the exit bits, LSB first.
        m = small([[0.2, 0.2], [0.8, 0.2], [0.5, 0.8]])
        enter = bytearray(7); enter[0] = 0x01                       # cell (0,0)
        exit_ = bytearray(7); exit_[0] = 0x03; exit_[1] = 0x0c      # (0,0),(1,0),(0,1),(1,1)
        want = struct.pack("<iiiHH", 0, 0, 1000, 10, 5) + bytes(enter) + bytes(exit_)
        self.assertEqual(m.canonical(), want)
        self.assertEqual(m.sha16(), hashlib.sha256(want).hexdigest()[:16])

    def test_api_matches_header_hash(self):
        m = zm.load(REPO / "zones" / "az_el.json")
        api = m.to_api()
        self.assertEqual(api["sha"], m.sha16())
        self.assertIn(m.sha256().hex(), zm.header(m))
        self.assertEqual(len(api["enter"]), m.rows)
        self.assertEqual(len(api["enter"][0]), m.cols)


class CheckTest(unittest.TestCase):
    def test_repo_header_up_to_date(self):
        self.assertEqual(zm.main(["--check"]), 0, "run: python3 tools/zone_map.py")

    def test_check_reports_stale_header(self):
        # Spec "Map out of date": edited zone file, header not regenerated.
        with tempfile.TemporaryDirectory() as d:
            zones, out = Path(d) / "z.json", Path(d) / "h.h"
            data = {"travel": {"az_deg": [0, 10], "el_deg": [0, 5]}, "cell_deg": 1,
                    "margin_deg": 0, "zones": [{"polygon": [[1, 1], [3, 1], [1, 3]]}]}
            zones.write_text(json.dumps(data))
            args = ["--zones", str(zones), "--out", str(out)]
            self.assertEqual(zm.main(args + ["--check"]), 1)        # missing
            self.assertEqual(zm.main(args), 0)
            self.assertEqual(zm.main(args + ["--check"]), 0)
            data["zones"][0]["polygon"][1] = [4, 1]
            zones.write_text(json.dumps(data))
            self.assertEqual(zm.main(args + ["--check"]), 1)        # stale

    def test_bad_zone_file(self):
        with tempfile.TemporaryDirectory() as d:
            zones = Path(d) / "z.json"
            zones.write_text("{not json")
            self.assertEqual(zm.main(["--zones", str(zones), "--check"]), 2)


if __name__ == "__main__":
    unittest.main()
