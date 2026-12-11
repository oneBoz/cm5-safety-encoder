#!/usr/bin/env python3
"""Zone map generator (openspec add-az-el-zone-inhibit, design D4 and D7).

Reads the keep-out zones (polygons in degrees) from zones/az_el.json and
writes firmware/zone_map.h: two bitmaps and their SHA-256.

  enter  a cell is 1 if any part of it lies within a polygon, then the zone
         is grown by ceil(margin / cell) cells (Chebyshev, so diagonals count)
  exit   the enter map grown by one more cell: the firmware's hysteresis ring

All arithmetic is in integer millidegrees, so the map and its hash are exact
and the same on every machine. The operator console imports this module, so
its hash and the firmware's cannot disagree.

  python3 tools/zone_map.py            regenerate firmware/zone_map.h
  python3 tools/zone_map.py --check    exit 1 if the header is missing or stale
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ZONES = ROOT / "zones" / "az_el.json"
HEADER = ROOT / "firmware" / "zone_map.h"


class ZoneError(ValueError):
    pass


def mdeg(v):
    return int(round(float(v) * 1000))


class ZoneMap:
    """The rasterised map. Bit (c, r) is index r*cols + c, LSB first in each byte;
    row 0 is the lowest elevation."""

    def __init__(self, az_min, el_min, cell, cols, rows, enter, exit_, polygons, margin, source):
        self.az_min, self.el_min, self.cell = az_min, el_min, cell
        self.cols, self.rows = cols, rows
        self.enter, self.exit = enter, exit_          # lists of rows of 0/1
        self.polygons, self.margin, self.source = polygons, margin, source

    @staticmethod
    def pack(grid, cols, rows):
        out = bytearray((cols * rows + 7) // 8)
        for r in range(rows):
            for c in range(cols):
                if grid[r][c]:
                    i = r * cols + c
                    out[i >> 3] |= 1 << (i & 7)
        return bytes(out)

    def canonical(self):
        head = struct.pack("<iiiHH", self.az_min, self.el_min, self.cell, self.cols, self.rows)
        return head + self.pack(self.enter, self.cols, self.rows) + self.pack(self.exit, self.cols, self.rows)

    def sha256(self):
        return hashlib.sha256(self.canonical()).digest()

    def sha16(self):
        return self.sha256().hex()[:16]

    def to_api(self):
        """What the operator console serves at /api/zones."""
        return {
            "source": self.source,
            "az_min_mdeg": self.az_min, "el_min_mdeg": self.el_min, "cell_mdeg": self.cell,
            "cols": self.cols, "rows": self.rows, "margin_mdeg": self.margin,
            "sha": self.sha16(),
            "enter": ["".join("1" if v else "0" for v in row) for row in self.enter],
            "exit": ["".join("1" if v else "0" for v in row) for row in self.exit],
            "polygons": [{"name": n, "points": [[a / 1000, e / 1000] for a, e in pts]}
                         for n, pts in self.polygons],
        }


# ------------------------------------------------------------ geometry (exact)

def _cross(o, a, b):
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def _on_segment(p, a, b):
    return (_cross(a, b, p) == 0 and min(a[0], b[0]) <= p[0] <= max(a[0], b[0])
            and min(a[1], b[1]) <= p[1] <= max(a[1], b[1]))


def _segments_meet(p1, p2, q1, q2):
    d1, d2 = _cross(q1, q2, p1), _cross(q1, q2, p2)
    d3, d4 = _cross(p1, p2, q1), _cross(p1, p2, q2)
    if ((d1 > 0 > d2) or (d1 < 0 < d2)) and ((d3 > 0 > d4) or (d3 < 0 < d4)):
        return True
    return (_on_segment(p1, q1, q2) or _on_segment(p2, q1, q2)
            or _on_segment(q1, p1, p2) or _on_segment(q2, p1, p2))


def point_in_polygon(p, poly):
    """True if p is inside poly or on its boundary."""
    n = len(poly)
    for i in range(n):
        if _on_segment(p, poly[i], poly[(i + 1) % n]):
            return True
    inside = False
    x, y = p
    for i in range(n):
        (xi, yi), (xj, yj) = poly[i], poly[i - 1]
        if (yi > y) != (yj > y):
            # x < xi + (y - yi) * (xj - xi) / (yj - yi), without division
            lhs = (x - xi) * (yj - yi)
            rhs = (y - yi) * (xj - xi)
            if (lhs < rhs) if yj > yi else (lhs > rhs):
                inside = not inside
    return inside


def cell_touched(x0, y0, x1, y1, poly):
    """True if the closed rectangle [x0,x1] x [y0,y1] and the polygon overlap."""
    corners = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
    if any(x0 <= px <= x1 and y0 <= py <= y1 for px, py in poly):
        return True
    if any(point_in_polygon(c, poly) for c in corners):
        return True
    n = len(poly)
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        for j in range(4):
            if _segments_meet(a, b, corners[j], corners[(j + 1) % 4]):
                return True
    return False


def grow(grid, k):
    """Chebyshev dilation by k cells."""
    if k <= 0:
        return [row[:] for row in grid]
    rows, cols = len(grid), len(grid[0])
    out = [[0] * cols for _ in range(rows)]
    for r in range(rows):
        for c in range(cols):
            if grid[r][c]:
                for rr in range(max(0, r - k), min(rows, r + k + 1)):
                    row = out[rr]
                    for cc in range(max(0, c - k), min(cols, c + k + 1)):
                        row[cc] = 1
    return out


# ------------------------------------------------------------ build

def build(data, source="zones/az_el.json"):
    try:
        az0, az1 = (mdeg(v) for v in data["travel"]["az_deg"])
        el0, el1 = (mdeg(v) for v in data["travel"]["el_deg"])
        cell = mdeg(data["cell_deg"])
        margin = mdeg(data.get("margin_deg", 0))
        zones = data["zones"]
    except (KeyError, TypeError, ValueError) as e:
        raise ZoneError(f"{source}: missing or bad field ({e})")
    if cell <= 0 or az1 <= az0 or el1 <= el0 or margin < 0:
        raise ZoneError(f"{source}: travel, cell_deg and margin_deg must be positive ranges")
    if (az1 - az0) % cell or (el1 - el0) % cell:
        raise ZoneError(f"{source}: the travel must be a whole number of cells")
    cols, rows = (az1 - az0) // cell, (el1 - el0) // cell
    if cols > 65535 or rows > 65535:
        raise ZoneError(f"{source}: too many cells")
    grid = [[0] * cols for _ in range(rows)]
    polygons = []
    for i, z in enumerate(zones):
        name = str(z.get("name", f"zone {i + 1}"))
        pts = [(mdeg(a), mdeg(e)) for a, e in z["polygon"]]
        if len(pts) < 3:
            raise ZoneError(f"{source}: zone '{name}' needs at least 3 points")
        polygons.append((name, pts))
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        # Candidate cells: the bounding box plus one cell each side, so a cell
        # that only touches the polygon on its border is tested too.
        c_lo = max(0, (min(xs) - az0) // cell - 1)
        c_hi = min(cols - 1, (max(xs) - az0) // cell + 1)
        r_lo = max(0, (min(ys) - el0) // cell - 1)
        r_hi = min(rows - 1, (max(ys) - el0) // cell + 1)
        for r in range(r_lo, r_hi + 1):
            for c in range(c_lo, c_hi + 1):
                if not grid[r][c]:
                    x0, y0 = az0 + c * cell, el0 + r * cell
                    if cell_touched(x0, y0, x0 + cell, y0 + cell, pts):
                        grid[r][c] = 1
    enter = grow(grid, -(-margin // cell))
    exit_ = grow(enter, 1)
    return ZoneMap(az0, el0, cell, cols, rows, enter, exit_, polygons, margin, source)


def load(path=ZONES):
    path = Path(path)
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except OSError as e:
        raise ZoneError(f"{path}: cannot read ({e.strerror})")
    except json.JSONDecodeError as e:
        raise ZoneError(f"{path}: not valid JSON ({e})")
    try:
        source = path.resolve().relative_to(ROOT).as_posix()   # same header on Windows
    except ValueError:
        source = path.name
    return build(data, source)


def _hex_rows(data, per_line=16):
    return "\n".join("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + per_line]) + ","
                     for i in range(0, len(data), per_line))


def header(zm):
    enter = zm.pack(zm.enter, zm.cols, zm.rows)
    exit_ = zm.pack(zm.exit, zm.cols, zm.rows)
    sha = zm.sha256()
    return f"""// firmware/zone_map.h - GENERATED by tools/zone_map.py from {zm.source}.
// Do not edit: change the zone file and run python3 tools/zone_map.py.
// {zm.cols} x {zm.rows} cells of {zm.cell / 1000:g} deg, margin {zm.margin / 1000:g} deg,
// {len(zm.polygons)} zone(s), sha256 {sha.hex()}
#ifndef SE_FIRMWARE_ZONE_MAP_H
#define SE_FIRMWARE_ZONE_MAP_H

#include <stdint.h>
#include "core/config.h"
#include "core/zone.h"

namespace se {{
namespace zonemap {{

constexpr int32_t  AZ_MIN_MDEG = {zm.az_min};
constexpr int32_t  EL_MIN_MDEG = {zm.el_min};
constexpr int32_t  CELL_MDEG   = {zm.cell};
constexpr uint16_t COLS        = {zm.cols};
constexpr uint16_t ROWS        = {zm.rows};

static_assert(AZ_MIN_MDEG == cfg::AZ_TRAVEL_MIN_MDEG &&
              AZ_MIN_MDEG + (int32_t)COLS * CELL_MDEG == cfg::AZ_TRAVEL_MAX_MDEG,
              "zones/az_el.json azimuth travel must match AZ_TRAVEL in core/config.h");
static_assert(EL_MIN_MDEG == cfg::EL_TRAVEL_MIN_MDEG &&
              EL_MIN_MDEG + (int32_t)ROWS * CELL_MDEG == cfg::EL_TRAVEL_MAX_MDEG,
              "zones/az_el.json elevation travel must match EL_TRAVEL in core/config.h");
static_assert(CELL_MDEG == cfg::ZONE_CELL_MDEG,
              "zones/az_el.json cell_deg must match ZONE_CELL_MDEG in core/config.h");

const uint8_t ENTER[{len(enter)}] = {{
{_hex_rows(enter)}
}};

const uint8_t EXIT[{len(exit_)}] = {{
{_hex_rows(exit_)}
}};

const uint8_t SHA256[32] = {{
{_hex_rows(sha)}
}};

// Constant-initialised (no function-local static: no guard calls on bare metal).
const ZoneMap MAP = {{AZ_MIN_MDEG, EL_MIN_MDEG, CELL_MDEG, COLS, ROWS, ENTER, EXIT, SHA256}};
inline const ZoneMap &Map() {{ return MAP; }}

}} // namespace zonemap
}} // namespace se

#endif
"""


def main(argv=None):
    ap = argparse.ArgumentParser(description="Generate firmware/zone_map.h from the zone file.")
    ap.add_argument("--zones", default=str(ZONES), help="zone file (default zones/az_el.json)")
    ap.add_argument("--out", default=str(HEADER), help="header to write (default firmware/zone_map.h)")
    ap.add_argument("--check", action="store_true", help="exit 1 if the header is missing or stale")
    a = ap.parse_args(argv)
    try:
        zm = load(a.zones)
    except ZoneError as e:
        print(f"zone_map: {e}", file=sys.stderr)
        return 2
    text = header(zm)
    out = Path(a.out)
    if a.check:
        if not out.exists() or out.read_text(encoding="utf-8") != text:
            print(f"zone_map: out of date: {out.name} (edit {zm.source}, then run "
                  f"python3 tools/zone_map.py)", file=sys.stderr)
            return 1
        print(f"zone_map: {out.name} up to date, sha {zm.sha16()}")
        return 0
    out.write_text(text, encoding="utf-8")
    print(f"zone_map: wrote {out.name}: {zm.cols}x{zm.rows} @{zm.cell / 1000:g}deg, "
          f"{sum(map(sum, zm.enter))} inhibit cells, sha {zm.sha16()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
