# Proposal

## Why

The external encoder address is fixed when the firmware is built:
- the normal build subscribes to the real encoder at 192.168.3.10 over eth0;
- `DIAG=extfe` subscribes to the simulator on the Mac at 192.168.2.44 over the frontend cable.

Going between the simulator and the real encoder on the bench therefore means rebuilding, booting from RAM again, and a power cycle. The eth0 cable is missing today, so bench runs use the simulator. Once it is back, both will be needed, often in the same session. This change lets the operator console switch the source of a bench build at runtime, without a new image.

## What Changes

- **Switchable bench build.**
  - A new build flag, `make EXT_SWITCH=1` (`CFG_EXT_SWITCHABLE`), compiles in both external encoder endpoints: the real encoder (192.168.3.10:5556 on eth0) and the simulator (192.168.2.44:5556 on the frontend network).
  - It boots on the real encoder, or on the simulator when combined with `DIAG=extfe`.
  - The build fails with `SINGLE_NIC=1`, because the simulator's network is then not attached.
  - The boot log prints `BENCH BUILD: external encoder switchable (boot source sim|real)`.
- **Switching over the network.**
  - A new signed XSET parameter, `XSET_PARAM_EXT_SOURCE` (3), carries 0 for the real encoder or 1 for the simulator.
  - It reuses the HMAC key, boot id, replay counter and rate limit of the tolerance request.
  - The safety core accepts it only while the monitor is tripped. Otherwise the reply is `running` and nothing changes.
  - Every other build rejects it as an unknown parameter (`bad-parameter`), exactly as today.
- **A switch never carries samples across.**
  - The switch drops the current connection and connects to the new endpoint.
  - The external channel stays invalid until a sample arrives from the new connection.
  - The trip stays latched, and the operator acknowledges once the new channel is valid.
- **Visible everywhere.**
  - The status v4 flags gain "switchable" (0x20) and "source is the simulator" (0x40).
  - STATUS lines of a switchable build end with `ext_src=sim|real`.
  - Each switch or refusal is logged as `EXTSRC …`.
- **Operator console.**
  - `se_bridge` gains `POST /api/ext-source {"source": "sim"|"real"}`, which sends the signed XSET. It returns 409 unless the latest status has the switchable flag.
  - In a switchable build, the External encoder card shows a two-way switch, Simulator | Real encoder.
    - It is enabled only while the board is tripped, and otherwise explains why it is not.
    - It shows the current source from the board's status.
    - A BENCH: simulator badge is shown while the simulator is the source.
  - The events list shows each switch and refusal.

## Effect on the safe state and fault reaction

- **Normal builds (production):** unchanged. They contain one endpoint and reject the new parameter as unknown, so the network cannot redirect the cross-check.
- **Switchable build:**
  - A switch is accepted only while tripped. The output is already de-energised and stays so: the trip remains latched until an ack.
  - The switch makes the external channel invalid in the same safety cycle (1 ms) in which core 1 applies it (`ext-fault`, `ext-disconnected`).
  - No sample received before the switch can be used after it.
  - An ack is refused until the new channel is valid, as for any `ext-fault`.
  - If the new endpoint never answers, the channel stays invalid and the output stays de-energised. The existing reconnect runs every 1000 ms.
  - The cross-check, tolerance, timeout (50 ms) and every other check are unchanged and apply to whichever source is selected.
  - The simulator is not an independent encoder. A switchable build is a bench build only, never for a real mount; the boot line, status flag and console badge say so.

## Out of scope

- The production build: it keeps one fixed endpoint, and no runtime switch exists there.
- Switching while running (refused by design), or switching automatically on a fault.
- More than two endpoints, or setting an address from the network: both addresses are fixed at build time.
- Starting or stopping the simulator from the console. It is still started by hand (bringup.md §7.3).
- Remembering the choice across power cycles: every boot starts on the build's boot source.
- `SINGLE_NIC=1` builds, and the simulator's lag on fast hand turns (accepted: it is a simulator).

## Capabilities

### New Capabilities

- `ext-source-switch`: selecting the external encoder of a bench build at runtime (real encoder or simulator), and how the switch is guarded, reported and shown in the console.

### Modified Capabilities

None.

## Impact

- Firmware:
  - `core/config.h`: both endpoints and the flag;
  - `core/status_codec.*`: parameter 3, flags 0x20/0x40, and the set guard;
  - `firmware/zmq_sub.*`: the selected endpoint and reconnecting on a switch;
  - the core 0 → core 1 exchange for the request, and the monitor's ext channel generation;
  - `firmware/status_server.cpp`, `core/log_format.*`, `firmware/kernel.cpp`, `firmware/Makefile`.
- Host tools: `tools/se_protocol.py`, `tools/se_bridge.py`, `tools/se_events.py`, `tools/se_bridge_page.html`, `tests/interop/fake_board.cpp`.
- Tests: host unit tests, Python tool tests, and `browser_check.py`.
- Docs: `docs/bringup.md` and the protocol section.
