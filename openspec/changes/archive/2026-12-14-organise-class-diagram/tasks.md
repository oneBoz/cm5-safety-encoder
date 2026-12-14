# Tasks

## 1. Baseline

- [x] 1.1 Before editing, take full-page screenshots of `docs/firmware_architecture.html` at a desktop width (about 1280 px) and a narrow width (about 700 px), and save them to the scratchpad. Then write the member list of each class in section 1 from its header (`firmware/kernel.h`, `firmware/zmq_sub.h`, `firmware/status_server.h`, `firmware/safety_core.h`, `core/monitor.h`) to a scratchpad checklist. Verify that the screenshots exist and that the checklist names every data member and method in those headers (manual check)
  - Done 2026-12-14: headless Chrome screenshots at 1280 px (top, and the full page at 16000 px) and 700 px (full page at 22000 px), plus a copy of the page, saved in the scratchpad `ocd/` folder. Checklist in `ocd/checklist.md`. `Monitor` has 14 methods and 32 fields, far more than the card shows today (see 2.2).

## 2. Card markup and CSS (D1, D2, D5)

- [x] 2.1 Add the `.m`, `.t`, `.sub` and `.cols` CSS, plus the steps-list counter, all scoped under `.card`. Apply the D5 spacing to `.cls`, `.owns`, `.row3` and `.sec`. Verify that `.card` and `.sec` still appear only in section 1 (`grep -n 'class="card\|class="sec'` shows no line after the `id="world"` heading) (manual check)
  - Done 2026-12-14: CSS added and scoped under `.card`. Spacing as applied: `.cls` gap 8 px plus 24 px connectors (about 50 px between tiers), `.row3` gap 20 px, `.sec` padding 10 px 14 px, line height 1.65. The grep shows 0 card/sec lines after `id="world"`.
- [x] 2.2 Rewrite the `ZmqSubTask`, `StatusServerTask`, `SafetyCore` and `Monitor` cards with the Base / Fields / Methods sections, one `.m` line per member, `Type*` for pointers, and the members missing today (D7). Number the `SafetyCore::Run()` steps (D3). Verify each card against the 1.1 checklist line by line, and that no `&middot;` is left inside those cards (manual check)
  - Done 2026-12-14: all five cards were rewritten in one splice, because `Monitor` moved to its own full-width row as three columns (fields | zone fields | methods), decided during apply and recorded in design D4. A script compared every card with the 1.1 checklist: nothing missing, no duplicates; the only extras are the base classes. No `&middot;` is left in the card bodies; the two header tags now use a comma instead.

## 3. The CKernel card (D3, D4, D6)

- [x] 3.1 Rewrite the `CKernel` card as two `.cols` columns: Fields on the left (Circle services in declaration order, created in `Initialize()`, loop state) and Methods on the right (public methods, numbered `Initialize()` steps, numbered `Run()` steps with `StatusLine()` and `LogDiagnostics()` under `EverySecond()`, and `FaultTestHangCore0()` unnumbered). Move the file-location note to one `.src` line under the diagram. Verify the card against the 1.1 checklist, and that no `&middot;` remains anywhere in section 1 (manual check)
  - Done 2026-12-14: the `CKernel` card was rewritten in the same splice, with 41 members, all matching the checklist. The "Where helpers live" line now sits under the layering note.

## 4. Checks

- [x] 4.1 Run the Python tag-balance check on the page and verify it reports no unclosed or mismatched tags (host script check)
  - Done 2026-12-14: no mismatched or unclosed tags. The markup for sections 2-8 is byte-identical to the 1.1 copy, and the CSS diff only touches section-1 classes.
- [x] 4.2 Open the page in a browser at about 1280 px and about 700 px wide. Verify that:
  - every member sits on its own line;
  - the `CKernel` columns sit side by side at full width and stack at the narrow width;
  - the tiers and connectors read top to bottom;
  - sections 2–8 look the same as in the 1.1 screenshots.

  Record any spacing values changed from D5 under this task (manual check)
  - Done 2026-12-14: the user checked the page in a browser. Spacing stays as applied in 2.1 (`.cls` gap 8 px plus 24 px connectors, `.row3` gap 20 px, `.sec` padding 10 px 14 px, line height 1.65).

Note: this change touches only `docs/firmware_architecture.html`. It changes no firmware, so the usual final task to build `k.img` and check it on the board over serial does not apply.

## Workflow follow-up

- Archive the change once 4.2 has been checked.
