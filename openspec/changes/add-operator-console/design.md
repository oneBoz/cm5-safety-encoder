# Design

## Context

See proposal.md for the motivation. Today:
- `tools/se_bridge.py` serves `tools/se_bridge_page.html`, a tolerance-only page. It relays `GET /api/status` (XRSP v2) and `POST /api/tol` (XSET/XSAK) and holds the key. Its protections are 127.0.0.1 only, a token, `Host` and `Origin` checks (`add-runtime-cross-tolerance` D10).
- The board's events (trips, acknowledgements, `TOL` lines, channel changes) exist only as serial console lines. `../tools/serialmon.py` appends everything the board prints to `../run/serial.log` (about 2 MB after one day of bring-up), as raw lines prefixed by the board's own logger time:

```
00:00:00.96 kernel: boot id 257EF03A (4 hardware random words, 9 samples)
00:00:20.16 safety: [   19.168000] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44
00:00:30.99 kernel: diag: boot id 257EF03A, XSET forwarded 13, ...      (every 10 s)
00:00:33.99 safety: [   33.004000] STATUS tripped: power-up ...             (every 1 s)
```

- The XRSP v2 reply is full (96 bytes); the travel window is not on the wire.
- The approved layout is the mockup "Safety Monitor Operator Console" (artboards: running · light, tripped · dark, tighten-below-distance alert).

## Goals / Non-Goals

**Goals:**
- **Build the page as approved.** Keep the mockup's sections and states, follow Apple's Human Interface Guidelines, and keep the page a single file with no external resources, so it works offline.
- **Show nothing the board didn't say for this boot.** Limits come from the board, events are matched by boot id, and stale values are blanked.
- **Keep the firmware change to one read-only addition.**

**Non-Goals:**
- A web framework or build step. The page stays plain HTML, CSS and JS, served by the stdlib bridge.
- Parsing every serial line. Only the event kinds listed in D4 are shown.

## Decisions

### D1. Status response version 3 carries the build-time values

`BuildXrspV3` writes the v2 body (version byte 3), then `LIMIT_MIN`, `LIMIT_MAX`, `CROSS_TOL_MIN_URAD` and `CROSS_TOL_MAX_URAD`, then SHA-256 over bytes 0–79 (112 bytes in total). The values come from a `StatusLimits` struct whose defaults are the `cfg` constants, so host tests can vary them. `StatusResponder` answers versions 1, 2 and 3; the buffer grows to 112 bytes.

- *Alternative: the bridge parses `core/config.h`.* Rejected. It drifts from the firmware actually deployed, for example after editing the config without redeploying.
- *Alternative: extend v2 in place.* Rejected. It would break `se_protocol.py` and any frontend that checks the v2 length.

### D2. The page talks only to the bridge

| Endpoint | Content |
|---|---|
| `GET /` | the console page (no token needed; contains no secrets) |
| `GET /api/status` | XRSP v3 decoded to JSON, plus `"ok": true`; on no reply or a bad hash: 502 with `"ok": false` |
| `GET /api/events` | `{"source": "ok"\|"missing"\|"not-updating"\|"other-boot"\|"no-boot-line", "log_boot_id", "board_boot_id", "events": [...]}` (newest first, ≤ 50) |
| `POST /api/tol` | unchanged: `{"value": rad}`, which returns the XSAK as JSON |

All `/api/` paths need the token and the `Host` check, and POST needs the `Origin` check too (the existing code). `/api/events` needs the board's current boot id, so the bridge caches it from the latest valid status, and answers `no-boot-line` until it has one.

### D3. Board-not-responding logic is on the page

The page polls `/api/status` every 100 ms and keeps the time of the last valid reply. After 2 s with none, it switches to the not-responding state: grey banner, values "—", controls disabled, chart gap. Doing this on the page also covers the bridge itself dying (fetch errors). The bridge never repeats an old status: each `/api/status` is a fresh UDP exchange.

### D4. Events are read from the serial log, matched by boot id

On each `/api/events` call, at most 2 per second (cached in between):

1. `stat` the log. If it is missing → `missing`. If its mtime is older than 10 s while the board answers → `not-updating`. The board prints a STATUS line every second, so a live monitor always updates the file.
2. Read the last 512 KiB, as bytes, decoded with errors replaced: the log can hold line noise from power cycles.
3. Find the last line matching `kernel: boot id ([0-9A-F]{8}) \(`. If there is none → `no-boot-line`. If its id differs from the board's → `other-boot`. Otherwise take the lines after it.
4. Classify lines with anchored patterns on the text after the `safety:` / `status:` prefix:

| Pattern | Kind | Title on the page |
|---|---|---|
| `TRIP <reason>` | trip | Trip: \<reason\> |
| `also <reason>` | fault | Also: \<reason\> |
| `ACK accepted: running tol=<x>` | ack | Acknowledged: running |
| `ack rejected: <reason>` | ack-refused | Acknowledgement refused: \<reason\> |
| `TOL <a> -> <b> rad (gen <n>) from <ip>` | tolerance | Tolerance \<a\> → \<b\> rad |
| `TOL request <v> rad from <ip> not applied: <r> ...` | tolerance-refused | Tolerance \<v\> refused: \<r\> |
| `external channel valid` / `invalid: <r>` | channel | External channel valid / invalid |
| `encoder fault declared (<r>)` | encoder | Encoder fault: \<r\> |

Detail text is the rest of the line, for example `pos=150000`. STATUS, diag and unknown lines are skipped. One event at power-up (the power-up trip) is expected.

5. Wall-clock time:
   - Lines with a `[ seconds ]` stamp use the same origin as the status `uptime_ms`, so their wall time is `now − (uptime_now − stamp)`.
   - Other lines use the logger prefix, which counts from the board's start and is within about 1 s of that origin.
   - The page shows `HH:MM:SS` local time.

- *Alternative: derive events from status changes.* Rejected. A trip and an `ack` between two polls would vanish, and refused requests and `also` lines are not in the status at all.
- *Alternative: send events over UDP.* Rejected for now (out of scope). It needs a new protocol, and the serial log already holds everything.

### D5. Page structure and look (Human Interface Guidelines)

**Sections**, as in the mockup, top to bottom:
- a large-title header with board address, build, boot id and uptime, plus a connection pill;
- the state banner, with symbol and title per state;
- Position (SSI) and External encoder side by side, stacking below about 700 px;
- Cross-check: three figures and a 60 s chart;
- Tolerance;
- Events;
- Diagnostics.

**Look:**
- system font stack (`-apple-system, BlinkMacSystemFont, …`);
- grouped inset sections, 12 px corner radius;
- section headers in 13 px uppercase in the secondary text colour;
- rows at least 44 px tall;
- light and dark colours through `prefers-color-scheme`, with the accessible high-contrast system colours wherever text sits on a colour (light: green `#248A3D`, red `#D70015`, orange `#C93400`, blue `#0040DD`; dark: `#30D158`, `#FF6961`, `#FF9F0A`, `#409CFF`);
- symbols are inline stroke SVG, never emoji.

**Confirmation:**
- a native `<dialog>` opened with `showModal()`, which gives a focus trap, and Esc means Cancel;
- Cancel has `autofocus`, so it is the default;
- the destructive button is red and labelled "Tighten and Trip".

**Chart:** a `<canvas>` sized by `devicePixelRatio`.
- y axis from 0 to 1.2 × the largest of distance and tolerance in the window;
- the tolerance is drawn as a dashed step line;
- the distance is a solid line with gaps where it is not evaluated;
- tripped intervals are shaded.

**Input:** a number field with − and + buttons (0.005 rad steps), with min and max taken from the v3 bounds. A value outside the bounds is reported locally and not sent.

### D6. Testing without the encoder or the board

- **Fake board:** answers v3. With `--log PATH` it writes serial-style lines in the firmware's format: the boot-id line at start, the safety events, `TOL` lines, and a STATUS line each second. It takes `--limits MIN MAX`.
- **Bridge tests (Python):** for `/api/events`, cover these cases:
  - `ok`;
  - `other-boot`, with a log holding a different boot id;
  - `missing`;
  - `not-updating`, with a log mtime set into the past;
  - classification of each kind in D4, from lines copied from the real board log.
- **Browser check:** headless Chrome over DevTools, as in `add-runtime-cross-tolerance` 5.2. It drives the page against the fake board through these steps:
  1. running;
  2. tightening below the distance, which opens the alert;
  3. Cancel, which sends nothing;
  4. confirm, which leads to a trip;
  5. killing the fake board, which shows not responding within 2 s.

### D7. GPIO, timing budget

GPIO and the safety cycle are unchanged. Version 3 adds about 16 bytes of building and one more SHA-256 block on core 0 per request, under 20 µs, within the existing 100 replies/s limit.

## Risks / Trade-offs

- **[The serial log format couples the page to the firmware's log text]** → The patterns are tested against lines copied from the real log, and lines that don't match are ignored, never misread. The firmware's `FormatEvent`/`FormatTolChange` strings are already pinned by host tests.
- **[`serialmon.py` not running, or the log rotated]** → The `missing` and `not-updating` states are shown plainly. The page never shows old events as current.
- **[The log grows without bound (about 2 MB/day)]** → Only the last 512 KiB is read. An event older than that tail is not shown, which is acceptable for a live console. The boot-id line may then fall outside the tail; it is still found, because the diag line repeats the boot id every 10 s. The parser accepts `boot id X` from the `diag:` line as the boot marker when the start line is not in the tail.
- **[Wall-clock times are approximate (about 1 s for lines without a `[ ]` stamp)]** → Safety events all carry the stamp. Only channel lines from core 0 may be off by about 1 s.
- **[The page looks authoritative, but it is a view]** → The not-responding state blanks values. The banner and the events say what the board reported, and the board still decides every change.

## Migration Plan

1. Archive `add-ssi-position-limit-monitor`, then `add-runtime-cross-tolerance`, then this change.
2. Deploy the firmware with version 3 using `scripts/deploy.sh`. Versions 1 and 2 keep working, so `frontend_check.py` and `se_tol.py` are unaffected.
3. `tools/se_bridge.py` now serves the console; the tolerance-only page is replaced.
4. Rollback: redeploy the previous `k.img`. The bridge falls back to v2 when v3 gets no reply: the gauge then shows "limits unavailable".

## Open Questions

None that affect the specs or tasks. The visual details can be adjusted on the approved mockup's canvas before the browser check.
