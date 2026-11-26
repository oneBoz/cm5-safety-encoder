# Proposal

## Why

The project has no firmware yet. This first change makes the CM5 a working two-channel position-limit monitor for one rotary axis:
- **Channel 1:** the AHM58N absolute encoder, read directly over SSI.
- **Channel 2:** an external encoder that publishes the axis yaw (and pitch) over ZeroMQ.

The relay is switched off whenever the axis leaves its allowed travel window, the two channels disagree, or either channel cannot be trusted. An external frontend queries the monitor's state over UDP. Each response carries a SHA-256 hash, so the frontend can check the data arrived intact.

## What Changes

- New bare-metal Circle application (`kernel_2712.img`, deployed as `k.img`) that runs on two cores:
  - **Core 1:** the 1 ms safety cycle, with no interrupts and no networking.
  - **Core 0:** networking, the console and logging.
- SSI master through the MAX3490 RS-422 transceiver: clock out on GPIO11 (pin 23), data in on GPIO9 (pin 21). Exactly 25 clock pulses per frame (24 position bits plus status bit S) at 200 kHz.
- SSI frame diagnostics: idle-high, monoflop-low, status bit, and position-jump plausibility. Three consecutive bad frames count as an encoder fault.
- External encoder input: a ZeroMQ SUB connection over TCP to the encoder's PUB socket.
  - Each message is a JSON object `{"pitch": <rad>, "yaw": <rad>}`.
  - Rejected and counted: messages that are too large, malformed, or out of range.
  - The channel is invalid when disconnected, or when no valid message arrives within 50 ms.
- Cross-check: the SSI single-turn angle is compared with the mapped yaw (configured sign and offset). The system trips with reason `discrepancy` if they differ by more than `CROSS_TOL_RAD` for longer than 20 ms. Pitch is only reported.
- Position-limit check against the configured window [`LIMIT_MIN`, `LIMIT_MAX`], on the trusted SSI multiturn position.
- Fail-safe relay output:
  - The relay is energised only while both channels are healthy, they agree, and the position is inside the window.
  - Every trip is latched, and the system starts tripped.
  - A trip is reset only by `ack` on the serial console, and only when every condition is satisfied.
- Frontend status interface: a UDP request/response protocol. Each 76-byte response carries the monitor state, the SSI position, yaw, pitch and counters, plus a SHA-256 hash of that content, which the frontend recomputes and compares.
- Two network interfaces, on separate networks:
  - onboard `eth0`: the external encoder (ZeroMQ)
  - USB Ethernet adapter: the frontend (UDP), on the same network as the Mac and U-Boot's TFTP
- Supervision: a 1 ms cycle-overrun check, output readback, a check that core 0 is still alive, a 1 s hardware watchdog, and a panic handler that drives the relay low.
- A small extension of Circle's ZMTP client so it can also connect as a SUB socket. Circle's sample client is DEALER-only.
- Host-side unit tests (macOS, clang) for all safety logic, SHA-256, the JSON parser, the ZMTP framing, and the status codec. Mac-side simulator tools for the external encoder (a pyzmq PUB) and the frontend.

### Effect on the safe state and fault reaction

- **Safe state:** relay de-energised.
- New trip causes, all latched:
  - `discrepancy` between yaw and the SSI angle
  - `ext-fault`: the external channel is disconnected, timed out or never received
  - `net-stale`: core 0 stopped delivering data to the safety core
- The network can only *remove* permission to run; it can never energise the relay. The frontend is read-only: it cannot acknowledge, change limits or command the output.
- A lost network, a dropped ZeroMQ connection, a crashed network stack or a missing frontend all end in the safe state, or leave it unaffected.

### Out of scope

- Safety certification (SIL/PL). This is an educational demonstrator.
- Tamper protection or authentication of the frontend responses. A plain SHA-256 detects corruption, but anyone on the network who can rewrite a message can also recompute the hash. HMAC would be a later change.
- Integrity protection of the external encoder messages beyond TCP's own checksum, and ZeroMQ CURVE/PLAIN security.
- Cross-checking the SSI turn count, since yaw has no turn information. Limit or trip decisions based on pitch.
- Speed/overspeed and standstill monitoring, and more than one axis.
- Runtime-editable limits, mapping or tolerances (all are build-time constants), and persistent storage.
- Acknowledging or controlling the device from the frontend or over ZeroMQ.
- The U-Boot web UI (`test.img`), DHCP in the application, and a listening (bind) ZeroMQ socket on the CM5.
- Using the encoder's V/R and PRESET inputs.
- The SPI0 hardware peripheral (see design.md).

## Capabilities

### New Capabilities

- `encoder-acquisition`: Reading position frames from the SSI absolute encoder, and classifying each frame as valid or faulty.
- `external-encoder-input`: Subscribing to the external encoder's ZeroMQ stream, then validating and timing out its pitch/yaw messages.
- `position-cross-check`: Comparing the SSI single-turn angle with the external yaw, and declaring a discrepancy.
- `position-limit-monitoring`: The travel-window check, and the trip/latch/acknowledge state machine that gathers all trip causes.
- `safe-output`: Fail-safe relay drive, the startup state, and supervision of the monitor itself: cycle timing, core liveness, watchdog and fatal errors.
- `frontend-status-interface`: The UDP request/response status protocol with a SHA-256 integrity hash, for the external frontend.

### Modified Capabilities

(none, since this is the first change)

## Impact

- New code under `safety-encoder/core/` (pure C++), `safety-encoder/firmware/` (Circle application), `safety-encoder/tests/` (host tests) and `safety-encoder/tools/` (Mac simulators).
- Depends on `../circle`, built with `ARM_ALLOW_MULTI_CORE` (a workspace-wide Circle library rebuild). Uses Circle's network subsystem with two independent TCP/IP stacks, and reuses and extends the ZMTP code from `circle/sample/50-ethercatzmq`. That sample is GPL like Circle, and its origin is noted in the copied files.
- **Network topology:**
  - **Encoder network** on onboard `eth0`: the CM5 (placeholder `192.168.3.49`) and the external encoder's PUB (placeholder `tcp://192.168.3.10:5556`).
  - **Frontend network** on the CM5's USB Ethernet adapter: the CM5 application (placeholder `192.168.2.49`), the Mac (`192.168.2.44`, TFTP and test frontend), and U-Boot (`.48`, same adapter, only while booting).
  - The USB adapter must work with Circle's CDC-ECM driver, and must be plugged directly into a CM5 USB root port, not through a hub.
- **Hardware:**
  - The MAX3490 is wired per the user's diagram.
  - The encoder has a separate 10–30 V supply, with its 0 V joined to the transceiver's GND.
  - The relay driver input needs an external pull-down.
  - The relay GPIO is a placeholder: GPIO17, pin 11.
- **External parties:** the external encoder must publish the JSON body defined here. The frontend must implement the XREQ/XRSP format.
