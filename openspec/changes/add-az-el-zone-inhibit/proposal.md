# Proposal

## Why

The monitor watches one axis against a 1-D window. The next set-up points an azimuth/elevation mount, with a multiturn encoder on azimuth and a singleturn encoder on elevation. It must signal **"don't point here"** for 2-D keep-out zones, live, the way `docs/encoder_polygon_inhibit_map.html` sketches it. The operator must also see the zones, the pointer, and the inhibit state in the operator console. The sketch is only a concept page: it tests cells at their centre and is not connected to any hardware.

## What Changes

- **Second encoder.** A singleturn SSI encoder on elevation is read every 1 ms cycle on core 1, next to the azimuth (AHM58N multiturn) encoder. It has its own trust tracking (the same rules as `EncoderMonitor`).
- **Axis angles.**
  - Raw counts become signed degrees through build-time settings: a zero count and a gear ratio per axis.
  - Azimuth is **absolute across turns** (for example −270° … +270°), not modulo 360.
  - A build-time check refuses settings that would put an encoder's wrap point inside the travel.
- **Built-in zone map.**
  - Keep-out polygons in degrees live in a repo file (`zones/az_el.json`).
  - A Mac tool turns them into a generated bitmap header with a SHA-256. It marks every cell the polygon touches, then grows the zone by a margin.
  - The firmware looks up one cell per cycle.
  - Changing zones means editing the file, rebuilding and flashing. Nothing is uploaded at run time.
- **New live inhibit output (GPIO, fail-safe).**
  - Driven high only while the board is running, both encoders are trusted, and the cell is 0.
  - Low (inhibit) otherwise, which includes outside the map's extents.
  - It is **not latched**: it clears by itself when the pointer leaves the zone. A hysteresis ring stops it chattering at a zone edge.
  - Its readback is checked every cycle; a mismatch latches a relay trip.
- **The existing relay is unchanged in kind.** It stays the latched trip for faults, supervision and the limit window, which is now set in azimuth degrees as the hard stop outside the map.
- **External cross-check.** The external channel's pitch, report-only today, is cross-checked against elevation the same way yaw is checked against azimuth.
- **Status and log.**
  - Status gains az, el, the cell, the inhibit state and the map's hash.
  - The boot log prints the map's size, resolution and hash.
  - Entering and leaving a zone are logged events.
- **Operator console.** A zone map panel draws the zones from the repo file with a live cursor and the inhibit state, in the style of the sketch. It warns when the board's map hash differs from the file's.

**Effect on the safe state and fault reaction:**
- The relay's safe state (de-energised, latched, `ack` to clear) and its trip reasons are unchanged. They gain the new fault sources:
  - the elevation encoder fault;
  - the pitch discrepancy;
  - the inhibit readback mismatch.
- The new inhibit output has its own safe state, **inhibit active (pin low)**. Every unknown leads there: an untrusted encoder, a tripped board, booting, a lost supply or a cut wire.
- The inhibit never energises the relay and never clears a trip.

**Out of scope:**
- Uploading or changing zones at run time (signed upload like XSET).
- Zones that change with time or speed.
- More than two axes.
- Moving the mount: the board signals inhibit; acting on it is the mount controller's job.
- Choosing the elevation encoder model; this change records what it needs from that encoder.
- Certification: the device remains an educational demonstrator.

## Capabilities

### New Capabilities
- `zone-inhibit`: two-axis (az/el) position from the two encoders, the built-in keep-out map, and the live fail-safe inhibit output with its readback, events and status fields.
- `zone-map-view`: the operator console's zone map panel: zones, live cursor, inhibit state, and the map-hash comparison with the board.

### Modified Capabilities
None in `openspec/specs/`. The encoder acquisition, safe output, cross-check and status interface behaviour this change extends is specified in the still-active change `add-ssi-position-limit-monitor`. `design.md` lists those effects. Delta specs against them are written once that change is archived and its specs are main specs.

## Impact

- **core/:**
  - a second `EncoderMonitor` instance;
  - new axis conversion and zone lookup (pure functions, host-tested);
  - `Monitor::Step` inputs and outputs gain elevation and the inhibit;
  - `StatusSnapshot`, the status codec and the log text gain the new fields.
- **firmware/:**
  - a second SSI data line, and possibly a second clock, depending on the elevation encoder's frame;
  - the inhibit GPIO with readback;
  - cycle-time budget: a second SSI read is about 155 µs, against a worst cycle of 163 µs seen today in a 1000 µs cycle.
- **config:** per-axis zero, ratio, travel, resolution and margin; the inhibit GPIO; the window limits in azimuth degrees.
- **New:**
  - `zones/az_el.json`;
  - `tools/zone_map.py` with `--check`;
  - the generated `firmware/zone_map.h`.
- **tools/:** se_bridge status fields and the zone panel in `se_bridge_page.html`; serial-only mode parses the new STATUS fields.
- **Hardware:** an elevation encoder, a second RS-422 receiver channel, and an inhibit output driver; `docs/wiring.html` and `docs/bringup.md` must be updated.
- **Tests:**
  - host unit tests for axis conversion, the lookup, inhibit logic and hysteresis;
  - tests for map generation (any touched cell counts, margin, hash);
  - the bridge and console tests.
