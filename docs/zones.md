# Keep-out zones (az/el zone inhibit)

The two-axis build (`make ZONE=1`) drives an **inhibit output** that goes low
(inhibit) while the mount points into a keep-out zone. The zones are built into
the firmware. To change them, edit the zone file, regenerate the map, rebuild,
and flash. Nothing is uploaded at run time. The design is in
`openspec/changes/add-az-el-zone-inhibit/`.

## The zone file: `zones/az_el.json`

```json
{
  "travel": {"az_deg": [-270, 270], "el_deg": [0, 90]},
  "cell_deg": 1.0,
  "margin_deg": 2.0,
  "zones": [
    {"name": "building", "polygon": [[-110.8, 76.2], [0.0, 84.5], [110.8, 65.8]]}
  ]
}
```

| Field | Meaning |
|---|---|
| `travel` | The map's range in degrees. Azimuth is absolute across turns (−270 means 270° the other way, not +90). It must equal `AZ_TRAVEL_*` and `EL_TRAVEL_*` in `core/config.h`, and be a whole number of cells. |
| `cell_deg` | Cell size, the same for both axes. It must equal `ZONE_CELL_MDEG` in `core/config.h`. |
| `margin_deg` | Every zone is grown by this much, rounded up to whole cells. Set it to at least (top slew speed × reaction time of whatever acts on the inhibit) plus the encoder error. |
| `zones` | One or more polygons. Each point is `[azimuth, elevation]` in degrees, and a polygon has at least 3 points. |

How a polygon becomes cells:

1. Every cell the polygon **touches** is inhibit. That includes cells it only grazes or touches on a border, so a cell is never treated as safe just because its centre lies outside.
2. The result grows by ⌈margin / cell⌉ cells in all 8 directions.
3. One more ring around that is the **exit ring**. Once the inhibit is set, it clears only when the pointer leaves the ring, so it can't chatter on a zone edge.

Outside the travel, the output always reads inhibit.

## Regenerate the map

```sh
python3 tools/zone_map.py           # writes firmware/zone_map.h, prints its hash
python3 tools/zone_map.py --check   # exit 1 if firmware/zone_map.h is out of date
```

`firmware/zone_map.h` is generated, so never edit it by hand. It is checked in, so
a build needs no Python. `make -C tests pytools` runs the `--check`. The build
also fails if the file's travel or cell size disagrees with `core/config.h`.

The hash is SHA-256 over the map. The firmware prints the first 16 hex digits
at boot (`ZONE map 540x90 @1.0deg sha=…`) and in every STATUS line. The operator
console computes the same hash from the zone file and warns when the two differ.

## Testing the zones with only the azimuth encoder

To try the polygons before an elevation encoder is fitted, use the bench-only
build `make ZONE=1 EL_SOURCE=manual`. In this build the elevation is a number
set from the operator console (type it, click a row of the map, or drag the
handle on the map's elevation axis), and the
board slews to it at 30°/s. Everything else is unchanged: the map, the margin,
the exit ring and the inhibit output. Boot it from RAM only, never flash it,
and never use it on a mount that can move. The steps, the simulator command
line and what to expect are in [bringup.md](bringup.md) §7.3.
