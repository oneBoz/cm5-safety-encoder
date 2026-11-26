# Design

## Context

This change builds on `add-ssi-position-limit-monitor`; see proposal.md for the motivation.

**How the system works today:**
- `CROSS_TOL_RAD` is a `constexpr` in `core/config.h`. `CrossCheck` and the acknowledgement check in `Monitor::Step` read it through `CrossCheckParams`.
- Core 1 runs the 1 ms safety cycle. Core 0 runs the network stack and `StatusServerTask` (UDP 5002).
- Results cross from core 1 to core 0 through seqlock mailboxes in `SharedState` (`firmware/shared.h`). Nothing passes in the other direction except the core-0 heartbeat, the console `ack` counter and the external-channel mailbox.
- The status server answers `XREQ` v1 with a 76-byte `XRSP`, signed by plain SHA-256.
- The frontend network is 192.168.2.0/24 (board 192.168.2.49, Mac 192.168.2.44).

## Goals / Non-Goals

**Goals:**
- **One place decides.** Core 1 makes the apply decision, in the same cycle that uses the new value. No check-then-act race between the cores.
- **Testable on the Mac host.** All protocol and decision logic lives in `core/` and is host-tested, like the rest of the monitor.
- **No added work for the safety cycle.** HMAC and parsing run on core 0. Core 1 adds one mailbox read per cycle.
- **Phase 1 needs no encoder.** The command-line tool is testable against a host-built fake board.

**Non-Goals:**
- A general parameter framework. Parameter id 1 is the only id, and the mechanism is not built to be generic.
- Any encryption or confidentiality of the traffic.

## Decisions

### D1. The apply decision is made on core 1 at the start of a cycle

Core 0 checks length, magic, version, HMAC, boot id, counter, parameter id and bounds. It then writes `{seq, valueUrad}` into a new single-slot seqlock **request mailbox** (core 0 → core 1).

At the start of each cycle, before `Monitor::Step`, core 1 reads that mailbox. If the `seq` is new, core 1:
1. calls `Monitor::SetTolerance(valueUrad)`. This applies the rule against `Tripped()` as latched at the end of the previous cycle; the relay is already off when that flag is set.
2. writes `{seq, result, activeUrad, generation}` into a **result mailbox** (core 1 → core 0).

The new value is used in this same cycle's `Step`. Core 1 checks the bounds again; this costs nothing and guards against a bad mailbox. Core 0 polls the result mailbox for up to 5 ms, then sends `XSAK`.

- *Alternative: decide on core 0 from the last snapshot.* Rejected. The system could start running between the snapshot and the apply, and a loosening would then land while running.
- *Alternative: apply after `Step`.* Rejected. It adds one cycle of latency for no benefit.

### D2. `timeout` means the outcome is unknown, and core 0 never cancels

If core 1 does not answer within 5 ms, core 0 replies `timeout`. In practice that means core 1 is dead, so the watchdog will reset the board anyway. Core 0 does not withdraw the request, because cancelling would race with a core 1 that is merely slow. The frontend must then read the generation from a v2 status. This keeps the mailbox protocol one-directional per slot and free of locks.

### D3. HMAC-SHA256 on the existing SHA-256 code

`core/hmac_sha256.{h,cpp}` builds on `core/sha256`: RFC 2104, 64-byte blocks, key ≤ 64 bytes. It is tested with the RFC 4231 vectors. Tags are compared in constant time, by OR-ing the XOR of all 32 bytes. Requests are signed over bytes 0–23 and `XSAK` over bytes 0–27, so a reply cannot be passed off as a request or the other way round. The magics differ too.

### D4. The key is a git-ignored file, embedded at build time

- `scripts/gen_tol_key.sh` writes 32 random bytes to `secrets/tol_key.bin`, with mode 600. `secrets/` is listed in `.gitignore`.
- A rule in the firmware `Makefile` turns the file into `firmware/tol_key.inc`, a byte array that is also git-ignored.
- The build fails if the file is missing, not exactly 32 bytes, or all zero. The make rule checks the length and the zeros; a `static_assert` checks the size.
- `scripts/deploy.sh` checks for the key before it builds.
- The Mac tools read the same file by default (`--key PATH`).
- Host tests use fixed test keys and never the real one.

Alternative: a key typed in at the console at boot. Rejected. It would break "the board is never configured by hand", and the console is the safety acknowledgement channel.

### D5. The boot id comes from the hardware RNG mixed with timing

Early in `CKernel::Initialize`, the firmware:
1. reads 4 words from the RNG200 (BCM2712) through its registers, with the same set-up as Circle's `CBcmRandomNumberGenerator` but with every wait bounded (500 ms in total). Circle's driver waits without a timeout, so a silent RNG would hang start-up until the 15 s watchdog and loop the board through restarts;
2. adds `CNTPCT` samples taken after USB enumeration and after link-up. Their timing varies from boot to boot.

The boot id is the first 4 bytes of SHA-256 over all of these, with 0 replaced by 1. If the RNG200 driver does not work on this board, the timing samples alone still vary from boot to boot. The 5-power-cycle check in the spec verifies the result on the real board.

### D6. A strictly increasing counter, based on wall-clock time on the Mac

The tools use `counter = max(last_sent + 1, time_ns() // 1000)`. Microseconds since the epoch increase across tool restarts, so neither the command-line tool nor the bridge has to keep a counter file, and both can be used against the same board. The board only remembers the highest counter accepted since it started.

### D7. One port, dispatched by magic, with separate limits

`StatusServerTask` keeps port 5002 and dispatches on the first 4 bytes. `XREQ` keeps its 100/s limiter. `XSET` gets its own 10/s sliding window, so a status flood cannot block a tightening and a set flood cannot starve status.

### D8. Status response v2 keeps a plain SHA-256

Status v2 stays verifiable without the key, like v1, so read-only monitors do not need the secret. Two sources can be trusted for the active tolerance:
- the signed `XSAK` after a change;
- a signed read, made by sending a deliberately out-of-bounds request (value 0), whose `XSAK` signs the active value. `se_tol.py get --verified` does this.

`frontend_check.py` keeps using v1 unchanged.

### D9. Core code changes

| Unit | Change |
|---|---|
| `config.h` | `CROSS_TOL_MIN_RAD`, `CROSS_TOL_MAX_RAD` (overridable with `CFG_`), plus static_asserts naming each constant |
| `cross_check` | Tolerance becomes a member, set by `SetTolerance`; no other change to the timer logic |
| `monitor` | `SetTolerance(urad) -> {result, active, generation}`; the snapshot gains `activeTolUrad`, `tolGeneration`, `crossEvaluated` |
| `status_codec` | `ParseXreq` accepts v2; `BuildXrspV2`; `ParseXset` (format + HMAC); `BuildXsak`; `SetGuard` (boot id, highest counter, rate window) |
| `hmac_sha256` | New |

`FormatStatus` appends ` tol=0.100000`. The accepted-`ack` log line also shows the active tolerance, so the operator sees what they are acknowledging.

### D10. The Mac tools

**Phase 1:**
- `tools/se_protocol.py` (stdlib: `struct`, `hmac`, `hashlib`, `socket`):
  - encode and decode for `XREQ` v1/v2, `XRSP` v1/v2, `XSET` and `XSAK`;
  - checks both hashes and the HMAC.
- `tools/se_tol.py`:
  - `get`, which sends a v2 status request;
  - `get --verified`, the signed read from D8;
  - `set VALUE_RAD`: fetches the boot id, sends `XSET`, waits up to 200 ms, retries up to 3 times with a fresh counter, and prints the result;
  - `watch`, which polls v2 at 20 Hz and prints θ_ssi, θ_ext, the distance, the active tolerance, the state and the generation in the terminal.

**Phase 2:**
- `tools/se_bridge.py` (stdlib `http.server`):
  - binds `127.0.0.1` only and serves one static HTML page with inline JS and canvas; no CDN, so it works offline;
  - `GET /api/status` relays a v2 status as JSON;
  - `POST /api/tol` signs and sends `XSET`.
- Bridge protections:
  - a random 128-bit token is printed at start, shown as `http://127.0.0.1:PORT/#token`; the page sends it as `X-SE-Token`;
  - requests without it are refused;
  - `Host` must be `127.0.0.1:PORT`, which blocks DNS rebinding;
  - on `POST`, `Origin` must match.
- The page has a live distance plot with the active tolerance as a line, a numeric input with Apply, and the last result. It shows loosening as only possible while tripped, but the board remains the authority.

**Fake board for testing:**
- `tests/interop/fake_board.cpp` is a host program that links the real `core/` `Monitor` and `status_codec` and answers on a UDP port.
- It feeds the monitor scripted SSI and external values, for example a constant 0.08 rad distance, so the tools can be tested end to end on the Mac without the encoder.

### D11. Timing budget and GPIO

GPIO assignments are unchanged: SSI clock on 11, data on 9, relay on 17.

| Where | Work | Budget |
|---|---|---|
| Core 1, per cycle | 1 seqlock read; on a new request, compare + assign | < 2 µs, inside the 1 ms cycle; worst cycle today 163 µs |
| Core 0, per `XSET` | parse + HMAC (≈ 4 SHA-256 blocks) | < 50 µs |
| Core 0, wait for result | poll every 100 µs | ≤ 5 ms; reply ≤ 10 ms per spec |
| Apply latency | receipt → value used by the cycle | ≤ 2 ms |

## Risks / Trade-offs

- **The key travels in `k.img`.** Anyone who can read `tftpboot/` or capture the TFTP transfer can extract it. → Accepted for a demonstrator, and documented in `bringup.md`. Even with the key, an attacker can only tighten while running, which causes a nuisance trip in the safe direction. Loosening still needs a trip and a person to enter `ack`.
- **The operator acknowledges without noticing a loosened tolerance.** → The active tolerance is shown in every status line, in the `ack` log line and in v2 status. Every change is logged with its source IP. Each power-up restores the default.
- **Little randomness for the boot id if RNG200 misbehaves.** → Timing jitter is mixed in through SHA-256, and the spec's 5-restart check verifies it. A repeated boot id only re-opens replay of requests from that earlier boot. Those requests still pass the apply rule, so a replay can only tighten while running.
- **Tightening while running causes a trip.** → This is intended: it is the safe direction. `se_tol.py set` warns before sending if the last observed distance exceeds the requested value.
- **Unsigned v2 status could be spoofed on the network to show a wrong tolerance.** → Confirm with the signed `XSAK`, or with `get --verified`.
- **A replay window inside one boot if counters are reused.** → The board keeps the highest counter it has seen, and any authenticated request with valid boot id and counter consumes its counter, even when rejected (spec scenario "Rejected loosening cannot be replayed later").
- **The narrowed read-only rule is a real change to the safety argument.** → It is limited to one parameter, its bounds are fixed at build time, it cannot loosen while running, and its value is lost at power-up. The proposal states this deviation from the project's working rule explicitly.

## Migration Plan

1. Archive `add-ssi-position-limit-monitor` first; this change modifies its capabilities.
2. Run `scripts/gen_tol_key.sh` once on the Mac. Without a key, `deploy.sh` and the firmware build fail with a clear message.
3. Deploy as usual with `scripts/deploy.sh`. `frontend_check.py` keeps working, since v1 is unchanged.
4. Rollback: copy the previous `k.img` back into `tftpboot/`. Nothing is stored on the board.

## Open Questions

- **Final bound values.** Placeholders: 0.01 and 0.50 rad. Decide them together with `CROSS_TOL_RAD` once the axis speed and the inter-channel latency are known; they are constants only.
- **Whether `CBcmRandomNumberGenerator` works under Circle on this board.** D5 does not depend on it alone.
