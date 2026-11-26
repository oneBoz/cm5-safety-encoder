# Proposal

## Why

The cross-check tolerance `CROSS_TOL_RAD` can only be found by watching both encoders on the real axis. Today every trial value needs an edit to `core/config.h`, a rebuild, a deploy and a power cycle. This change lets an operator set the tolerance from the frontend network while watching the two channels. A network sender may only make the check stricter while the axis can move. Any loosening needs the axis already stopped and a person at the serial console.

## What Changes

- **Active tolerance at runtime.** The board keeps an active cross-check tolerance in RAM. It starts at the build-time default `CROSS_TOL_RAD` after every power-up, restart and watchdog reset. Nothing is stored across restarts.
  - Every comparison against the cross-check tolerance uses the active value: the discrepancy check and the condition for `ack`.
- **Build-time bounds.** New constants `CROSS_TOL_MIN_RAD` and `CROSS_TOL_MAX_RAD`. The build fails unless MIN ≤ `CROSS_TOL_RAD` ≤ MAX. Requests outside the bounds are rejected, never clamped.
- **Apply rule.**
  - A tighter (smaller) tolerance is applied at any time.
  - A looser (larger) tolerance is applied only while the system is tripped, and is rejected while running. Running again still needs `ack` typed on the serial console.
- **New authenticated `XSET` request and `XSAK` reply** on UDP port 5002 of the frontend interface.
  - Both carry an HMAC-SHA256 with a 32-byte key fixed at build time.
  - Requests carry the board's current boot id and a counter that must increase, so captured requests cannot be replayed, not even after a power cycle.
  - Unauthenticated requests are ignored and counted.
- **Status response version 2.** A version 2 `XREQ` gets a 96-byte reply: the version 1 fields, plus the active tolerance, a change counter, the boot id, the current cross-check distance and a counter of rejected set requests. Version 1 requests still get the unchanged 76-byte reply.
- **Every applied or rejected change is logged** on the serial console.
- **The read-only rule is narrowed.** The frontend interface stays read-only except for the active tolerance, and only under the apply rule. It still can never clear a trip, energise the relay, or change a limit or mapping constant.
- **Tools on the Mac.** These are not board behavior, and are covered in `design.md`.
  - Phase 1: a stdlib Python module for the protocol, and a command-line tool with `tol get`, `tol set` and `watch`.
  - Phase 2: a local bridge that holds the key, plus a web page with a live distance plot.

**Effect on the safe state and fault reaction.**
- The safe state is unchanged: relay de-energised, trip latched until `ack` at the console.
- Tightening can only cause a `discrepancy` trip, through the normal 20 ms persistence path, so it acts in the safe direction.
- Loosening can only take effect while the relay is already off, and the system cannot run again without a person at the board.
- No new fault reaction is added. A rejected or unauthenticated request changes nothing.
- The residual risk is that a holder of the key can loosen the tolerance during a trip. An operator who acknowledges without checking the active value then runs with a weaker cross-check. This is why every status reply shows the active tolerance and every change is logged.

**Deviation from the project's working rule.** The project says everything the board runs comes from this repo. With this change, the build-time default and bounds still come from the repo, but the *active* value can differ from the repo until the next power-up. The value is volatile, bounded and logged. `openspec/config.yaml` is not edited by this change.

## Capabilities

### New Capabilities
None.

### Modified Capabilities
These capabilities are introduced by `add-ssi-position-limit-monitor`, which is not archived yet. This change must be archived after it.

- `frontend-status-interface`:
  - accepts status request versions 1 and 2, and adds the version 2 response;
  - adds the authenticated tolerance request and reply;
  - narrows the read-only requirement to allow the one parameter.
- `position-cross-check`:
  - discrepancy detection uses the active tolerance instead of the fixed constant;
  - adds the runtime tolerance with its bounds, power-up default and apply rule.

## Out of Scope

- Changing `YAW_SIGN`, `YAW_OFFSET_RAD`, the travel limits, timings or any other parameter at runtime.
- Storing the tolerance across restarts (no flash writes).
- Clearing a trip, or any other action, from the network. `ack` stays serial-console only.
- Per-user keys, key rotation at runtime, encryption of the traffic (it stays readable on the wire), and protection of the key inside `k.img` on the TFTP server.
- Making the version 1 or version 2 status response tamper-proof. Both keep the plain SHA-256. Only `XSAK` is signed.
- Hosting the web page anywhere other than the operator's own Mac.

## Impact

- **core/:**
  - `config.h`: new bounds, key-length checks;
  - `cross_check`: takes the tolerance as an input;
  - `limit_monitor`, `monitor`: pass the active tolerance and apply the rule;
  - `status_codec`: XREQ v2, XRSP v2, XSET/XSAK;
  - new HMAC-SHA256 on top of the existing `sha256`.
- **firmware/:**
  - `status_server`: handles XSET, rate limit, replay state;
  - `shared_state`: request/result mailbox between the cores;
  - `safety_core`: applies requests at the cycle boundary;
  - `kernel`: boot id, log lines;
  - the build embeds the key and fails without one.
- **tests/:** new host tests, golden vectors for XSAK and XRSP v2, config checks for the new bounds.
- **tools/:**
  - new protocol module and CLI;
  - later, the bridge and web page;
  - `frontend_check.py` stays on version 1.
- **scripts/:** key generation; `deploy.sh` checks that the key exists.
- **docs/:** `bringup.md`, covering the tuning procedure and key handling.
