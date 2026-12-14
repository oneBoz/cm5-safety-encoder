# Design

## Context

- **Endpoint fixed at build time.** `core/config.h` picks one external encoder endpoint (`EXT_HOST`) at build time.
  - `CFG_BENCH_EXT_ON_FRONTEND` (`DIAG=extfe`) moves it to the Mac on the frontend network.
  - `firmware/kernel.cpp` hands `ZmqSubTask` the matching `CNetSubSystem` (`m_pNetEnc` for eth0, `m_pNetFe` for the USB adapter).
  - `ZmqSubTask` connects, runs the ZMTP handshake, and writes each accepted sample to `g_Shared.ext`, which core 1 reads every 1 ms cycle.
- **Two XSET parameters today.**
  - Parameter 1 (tolerance) is forwarded to core 1 through `tolRequest`/`tolResult` (`firmware/tol_exchange.h`). Core 1 decides it against its own state (loosening is refused while running).
  - Parameter 2 (test elevation) is applied on core 0.
- **Ack.** `LimitMonitor` refuses an ack while any trip condition is present (`ackBlockedBy`). That includes `ext-fault` and `discrepancy`.

## Goals / Non-Goals

**Goals:**
- One bench image that can run against either source, switched from the console.
- The switch decision is made by the safety core against its own latched state, never by core 0.
- No sample from before a switch can satisfy the cross-check after it.

**Non-Goals:**
- Any change to the production build's behaviour or image contents beyond the parameter id now being named.
- Hot-switching while running, and any automatic fallback.

## Decisions

### D1 Build flag and endpoints

- **Flag.** `make EXT_SWITCH=1` defines `CFG_EXT_SWITCHABLE=1`.
- **Endpoints.** `core/config.h` gains `EXT_REAL_HOST` = 192.168.3.10 on net 0 (eth0) and `EXT_SIM_HOST` = 192.168.2.44 on net 1 (frontend), both on port 5556.
  - `EXT_BOOT_SOURCE` is `Sim` when `CFG_BENCH_EXT_ON_FRONTEND` is set, else `Real`.
  - Without the flag, `EXT_HOST` stays exactly as today.
- **Build guards.** The Makefile and a `static_assert` reject `EXT_SWITCH=1` together with `SINGLE_NIC=1`.
- **Boot log.** `kernel.cpp` passes both net subsystems to `ZmqSubTask` in a switchable build and prints the `BENCH BUILD` line.
- **Alternative considered:** an address field in the XSET. Rejected: the network could then point the cross-check anywhere. Two fixed endpoints are enough for the bench.

### D2 Protocol

- **Parameter.** `XSET_PARAM_EXT_SOURCE = 3`. `valueUrad` carries 0 (real) or 1 (simulator).
- **`SetGuard` checks.** It checks the HMAC, boot id, replay counter and value range.
  - It is constructed with `extSwitch` true only in a switchable build; otherwise parameter 3 is `bad-parameter`, as today.
  - A value above 1 is `out-of-bounds`.
  - A valid request gets the new action `ForwardExtSource`. Like the tolerance request, its counter is consumed first.
- **XSAK reply.** It reuses the existing layout: value = source in force (0/1), generation = switches applied since boot. Results reuse `TolResult`: `applied`, `running`, `out-of-bounds`, `bad-parameter`, `bad-boot-id`, `replay`, `timeout`.
- **Python mirror.** `tools/se_protocol.py` mirrors the parameter and both flags.

### D3 The decision on core 1

- **Exchange.** A new exchange pair, `extSrcRequest` (core 0 → core 1) and `extSrcResult` (core 1 → core 0), reuses the `TolRequester`/`TolApplier` templates with the same one-slot "latest wins" seqlock mailboxes. Core 0 polls the result for at most 5 ms, as for the tolerance.
- **What core 1 does.** At the start of a cycle, before `Step`, it reads the request:
  - if the monitor is not tripped, the answer is `running`;
  - otherwise it sets `m_extSource` and increments `m_extGen`, then answers `applied`.
- **Publishing.** Core 1 publishes `{source, gen}` in a mailbox, `extSelect` (core 1 → core 0), that `ZmqSubTask` reads.
- **Why core 1:** the tripped state belongs to core 1. Deciding on core 0 from a snapshot would leave a window in which an ack lands between the check and the switch.
- **Alternative considered:** trip on every switch, in any state. Rejected by the operator decision: switch only while tripped.

### D4 Generation tag (no carry-over)

- **Tagging samples.** `ExtInput` gains `uint32_t gen`. `ZmqSubTask` tags every sample and connection state it publishes with the generation of the endpoint that delivered it.
- **What core 1 accepts.** `ExtChannel` takes the generation core 1 expects; for any other generation it reports `connected = false`. So the channel is invalid (`ext-disconnected`) from the cycle in which the switch is applied, until `ZmqSubTask` has reconnected, finished the handshake, and accepted a sample under the new generation.
- **On core 0.** `ZmqSubTask` checks `extSelect` every pass of its loop (at most 50 ms while disconnected, every pass while connected). On a new generation it disconnects (`ext-disconnected: source switched`, without counting a loss) and connects to the new endpoint through the matching net subsystem.
- **Normal build.** The generation is always 0, so nothing changes there.

### D5 Reporting

- **Status flags.** `StatusExtras` gains `extSwitchable` and `extSim`; v4 flag byte 80 sets 0x20 and 0x40 from them. The flags are set in single-axis builds too (the v4 comment changes from "zone block zero except the window" to "zero except the window and flags 0x20/0x40").
- **STATUS line.** `FormatStatus` appends ` ext_src=sim|real` when switchable, after `el_src` if both are present.
- **Log line.** `FormatExtSource` writes `EXTSRC source=sim gen=1 from 192.168.2.44`, or `EXTSRC refused: running source=real from …`.
- **Events.** `se_events.py` parses both into `ext-source` and `ext-source-refused` events, and `STATUS_RE` accepts the optional `ext_src`.

### D6 Bridge and console

- **Bridge.** `POST /api/ext-source`:
  - parses `source` as `"sim"` or `"real"` (400 otherwise);
  - returns 409 for serial-only, no status, or flag 0x20 clear;
  - sends XSET 3 through the existing `_set` path (boot id, retries);
  - returns `{result, source, generation}`.
- **Console.** The External encoder card gains a segmented control with two buttons, each at least 44 × 44 px: `Simulator` and `Real encoder`. `aria-pressed` follows flag 0x40.
  - It is shown exactly when flag 0x20 is set.
  - It is enabled when online, not serial-only, the state is tripped, and no request is in flight.
  - The hint reads "Switch only while tripped" while running, and "Not available in serial-only mode" when serial-only.
  - The result line shows the result within 1 s.
- **Badge.** A `BENCH: simulator` badge, in the TEST badge style, is shown in the card header while flag 0x40 is set.
- **Fake board.** `tests/interop/fake_board.cpp` gains `--ext-switch` (flag 0x20, param 3 handling with the tripped rule, `EXTSRC` lines) for the host and browser checks.

### D7 Timing

| Step | Bound |
|---|---|
| Core 1 reads the request | next cycle, ≤ 1 ms |
| XSAK sent | ≤ 5 ms after the XSET (core 0 poll limit, else `timeout`) |
| Channel invalid after `applied` | same cycle (generation check) |
| Reconnect to the new endpoint | ≤ 50 ms to notice, then the existing connect, with retry every 1000 ms. While a connect to an absent host is in progress, core 0 is blocked in Circle's `Connect()` until it fails (ARP, measured 2.8 s on the board) and sees the switch only after that. The channel stays invalid meanwhile (generation check) |
| Console shows the result | ≤ 1 s (bridge 0.2 s timeout × 3 tries + status poll) |

## Risks / Trade-offs

- [A switchable image ends up on a real mount] → It is not built by default and never deployed as `k.img` (tasks use RAM boots). The boot log, status flag and console badge all mark it. On a mount, the switch still needs a trip, an operator ack, and a valid cross-check against the selected source.
- [The simulator follows the board's own azimuth (`--follow`), so it always agrees] → This is inherent to a simulator and the reason it is bench-only. The badge makes the source visible, and `offsetp`/`offset` faults still exercise the trip path.
- [Core 0 misses the switch and keeps the old connection] → Core 1 rejects samples of the old generation, so the channel stays invalid and the output de-energised. A fault in core 0 can only keep the board tripped.
- [Reconnect to an absent endpoint loops every 1000 ms] → This is the existing behaviour. The status shows `ext-disconnected`, and the operator can switch back while still tripped.

## Migration Plan

- No change to the deployed `k.img` or the production build.
- Bench use: `make EXT_SWITCH=1 [DIAG=extfe] [ZONE=1 …]`, booted from RAM over TFTP.
- Rollback: build without the flag.
