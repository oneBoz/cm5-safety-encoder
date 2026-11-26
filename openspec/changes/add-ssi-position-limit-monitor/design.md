# Design

## Context

- The workspace already provides a working deploy path: the Circle image is built on macOS, copied to `tftpboot/k.img`, fetched by U-Boot over TFTP through the CM5's **USB Ethernet adapter**, and started with `bootcircle`. Console output appears on the Pi 5 debug UART (Circle serial device 10). This was verified with `bringup/hello`.
- Circle on the Pi 5 provides, in this workspace:
  - RP1 GPIO
  - the 1 MHz system timer
  - the BCM watchdog (whole-second timeouts)
  - an interrupt-driven UART
  - `CLogger::RegisterPanicHandler`
  - `CMultiCoreSupport` (needs `ARM_ALLOW_MULTI_CORE`; IRQs are handled on core 0 only)
  - the TCP/IP stack on the onboard MACB `eth0`, and on USB CDC-ECM adapters such as the Realtek RTL815x, **only when plugged into a root port**
  - several independent TCP/IP stacks, one per net device (`doc/multiple-net-devices.txt`)
- `circle/sample/50-ethercatzmq` already has the same architecture as this change: a real-time loop on core 1, networking and ZeroMQ on core 0, and a hand-written ZMTP 3.0 client. That client is **DEALER-only, NULL security**, and **does not implement SUB/subscriptions**. Circle has no SHA-256 and no JSON parser.
- U-Boot `reset` (watchdog-based) has been seen to hang this board.
- Hardware, from the user's diagram: a MAX3490 full-duplex RS-422 transceiver at 3.3 V, with a 120 Ω termination on the data pair and no enable pins.

## Goals / Non-Goals

**Goals:**
- Keep all safety logic in plain C++17 with no Circle dependency, unit-tested on the Mac. That logic covers:
  - SSI classification
  - external message validation (JSON) and channel state
  - the angle cross-check
  - the limit/latch state machine
  - supervision
  - SHA-256
  - the status codec
  - ZMTP frame encoding and decoding
- Keep the safety cycle deterministic and isolated from networking.
- Make the passive safe state independent of the firmware.
- Provide Mac-side tools that act as the external encoder (a PUB) and the frontend.

**Non-Goals:**
- Hardware-timer interrupts driving the cycle.
- Running the safety logic redundantly on two cores.
- A general-purpose ZeroMQ library. Only the SUB connect role is needed.

## Decisions

### D1. Bit-banged SSI on GPIO11/GPIO9 instead of the SPI0 peripheral
The RP1 SPI driver transfers whole bytes, so a 25-bit frame would take 32 clock pulses. Continuing to clock past the frame triggers the encoder's ring-slide (repeat) mode, which is limited to 13 bits, and it would prevent the monoflop-low check. Bit-banging gives exactly 25 pulses, plus the idle and monoflop samples.
- *Alternative:* SPI0 with a 4-byte transfer. Rejected because the trailing bits are undefined and the monoflop check is lost. The same pins are SPI0 SCLK/MISO, so switching later needs no rewiring.

### D2. Clock 200 kHz, frame ≈ 130 µs, busy-wait timing on core 1
A 2.5 µs half-period leaves margin for RP1 GPIO access over PCIe. Each frame runs:
1. Sample idle (must be high).
2. 25 × (clock low, wait, clock high, wait, sample).
3. Wait 4 µs, then sample the monoflop level (must be low).

Core 1 takes no IRQs, so no masking is needed.

### D3. Layered structure with a thin hardware interface
```
safety-encoder/
  core/        pure C++17, no Circle includes
    config.h            limits, CROSS_TOL_RAD, YAW_SIGN/OFFSET, IPs/ports, pins, timing + static_asserts
    sha256.*            FIPS 180-4
    json_lite.*         strict parser for a flat JSON object with numeric members (no allocation, 256 B max)
    zmtp_codec.*        ZMTP 3.0 greeting/READY/frame encode+decode, SUB subscribe message (pure, buffer-based)
    ssi_frame.*         decode 25 bits + idle/monoflop samples -> FrameResult
    encoder_monitor.*   plausibility, trust, 3-in-a-row fault
    ext_message.*       body -> {pitch, yaw} or reject reason (size/format/range) + counters
    ext_channel.*       connected/timeout state, last values, yaw mapping
    cross_check.*       angular distance mod 2pi, 20 ms persistence timer
    limit_monitor.*     window, latched trip (first reason), ack gating
    supervisor.*        cycle gap, output readback, core-0 heartbeat
    monitor.*           Monitor::Step(inputs) -> Outputs
    status_codec.*      XREQ parse, XRSP build (+ SHA-256)
    hal.h               ISsiPort, IRelayOutput, IClock
  firmware/    Circle application (CIRCLEHOME = ../../circle)
    kernel.*            core 0: two net stacks, ZMQ SUB task, UDP status task, console, logging, watchdog setup
    zmq_sub.*           CTask: TCP connect/reconnect, uses core/zmtp_codec, posts accepted samples
    status_server.*     CTask: UDP 5002 on the frontend stack, rate-limited
    safety_core.*       core 1: 1 ms cycle loop
    shared.*            cross-core seqlock mailboxes + SPSC event ring
    hal_circle.*        CGPIOPin / timer implementations
  tests/       host unit tests (Apple clang, plain asserts)
  tools/       ext_encoder_sim.py (pyzmq PUB), frontend_check.py (stdlib UDP)
  scripts/deploy.sh
```
`Monitor::Step` is pure. Its inputs are:
- the SSI raw frame
- the latest external sample: yaw, pitch, receive time, connected flag
- the time now
- the ack request
- the core-0 heartbeat

It returns the relay command, the state and the status snapshot. The same code runs in host tests and on core 1.

### D4. Two cores: safety on core 1, everything else on core 0
- **Core 1** runs a polling loop:
  1. Wait for the next 1 ms tick.
  2. Read the SSI frame.
  3. Read the external-sample mailbox.
  4. Run `Monitor::Step`.
  5. Write the relay and read it back.
  6. Publish the snapshot.
  7. Retrigger the watchdog when healthy.

  Core 1 never logs directly. It posts events to a ring buffer.
- **Core 0** runs the Circle scheduler, two net stacks, the ZMQ SUB task, the UDP status task, console input (`ack`) and log draining. It also increments a heartbeat counter.
- This follows `sample/50-ethercatzmq`. The alternative, a single core with scheduler yields, was rejected because network processing time is unbounded.
- **Cost:** Circle must be rebuilt with `ARM_ALLOW_MULTI_CORE`. Run `./configure --multicore …` or add `DEFINE += -DARM_ALLOW_MULTI_CORE` to `circle/Config.mk`, then rebuild all libraries.

### D5. Cross-core exchange with sequence-locked single-writer mailboxes
There are three mailboxes:
- external sample: written by core 0, read by core 1
- snapshot: written by core 1, read by core 0
- ack request: written by core 0, consumed by core 1

Each has one writer and uses a seqlock (`__atomic` acquire/release, with reader retry), so core 1 never blocks. This gives the consistent-snapshot requirement. The event log is an SPSC ring: when it's full, the oldest entries are dropped and counted. `CSpinLock`, which the Circle sample uses, is avoided because a core-0 stall while holding it would block core 1.

### D6. External channel: validation on core 0, freshness judged on core 1
Core 0 parses each ZeroMQ message body with `ext_message`, and timestamps accepted samples with the same 1 MHz clock. On disconnect it publishes `connected = false`. Core 1 alone decides validity from time and connection state: the channel is invalid if it's disconnected, if no sample has arrived since the connect, or if `now − rx_time > 50 ms`. A stalled core 0 can therefore only make the channel invalid, never stale-but-valid. The `net-stale` heartbeat (100 ms) additionally names a dead core 0.

### D7. ZeroMQ SUB by extending the sample's ZMTP client
The greeting and handshake from `sample/50-ethercatzmq/zmtp.*` are reused, but restructured into a pure, buffer-based `core/zmtp_codec` so they can be host-tested. Changes:
- `Socket-Type` = `SUB` in the READY metadata.
- After READY, send the ZMTP 3.0 subscription message: one frame whose body is `0x01`, meaning subscribe to all topics. libzmq PUB peers accept this form.
- The receive path takes the last frame of each multipart message as the body.
- The TCP connection runs in a `CTask` on the encoder net stack, reconnecting every 1 s.

**Verification:** a host test checks the exact greeting and READY bytes against the ZMTP RFC 23. An end-to-end test runs against a real pyzmq PUB on the Mac (`tools/ext_encoder_sim.py`), since the sample's README warns that its ZMTP code was never checked against a libzmq capture.

- *Alternative:* the existing DEALER client plus a ROUTER broker. Rejected because the user's encoder is a plain PUB, and a broker would add another failure point.

### D8. Strict minimal JSON parser
`json_lite` accepts exactly one flat object with string keys and number, string, boolean or null values. It extracts `pitch` and `yaw` as doubles, and parses numbers with its own decimal routine so it doesn't depend on Circle's libc. It is bounded to 256 B, never allocates, and rejects nesting, duplicate `pitch`/`yaw` keys, trailing garbage and NaN/Inf. It is fuzz-style tested on the host with mutated inputs.
- *Alternative:* a third-party header-only library. Rejected because a 256-byte flat object needs about 150 lines; there's less to audit, and allocation behaviour is known.

### D9. Angle cross-check in floating point on core 1
θ_ssi = ST × 2π/4096, compared with θ_ext = `YAW_SIGN` × yaw + `YAW_OFFSET_RAD`. The distance is wrapped into [0, π]. Doubles are used, because the Cortex-A76 has a hardware FPU and Circle saves FP context. The 20 ms persistence is counted in cycles on core 1.

### D10. Two network interfaces with fixed roles
- **Net device 0** (onboard `eth0`, initialised first with `CNetDevice::InitializeOnBoardDevice()`): the encoder stack, static `192.168.3.49/24`, ZMQ SUB to `192.168.3.10:5556` (placeholders).
- **Net device 1** (the USB CDC-ECM adapter): the frontend stack, static `192.168.2.49/24`, UDP port 5002. It shares the Mac's network, so the Mac can act as frontend directly.
- No DHCP.
- A build-time switch `SINGLE_NIC` puts both roles on `eth0`, as a fallback if the USB adapter doesn't come up under Circle.

### D11. SHA-256 for frontend responses
A compact FIPS 180-4 implementation, tested against the NIST vectors and against Python `hashlib` on golden XRSP bytes.

### D12. Watchdog and output
- The BCM watchdog uses a 1 s timeout, retriggered only from core 1 when healthy.
- The relay is on **GPIO17 (pin 11, placeholder)**, with an **external 10 kΩ pull-down**; energised = run. It is initialised output-low.
- The panic handler, on either core, writes it low at register level.

### D13. Mac-side test tools
- `tools/ext_encoder_sim.py` is a pyzmq PUB, bound like the real encoder. It publishes `{"pitch", "yaw"}` at a chosen rate, from a fixed value, a ramp, or a value copied from the CM5's status reply. It can inject faults: malformed JSON, out-of-range values, pause, disconnect, and a yaw offset.
- `tools/frontend_check.py` sends XREQ, validates the XRSP hash and request id, and prints the decoded state.

pyzmq installs into the existing `tools/.venv`.

## Risks / Trade-offs

- [The USB adapter may not enumerate as CDC-ECM under Circle (some Realtek firmware defaults to the vendor mode), or may be on a hub] → Verify in the first bring-up task. Fallback: the `SINGLE_NIC` build on `eth0` with a switch.
- [The ZMTP SUB extension is not interoperable with libzmq] → The byte-exact host tests plus the end-to-end test against pyzmq come early (group 2), before any safety logic depends on it.
- [The external encoder may publish more slowly than 100 Hz, which would trip `ext-timeout` constantly] → The 50 ms timeout is a placeholder, defined in `config.h`. Confirm the publish rate.
- [A frozen sender that keeps publishing the same yaw] → There is no sequence number, so the timeout alone cannot catch it. The cross-check catches it as soon as the axis moves more than `CROSS_TOL_RAD`. A stationary axis gives no protection, which is inherent to the message format. A follow-up could add a sequence or timestamp field.
- [Yaw has no turn count] → Only the angle within one revolution is cross-checked. The turn count relies on the SSI checks alone. This is recorded in the spec.
- [Meaning of status bit S unconfirmed] → S = 1 is treated as a fault, which fails safe. If bring-up shows it always set, fix it in a spec follow-up.
- [A watchdog reset may hang the board, as U-Boot `reset` did] → The output stays de-energised, so it is still safe; automatic recovery is lost. A task verifies this.
- [U-Boot's PCIe/USB set-up for TFTP may interfere with Circle's initialisation of `eth0` or the USB adapter] → Verify in the first bring-up task.
- [Time skew between channels] → `CROSS_TOL_RAD` must cover angular speed × latency. The placeholder is 0.10 rad, with 20 ms persistence; the real value depends on axis speed.
- [The plain SHA-256 is not tamper-proof] → Out of scope; HMAC later with the same layout.
- [Licensing] → The copied ZMTP code is GPLv3 like Circle; the whole application is GPLv3 anyway, since it links libcircle.

## Migration Plan

This is the first firmware. Steps:
1. Rebuild Circle with multicore support.
2. Deploy with `scripts/deploy.sh`, then power-cycle.

To roll back, copy the previous `k.img` into `tftpboot/`.

## Open Questions

- Real travel limits. Placeholders: 10000 / 200000.
- Relay GPIO and driver circuit. Placeholder: GPIO17 with an external pull-down.
- External encoder publish rate, IP and port, yaw zero position and direction, and the axis speed. Placeholders: ≥ 100 Hz, `192.168.3.10:5556`, sign +1, offset 0, `CROSS_TOL_RAD` 0.10.
- Whether the real publisher sends a topic frame. Both cases are handled, since the last frame is taken as the body.
