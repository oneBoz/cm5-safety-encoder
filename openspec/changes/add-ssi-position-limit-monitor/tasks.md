# Tasks

## 1. Project scaffolding and platform bring-up

- [x] 1.1 Create `core/`, `firmware/`, `tests/`, `tools/`, `scripts/`. Verify that `make -C tests` builds and runs an empty test binary with Apple clang (`-std=c++17 -Wall -Wextra -Werror`) and exits 0 (host unit test).
- [x] 1.2 Rebuild Circle with multicore support (`DEFINE += -DARM_ALLOW_MULTI_CORE`). Verify that `./makeall` succeeds and `bringup/hello` still builds and boots with ticks on serial (build check plus on-target serial log check).
- [x] 1.3 Add `firmware/` with a minimal multicore, dual-NIC kernel:
  - core 0 initialises `eth0` first, then USB
  - it brings up two static-IP stacks (`192.168.3.49` on `eth0`, `192.168.2.49` on the USB adapter) and logs the net device count
  - core 1 logs `core1 alive`

  Verify on target: both lines appear, `ping 192.168.2.49` from the Mac succeeds, and the log shows the USB adapter registered as a CDC-ECM net device. If it isn't, switch to the `SINGLE_NIC` fallback and record that in `docs/bringup.md` (on-target serial log check plus manual check).
- [x] 1.4 Add `scripts/deploy.sh`: run host tests, build firmware, copy the image to `../tftpboot/k.img`, and refuse to deploy on any failure. Verify by breaking a test on purpose and checking that `k.img` is not replaced (manual check).
- [x] 1.5 Add `core/config.h` with every placeholder constant (limits, `CROSS_TOL_RAD`, `YAW_SIGN`, `YAW_OFFSET_RAD`, IPs, ports, pins, timeouts, `SINGLE_NIC`) and `static_assert`s for `LIMIT_MIN < LIMIT_MAX`, 24-bit range and `YAW_SIGN ∈ {−1, +1}`. Verify with test builds using bad values: each fails with an error naming the constant (build check).

## 2. Protocol building blocks (SHA-256, JSON, ZMTP, status codec)

- [x] 2.1 Implement `core/sha256`. Verify with host tests against the FIPS 180-4 vectors (`""`, `"abc"`, the 448-bit message, 1,000,000 × `'a'`) (host unit test).
- [x] 2.2 Implement `core/json_lite` and `core/ext_message`: rejection reasons `size`, `format`, `range`; extra members ignored; duplicate keys, nesting, NaN/Inf and trailing garbage rejected. Verify with one host test per scenario in `specs/external-encoder-input/spec.md` "Message format" and "Message validation", plus 10,000 randomly mutated bodies that never crash and never accept a body without both numeric keys (host unit test).
- [x] 2.3 Implement `core/zmtp_codec`: the ZMTP 3.0 NULL greeting, READY with `Socket-Type=SUB`, short/long frame encoding and decoding, multipart assembly (last frame = body), and the subscribe-all message `0x01`. It reuses logic from `circle/sample/50-ethercatzmq/zmtp.*`, with attribution. Verify with byte-exact host tests against RFC 23 examples, and decoding of frames split across arbitrary TCP chunk boundaries (host unit test).
- [x] 2.4 Implement `core/status_codec`: XREQ parsing (malformed → ignored and counted) and the 76-byte XRSP with yaw/pitch in µrad, the trip-reason codes, and SHA-256 over bytes 0–43. Verify with host tests: offsets, request-id echo, every single-bit flip in bytes 0–43 breaking the hash check, and a golden response (host unit test).
- [x] 2.5 Install pyzmq into `tools/.venv`. Write `tools/ext_encoder_sim.py` (PUB) and `tools/frontend_check.py`. Verify with a host cross-test:
  - the golden XRSP bytes from 2.4 are validated by `frontend_check.py`
  - a small host-side harness using `core/zmtp_codec` over a POSIX TCP socket connects to `ext_encoder_sim.py` as a SUB and receives and parses 100 messages correctly

  This proves interoperability with real libzmq before any firmware depends on it (host test script).

## 3. SSI encoder channel (encoder-acquisition)

- [x] 3.1 Define the `core/hal.h` interfaces and the raw-frame struct. Verify they compile in host tests with fakes (host unit test).
- [x] 3.2 Implement `core/ssi_frame` decoding and per-frame checks (`idle-low`, `no-monoflop`, `status-bit`, truncated). Verify with host tests: `0x012ABC` → 76476 (MT 18, ST 2748), one test per reason, and a clean frame passing (host unit test).
- [x] 3.3 Implement `core/encoder_monitor`: modulo-2^24 plausibility (300 counts), 2-frame trust, 3-in-a-row fault, last value held on glitches, and counters. Verify with host tests for every scenario in `specs/encoder-acquisition/spec.md` (host unit test).

## 4. External channel and cross-check (external-encoder-input, position-cross-check)

- [x] 4.1 Implement `core/ext_channel`: connected flag, the "no sample since connect" state, the 50 ms timeout from the receive time, last pitch and yaw, and the yaw mapping. Verify with host tests: the 51 ms timeout bound, disconnect → `ext-disconnected` in the next cycle, first-message-after-reconnect, and pitch never affecting validity (host unit test).
- [x] 4.2 Implement `core/cross_check`: θ_ssi from single-turn, θ_ext mapping, distance wrapped to [0, π], strict > `CROSS_TOL_RAD`, the 20 ms persistence timer that resets on one good cycle, and suspension while a channel is invalid. Verify with host tests for every scenario in `specs/position-cross-check/spec.md`, including ±π wrap, the t+20/t+21 ms bounds, and the documented whole-turn blind spot (host unit test).

## 5. Limit monitoring, supervision and the combined monitor

- [x] 5.1 Implement `core/limit_monitor`: inclusive window; trip reasons `power-up`, `under-limit`, `over-limit`, `encoder-fault`, `ext-fault`, `discrepancy`, `overrun`, `output-mismatch`, `net-stale`; first-reason latching; power-up tripped. Verify with host tests for every scenario in `specs/position-limit-monitoring/spec.md` (host unit test).
- [x] 5.2 Implement ack gating: SSI trusted and in window, external valid, within `CROSS_TOL_RAD`, no supervision fault; rejection reasons logged. Verify with host tests for acceptance and for each rejection (`over-limit`, `encoder-fault`, `ext-fault`, `discrepancy`) (host unit test).
- [x] 5.3 Implement `core/supervisor`: gap > 2000 µs → `overrun`, readback mismatch → `output-mismatch`, heartbeat unchanged > 100 ms → `net-stale`. Verify with host tests: a 2.5 ms gap, 60,000 cycles at 1 ms ±0.2 ms with no fault, both mismatch directions, and the 101 ms heartbeat bound (host unit test).
- [x] 5.4 Implement the pure `Monitor::Step` and the trip/ack/status message formatting. Verify with an end-to-end host sequence: power-up → external valid → ack → run → overtravel trip → move back → ack rejected/accepted → disconnect trip → discrepancy trip → valid external messages while tripped (stays tripped). Check the relay command is high only in the expected cycles (host unit test).

## 6. Target integration (Circle)

- [x] 6.1 Implement `firmware/shared`: seqlock mailboxes and the SPSC event ring. Verify with a 10 s two-thread host stress test with no torn reads, and a 60 s target run reporting zero torn snapshots (host unit test plus on-target serial log check).
- [ ] 6.2 Implement `firmware/hal_circle`: bit-banged 200 kHz SSI on GPIO11/GPIO9, and the GPIO17 relay as output-low with readback. Verify on target with the encoder connected: stable positions and a frame time of ≈ 130 µs in the log (on-target serial log check). Where possible, check for 25 falling edges on a scope and the relay pin with a meter or LED (manual hardware check).
- [x] 6.3 Implement `firmware/safety_core`: the core 1 1 ms loop around `Monitor::Step`, logging only through the ring. Verify on target: worst-case cycle < 500 µs in the status line, and no `overrun` over 10 minutes (on-target serial log check).
- [ ] 6.4 Implement `firmware/zmq_sub`: a CTask on the encoder stack using `core/zmtp_codec` and `core/ext_message`, with 1 s reconnect, publishing samples and the connected flag to the mailbox. Verify on target with `ext_encoder_sim.py` on the encoder network: the channel becomes valid and yaw/pitch appear in the status line, and killing the simulator gives `ext-disconnected` and then a reconnect (on-target check with the Mac tools).
- [x] 6.5 Implement `firmware/status_server`: UDP 5002 on the frontend stack, served from the snapshot, at most 100 replies/s; plus console `ack`, log draining and the heartbeat in `kernel`. Verify with `frontend_check.py` from the Mac: validated hash, correct request id, decoded state, yaw and pitch (on-target check with the Mac tools).
- [ ] 6.6 Add the 1 s watchdog (retriggered from core 1 only when healthy) and the panic handler that drives GPIO17 low at register level. Verify with temporary builds that hang (a) core 1 and (b) core 0 after `ack`. The relay must drop in both cases, with `net-stale` logged for (b). Record whether the watchdog restart hangs (manual hardware check, result in `docs/bringup.md`).
- [ ] 6.7 Write `docs/bringup.md` covering:
  - wiring: MAX3490, M23 pinout, 24 V supply, common 0 V, relay driver with a 10 kΩ pull-down
  - the two networks and their IPs
  - the USB adapter in a root port
  - the Circle multicore rebuild
  - the message formats, by reference to the specs
  - the yaw zero and direction calibration (`YAW_SIGN`/`YAW_OFFSET_RAD`)
  - the whole-turn blind spot
  - deploy, ack and tool usage

  Verify the procedure works as written on the board (manual check).

## 7. On-board integration verification

- [ ] 7.1 Deploy with `scripts/deploy.sh` and power-cycle. With `ext_encoder_sim.py` publishing yaw that follows the SSI angle, and `frontend_check.py` polling, verify:
  - boots `tripped: power-up` with the relay off
  - `ack` energises the relay
  - past `LIMIT_MAX` → `over-limit`, latched after moving back
  - simulator paused → `ext-fault` (`ext-timeout`) within 51 ms
  - simulator killed → `ext-fault` (`ext-disconnected`)
  - yaw offset by 0.5 rad → `discrepancy`
  - SSI connector unplugged → `encoder-fault`
  - malformed JSON → rejected and counted, with no state change
  - pitch swept from −3 to 3 rad → no trip
  - XREQ flood at 1000 /s → ≤ 100 answers/s and no `overrun`
  - every XRSP hash validates

  Save the logs to `docs/verification/` (on-target serial log check plus Mac tools).

## Workflow follow-up

- Confirm the real limits, relay GPIO, encoder publish rate, IP and port, yaw sign and offset, `CROSS_TOL_RAD` and the IP plan, then update `core/config.h`.
- Agree the JSON body with whoever builds the external encoder publisher, and the XREQ/XRSP format with the frontend; the Python tools are the reference.
- Consider follow-ups: HMAC for responses, and a sequence or timestamp field in the encoder messages to detect a frozen sender at standstill.
- Archive the change with `/openspec-archive-change` after 7.1 passes and the spec deltas are reviewed.
