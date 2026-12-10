# Design

## Context

See proposal.md for why. The facts the lessons teach already exist:
- **Board:** the U-Boot settings recorded in `docs/board/uboot-env-after.txt` (`bootcmd`, `preboot` chain, `web_*`, `ipaddr` 192.168.2.48, `serverip` 192.168.2.44).
- **Circle:** `circle/Config.mk` (`RASPPI=5`, `AARCH=64`, `ARM_ALLOW_MULTI_CORE`), and the start-up order in `firmware/kernel.cpp`.
- **Mac tools:** `tools/host/` (`serialmon.py`, `tftpd.py`, `flash.py`, `emmc_switch.py`).
- **Samples:** Circle's samples under `../circle/sample/`.

The board is shared with other projects, and U-Boot `reset` hangs it.

## Goals / Non-Goals

**Goals:**
- A student can follow L0 to L7 in order, with only the hardware listed in L0, and check each step against verbatim expected output.
- Commands stay correct as the project changes, because each one has exactly one home.

**Non-Goals:**
- A U-Boot or Circle reference manual. Lessons explain only the settings and APIs they use, and link to the rest.

## Decisions

**D1. A ladder of eight lessons, each adding one piece.**
```
 L0 map -> L1 hear (UART) -> L2 drive U-Boot (read-only) -> L3 first Circle app
   -> L4 UART both ways -> L5 Ethernet -> L6 eMMC (permanent) -> L7 safety device
```
L1 needs no code at all, so the first success comes in minutes. L7 is a tour of this repo through what L1 to L6 taught.

*Alternative:* a topic reference (U-Boot / Circle / UART / Ethernet chapters). Rejected: a beginner needs an order, and each topic depends on the others (for example, booting any Circle app already needs U-Boot and Ethernet).

**D2. One lesson template.**
Goal · You need · Concept (one diagram) · Do it (numbered, exact commands) · You should see (verbatim serial output) · If not · Safety note · Check yourself.

The "If not" boxes come from failures this project actually hit:
- cable in the IO board's RJ45 instead of the Realtek adapter ("link up, 0 packets in");
- `reset` hangs;
- `tftp` fails with `rc=1` and no output until `usb start` (eMMC-switched board, `web_enable=0`);
- `ARP Retry count exceeded` right after `usb start`;
- the countdown line has no newline;
- "CPU core 1 did not start" (the Circle L3-cache bug);
- the multiturn position wrapping near 16777215.

**D3. Markdown is the source; the page is the map.**
- Lessons are `docs/tutorial/L<n>-<slug>.md`, versioned with the code.
- `docs/tutorial/index.html` carries only stable content: the system map, the boot chain, the ladder with links to the lessons, and the safety-thread table. It holds no commands or output, so it cannot drift out of date with the code.
- It uses the same style family as `docs/wiring.html`: a self-contained file, light and dark themes, readable at phone width.

*Alternatives:* Markdown only, which is plain for beginners; or a page only, which is hard to keep correct.

**D3a. Lesson pages are generated, not written (added 2026-12-10).**
- Each lesson also has an HTML page, `docs/tutorial/L<n>-<slug>.html`, in the overview page's style, with previous/next navigation. The overview page's lesson cards link to them.
- The pages are **generated** from the Markdown by `tools/tutorial_html.py` (standard library only; it converts exactly the Markdown the lessons use). So each command and output still has exactly one home, the `.md` file.
- `tools/tutorial_html.py --check`, run by `tests/tools/test_tutorial_html.py` (part of `make -C tests pytools`), fails when a page is missing or older than its Markdown.

*Alternative:* hand-written HTML pages. Rejected: two copies of every command would drift apart, which D3 exists to prevent.

**D3b. Lesson diagrams are drawn by what they are (added 2026-12-10).**
The first eight ASCII diagrams took about 97 rows. Most of that was box borders, and five were wider than 75 columns. They are redrawn by kind, in the Markdown only (D3, D3a):

| Kind | Diagrams | Drawn as |
|---|---|---|
| Flow | L0 boot chain, L1 debug UART, L2 U-Boot boot steps | Plain ASCII, one line per step, no boxes |
| Hub | L0 cables, L4 serialmon | Plain ASCII; if still long, a short version plus the full one under `<details>` |
| Table | L3 Circle program files, L6 flash.py sequence (Mac / CM5), L7 two cores | Markdown tables (they wrap on a phone instead of scrolling) |

- Every fact in an old diagram stays, in the diagram or in the text next to it.
- L0 links the overview page's system map and boot chain pictures instead of redrawing them.
- Diagram fences are tagged ` ```diagram `, so a test can tell them from recorded outputs and code. A diagram line is at most **72 columns**. Recorded board outputs (D2 "You should see") are never shortened.

*Alternatives:* Mermaid, which GitHub renders, but the pages would need mermaid.js vendored (about 3 MB) or from a CDN, which breaks offline use from a clone. SVG in the HTML pages only, which is two copies of every diagram, against D3a. Both rejected.

**D4. One boot path from L3 on.**
Every sample is booted from the `U-Boot>` prompt:

```
usb start; tftp 0x80000 kernel_2712.img; bootcircle 0x80000
```

served by `tools/host/tftpd.py --root <sample dir>`. That needs no change to board settings, works whether or not the board is eMMC-switched, and teaches the exact chain `flash.py` automates in L6.

**D5. The samples chosen.**
- **L3, `01-gpiosimple`:** it flashes the ACT LED 10 times, which is visible with no extra parts. The lesson tells the student to ignore its audio pins: the CM5 IO board has no 3.5 mm jack.
- **L5, `46-dualethernet`:** written for the CM5 plus a Realtek CDC-ECM adapter. It registers the onboard port first so it becomes net device 0, the same ordering `firmware/kernel.cpp` relies on, which makes it the bridge to L7.
  - **Catch:** it asks for DHCP on both ports, and the Mac-to-board link has none. Decided while writing L5, by trying on the board:
    - (a) a two-line edit to static IPs, which also teaches why the firmware uses no DHCP (preferred);
    - (b) macOS Internet Sharing as the DHCP server.
  - **Found while applying (2026-12-07): a second catch.** The sample logs to the screen (`logdev` option, default `tty1`), and its `CSerialDevice` is the header UART, not the Pi 5 debug UART (device 10) that the Debug Probe is on. A student with only the probe would see nothing.
  - **Decision:** L5 copies the sample to `circle/sample/my-dualethernet` (so `CIRCLEHOME = ../..` still works; an absolute path breaks on directories with spaces) and makes four edits:
    - static IPs: 192.168.3.49 on net device 0 and 192.168.2.49 on net device 1;
    - `m_Serial (0, FALSE, 10)`, polled on the debug UART;
    - the logger always targets `m_Serial`.
  - The edited copy builds cleanly.
  - **On the board (2026-12-07): a third catch.** With those edits the sample
    still printed nothing. Its first step, `m_Screen.Initialize()`, fails with
    no display, and the sample gives up before the logger exists.
  - **Decision:** L5 also makes the screen step non-fatal. With all the edits,
    the board logged both stacks, `ping 192.168.2.49` answered in under 1 ms,
    and unplugging the cable for about 5 s gave a 15 s ping gap, then recovery.

**D6. The safety thread.** Every lesson's safety note ties its step to a safe-state idea:

| Lesson | Safety idea |
|---|---|
| L1–L2 | The board's settings are configuration you record and can revert (`docs/board/`); the board is shared. |
| L3 | Bare metal: no OS, predictable timing, and you own every fault. |
| L4 | The serial console is the only way to `ack`; the network can never clear a trip. |
| L5 | Separate encoder and frontend networks; static addressing. |
| L6 | Never boot an unverified image: SHA-256, CRC read-back, keep `.prev`. |
| L7 | De-energise to trip, latched trips, power-up tripped, watchdog. |

L0 states that this is an educational demonstrator, not a certified safety device.

**D7. Shared-board guard.**
- L2 uses only read-only commands: `printenv`, `fatls`, `help`, `version`.
- L6's eMMC switch is the only lesson step that changes the board. It is preceded by an "agree with the board's other users" step and ends with how to check and revert the switch.

No GPIO assignments or timing budgets change. Where L3 and L7 name pins, they use the existing ones: ACT LED (L3); GPIO11/pin 23 SSI clock, GPIO9/pin 21 SSI data and GPIO17/pin 11 relay (L7, from `core/config.h`).

## Risks / Trade-offs

- [Expected outputs drift as the firmware changes] → The outputs are copied from real board runs, with the build ID and date shown. L7 quotes log lines by pattern (`TRIP power-up`, `STATUS ...`) rather than whole lines.
- [A student changes shared board settings] → D7. L2 is read-only, and L6 has the agreement step and the revert procedure.
- [The DHCP catch in L5] → Resolved on the board while writing L5 (D5), not guessed.
- [Mac-only commands] → Each lesson gets a one-line Windows note pointing to the matching section of `docs/setup-windows.md`.
- [The page and the lessons disagree] → The page links to the lessons and holds no commands (D3). A final task cross-checks them.
