# Tasks

## 1. Skeleton

- [x] 1.1 Create `docs/tutorial/` with a lesson template file (D2 sections) and a stub per lesson `L0`–`L7`; verify the eight files exist and each has every D2 heading (`grep -c '^## ' docs/tutorial/L*.md`)

## 2. First contact (no code)

- [x] 2.1 Write `L0-the-map.md`: hardware list (Debug Probe, USB-C supply, Realtek adapter, Ethernet cable; encoder and relay deferred to L7), boot chain diagram, the demonstrator disclaimer; verify by manual check that every item listed is what L1–L6 use
- [x] 2.2 Write `L1-hear-the-board.md`: Debug Probe on the debug UART, a serial terminal at 115200 8N1, then `serialmon.py`; verify on the board: power-cycle and paste the real U-Boot banner into "You should see" (on-target serial log check)
- [x] 2.3 Write `L2-drive-uboot.md`: stop the countdown, `version`, `help`, `printenv` explained by group, `fatls mmc 0:1 /`; read-only only (D7); verify on the board that every command runs and the shown output matches (on-target serial log check)

## 3. First Circle app

- [x] 3.1 Write `L3-first-circle-app.md`: toolchain, `circle/Config.mk`, building `sample/01-gpiosimple`, serving it with `tftpd.py --root`, booting it with `usb start; tftp 0x80000 kernel_2712.img; bootcircle 0x80000` (D4), ACT LED flashing 10 times; verify on the board that the LED flashes and the serial output matches (manual hardware check + serial log)

## 4. UART and Ethernet

- [x] 4.1 Write `L4-uart.md`: Circle's logger on the debug UART, why one program owns the port, `../run/serial.log` and `../run/serial.in`, sending a line to the board; verify on the board with the safety firmware that `ack` sent through `serial.in` appears as `console: ack requested` (on-target serial log check)
- [x] 4.2 Write `L5-ethernet.md`: U-Boot `eth0`/`eth1` vs Circle net device 0/1, TFTP vs Circle's own stacks, `46-dualethernet`; decide D5's DHCP catch by trying (a) static IPs first, record the choice in design.md, and verify on the board that the Mac can ping the sample's address (on-target check)

## 5. Making it permanent, and the safety device

- [x] 5.1 Write `L6-make-it-permanent.md`: `flash.py --image`, the `.img`/`.prev`/`.new` files, `--rollback`, and the eMMC switch behind the shared-board step (D7) with check and revert; verify on the board by flashing the current release and rolling back and forward once (on-target serial log check)
- [x] 5.2 Write `L7-the-safety-device.md`: tour of `core/` and `firmware/` (the 1 ms cycle on core 1, relay de-energise-to-trip, latched trips, `ack`, watchdog), pointing to `docs/wiring.html` and `docs/bringup.md`; verify on the board that the boot shows `TRIP power-up` and a refused `ack` names its blocker as the lesson says (on-target serial log check)

## 6. Overview page and links

- [x] 6.1 Build `docs/tutorial/index.html` (D3): system map, boot chain, lesson ladder linking every `L*.md`, the D6 safety table; no commands; light/dark and phone width; verify every link resolves (`grep -o 'href="L[^"]*"'` against the files) and by viewing it in a browser in both themes
- [x] 6.2 Link the tutorial from `README.md` and add a "new to the board? start with the tutorial" pointer to `docs/bringup.md` and `docs/setup-mac.md`; verify the links resolve on GitHub

- [x] 6.3 Generate an HTML page per lesson from its Markdown (D3a): `tools/tutorial_html.py`, overview cards linking the pages, and `tests/tools/test_tutorial_html.py`; verified by `--check`, the test (7 tests OK), balanced tags and matching code-block counts on all 8 pages, and viewing L3 and L5 in a browser
- [x] 6.4 Redraw the eight lesson diagrams by kind (D3b): flows and hubs as plain ASCII tagged ` ```diagram ` (at most 72 columns), the L3, L6 and L7 ones as Markdown tables, and an L0 link to the overview pictures; then regenerate the pages with `python3 tools/tutorial_html.py`. Verify by checking each old diagram's facts against its replacement, and that no "You should see" block changed (`git diff` shows only diagram blocks and their lead-in text)
- [x] 6.5 Extend `tests/tools/test_tutorial_html.py`: fail if any ` ```diagram ` line in `docs/tutorial/L*.md` is over 72 columns, and if a lesson has an untagged fence that looks like a box diagram (a line starting with `+--`). Verify by running the test, then adding an 80-column line to a diagram in a temp copy and seeing it fail
- [x] 6.6 View L0, L6 and L7 in a browser at laptop width and at 500px; verify that no diagram scrolls sideways at laptop width and that the tables wrap at 500px

## 7. Integration

- [ ] 7.1 Build `k.img` with `scripts/deploy.sh` and walk L1→L7 end to end on the board from a cold start, following only the lessons; verify every "You should see" block against the serial log, and fix any lesson that does not match
