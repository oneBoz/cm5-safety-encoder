# Tasks

## 1. Key handling

- [x] 1.1 Add `scripts/gen_tol_key.sh`:
  - it writes 32 random bytes to `secrets/tol_key.bin` with mode 600;
  - it refuses to overwrite an existing key unless given `--force`.

  Add `secrets/` and `firmware/tol_key.inc` to `.gitignore`. Verify:
  - running the script twice leaves the first key in place;
  - `git status` does not list `secrets/` (manual check).
- [x] 1.2 Add the firmware `Makefile` rule that generates `firmware/tol_key.inc` from the key file. It fails with a message naming `secrets/tol_key.bin` if the file is missing, not exactly 32 bytes, or all zero. Make `scripts/deploy.sh` check for the key before building. Verify:
  - each of the three bad cases fails the build with that message;
  - a valid key builds (build check).

## 2. Core logic (host-tested)

- [x] 2.1 Add `CROSS_TOL_MIN_RAD` (0.01) and `CROSS_TOL_MAX_RAD` (0.50) to `core/config.h`, overridable with `CFG_`, plus static_asserts for 0 < MIN ≤ `CROSS_TOL_RAD` ≤ MAX < π. Extend `tests/config_check.sh` with bad-value builds. Verify that each one fails with an error naming the constant (build check).
- [x] 2.2 Implement `core/hmac_sha256` on top of `core/sha256`, with a constant-time tag compare. Verify with host tests against RFC 4231 test cases 1–4, 6 and 7, and that a compare of tags differing in any one byte returns false (host unit test).
- [x] 2.3 Make the `CrossCheck` tolerance settable at runtime, without resetting the persistence timer. Verify with host tests:
  - all existing cross-check tests still pass;
  - new test "Tightened below the present distance": 0.08 rad distance, tolerance set to 0.05 at t, discrepancy declared at t + 21 ms at the latest (host unit test).
- [x] 2.4 Add `Monitor::SetTolerance` with the apply rule, bounds re-check and generation counter. Add the active tolerance, generation and cross-evaluated flag to `StatusSnapshot`. Make the `ack` condition use the active tolerance. Verify with one host test per scenario in `position-cross-check` "Active cross-check tolerance", "Tolerance bounds" and "Tolerance change apply rule". Include:
  - tightening while running;
  - loosening refused while running;
  - loosening while tripped, which stays tripped;
  - same value, with the generation unchanged;
  - `ack` accepted at a 0.15 rad distance after loosening to 0.20 (host unit test).
- [x] 2.5 Extend `core/status_codec`:
  - `XREQ` v1/v2 parsing;
  - the 96-byte `XRSP` v2;
  - `ParseXset` (length, magic, version, HMAC);
  - `BuildXsak`;
  - `SetGuard`: boot id check, highest-counter tracking (consumed by every request with a valid HMAC and boot id), and a 10/s window.

  Verify with host tests:
  - v2 offsets;
  - every single-bit flip in bytes 0–63 breaking the hash;
  - wrong-key and wrong-length rejection;
  - `replay` for a repeated counter;
  - `bad-boot-id`;
  - "Rejected loosening cannot be replayed later";
  - the 11th request within 1 s ignored;
  - a v1 response byte-identical to the existing golden file (host unit test).
- [x] 2.6 Generate golden `XRSP` v2 and `XSAK` vectors in Python with a fixed test key, as `tests/golden/xrsp_v2_golden.hex` and `tests/golden/xsak_golden.hex`. Verify that the C++ builders reproduce them byte for byte (host unit test).
- [x] 2.7 Add ` tol=` to `FormatStatus`, and show the active tolerance in the accepted-`ack` log line. Add the log lines for applied and refused changes: old and new value, generation, source IP, result. Verify with host tests of the exact strings from the "Tolerance changes are logged" scenarios (host unit test).

## 3. Firmware integration

- [x] 3.1 Add the request mailbox (core 0 → core 1) and the result mailbox (core 1 → core 0) to `SharedState`. Core 1 reads the request mailbox at cycle start, before `Step`. Extend `tests/stress` so core 0 posts requests while core 1 cycles. Verify under TSan for `STRESS_SECONDS=30`:
  - no data race;
  - every posted sequence number gets exactly one result (host stress test).
- [x] 3.2 Generate the boot id in `CKernel::Initialize`: SHA-256 over 4 words from `CBcmRandomNumberGenerator`, plus `CNTPCT` samples after USB enumeration and after link-up; 0 becomes 1. Log it at start. Verify on target:
  - the boot id appears on serial;
  - over 5 power cycles, all 5 values are non-zero and distinct (on-target serial log check).
- [x] 3.3 Extend `StatusServerTask`:
  - dispatch on magic;
  - answer `XREQ` v2;
  - handle `XSET` through `SetGuard` and the request mailbox, with a ≤ 5 ms result wait and `timeout` reply;
  - log as specified.

  Verify:
  - host tests still pass;
  - the firmware builds with `-Wall -Werror`;
  - `frontend_check.py` against the board still validates v1 replies (build check plus on-target check).
- [x] 3.4 Document the key setup, the residual risk (key inside `k.img`), the apply rule and the tuning procedure in `docs/bringup.md`, and replace the old step 4 of section 7. Verify by following the doc's key-setup steps on a clean checkout: the build then succeeds (manual check).

## 4. Phase 1 tools: protocol module, fake board, command-line tool

- [x] 4.1 Write `tools/se_protocol.py` (stdlib only): encode and decode for `XREQ` v1/v2, `XRSP` v1/v2, `XSET` and `XSAK`, with hash and HMAC checks, plus a counter based on microseconds since the epoch. Verify with a Python unit test:
  - it decodes both golden files from 2.6;
  - it rejects each single-bit flip;
  - it encodes an `XSET` that the C++ `ParseXset` accepts, through a small host harness (host test script).
- [x] 4.2 Build `tests/interop/fake_board.cpp`, a host program that links the real `core/` `Monitor` and `status_codec`, answers on a UDP port, and feeds scripted SSI and external values (e.g. a constant 0.08 rad distance, running or tripped). Add a `make fake-board` target. Verify that `se_protocol.py` gets valid v2 replies from it (host test script).
- [x] 4.3 Write `tools/se_tol.py` with `get`, `get --verified`, `set VALUE_RAD` (fetch the boot id, send, wait 200 ms, up to 3 retries, warn if the last distance exceeds the request) and `watch` (20 Hz terminal view). Verify with a script against the fake board covering:
  - tighten while running → `applied`;
  - loosen while running → `running`;
  - loosen while tripped → `applied`;
  - out of bounds;
  - a wrong `--key` → no reply, reported as a probable wrong key;
  - the `watch` output showing the distance and the active tolerance (host test script).
- [x] 4.4 Document the command-line tool in `docs/bringup.md`. Verify that each documented command runs as written against the fake board (manual check).

## 5. Phase 2: bridge and web page

- [x] 5.1 Write `tools/se_bridge.py` (stdlib `http.server`):
  - binds 127.0.0.1 only and prints the URL with a random 128-bit token in the fragment;
  - `GET /api/status` and `POST /api/tol` reuse `se_protocol.py`;
  - requests without `X-SE-Token` are refused, and `Host` and, on POST, `Origin` are checked.

  Verify with a Python test against the fake board:
  - a missing or wrong token gives 403;
  - a foreign `Origin` gives 403;
  - a foreign `Host` gives 403;
  - a valid POST returns the `XSAK` result;
  - the bridge is not reachable on the Mac's LAN address (host test script).
- [x] 5.2 Write the single-file page served by the bridge (inline JS and canvas, no external resources): a live distance plot with the active tolerance line, the state, the generation, an input with Apply and the last result. Verify by opening it against the fake board:
  - the plot updates;
  - tightening shows `applied`;
  - loosening while running shows `running`;
  - the page still works with the network disconnected from the internet (manual check).
- [x] 5.3 Document the bridge and the page, including the token URL and what the `Host`/`Origin` checks protect against, in `docs/bringup.md`. Verify that the documented start command and URL work as written (manual check).

## 6. On-board verification

- [x] 6.1 Build `k.img` with `scripts/deploy.sh`, boot it, and verify over serial and the frontend network. The encoder is not needed, since the board stays tripped with reason power-up:
  - v2 status shows tolerance 100000 µrad, generation 0, and the boot id from the serial log;
  - `se_tol.py set 0.05` → `applied`; generation 1; a serial log line with `192.168.2.44`;
  - `se_tol.py set 0.20` while tripped → `applied`, and the system stays tripped;
  - `se_tol.py set 0.6` → `out-of-bounds`;
  - a replayed captured `XSET` → `replay`;
  - a flood of 1000 `XSET`/s → at most 10 processed, `gap_max` stays 1000 µs, no `overrun`;
  - after a power cycle, the tolerance is back to 0.10 and the old request gets `bad-boot-id`

  (on-target serial log check plus host tool check).
- [ ] 6.2 With the encoder wired and the system running after `ack`, verify on the board:
  - `set` to a value below the present distance trips `discrepancy` within 23 ms of the request; check the serial timestamps;
  - a loosening while running is refused, and the relay stays energised;
  - the web page shows the same values as `se_tol.py watch`

  (on-target serial log check plus manual hardware check).

## Workflow follow-up

- Archive `add-ssi-position-limit-monitor` before archiving this change; the two specs this change modifies come from it.
- Set the final values of `CROSS_TOL_MIN_RAD` and `CROSS_TOL_MAX_RAD` together with `CROSS_TOL_RAD` once axis speed and inter-channel latency are measured.
