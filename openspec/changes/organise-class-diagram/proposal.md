# Proposal

## Why

Section 1 of `docs/firmware_architecture.html`, the class diagram, is hard to scan. Most
cards put several members on one line, separated by `·`. The `CKernel` card packs about
18 fields and 19 methods into five dense blocks. The cards sit with no gap between tiers,
and each card uses different sections. After two refactors this page is how a reader
learns the firmware's structure, so it should read at a glance. This is layout A from the
exploration on 2026-12-14.

## What Changes

- One member per line on every card, written as `name : Type`. A note follows in muted
  text on the same line, and a long note wraps indented below it. No more `·`-separated
  lists.
- Every card gets the same sections in the same order: Base (when there is one), Fields,
  Methods. Small muted sub-labels group members within a section. On `CKernel` these are
  "Circle services (order matters)", "Created in Initialize()", "Initialize() steps" and
  "Run() steps".
- Ordered steps are numbered: `CKernel::Initialize()` 1–8, `CKernel::Run()` loop, and
  `SafetyCore::Run()` 1–6.
- The `CKernel` card stays full width at the top, split inside into two columns: Fields
  on the left, Methods on the right. It collapses to one column on narrow screens.
- The tier layout stays: `CKernel` on top; the "owns" connectors; `ZmqSubTask`,
  `StatusServerTask` and `SafetyCore` in a row; then `Monitor` in its own full-width,
  two-column row, reached by a "contains" connector from `SafetyCore`; the notes; and the
  `g_Shared` table below.
- More space: a gap of about 28 px between tiers, taller "owns" connectors, more padding
  inside sections, and space between sections.
- Accuracy fixes found while reviewing:
  - `SafetyCore`'s hardware fields are pointers (`BitBangSsiPort *` and so on); show the
    `*`.
  - Add `m_net : CNetSubSystem*` to `StatusServerTask`.
  - List `SafetyCore`'s cycle-state fields one per line, with their types.
  - Move the file-location note (`core1_runner.h`, `diag_psci_probe.cpp`,
    `log_format.h`) out of the `CKernel` card into a short line under the diagram.
  - Add the members the cards leave out today: `CKernel::Run()`, `m_Core1Logged`,
    `m_LastStatusTicks`, `m_Seconds`; `ZmqSubTask::m_net`, `m_connected`,
    `m_connectStartMs`, `Connected()`; `StatusServerTask::m_ignoredLogged`; and
    `SafetyCore::m_runSince` (fault build).
- The members on each card are checked against the current headers. No new classes are
  added and no members are dropped.

## Effect on the safe state and fault reaction

None. Only a documentation page changes. No firmware, test or build file is touched, so
the safe state, the trip and readback behaviour, and the watchdog are unchanged.

## Out of scope

- Sections 2–8 of the page (the external connections SVG, the component table, the
  Monitor step, the core 0 and core 1 loops, the end-to-end trace and the safety
  layers), apart from any CSS the class cards share with them, which must not change
  how those sections look.
- Layout B (one column per core with `g_Shared` in the middle).
- Any change to the firmware or core code, or to other docs.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

None. This is a documentation change with no requirement changes, so the change sets
`skip_specs: true`.

## Impact

- Docs: `docs/firmware_architecture.html`, section 1 (class diagram) and the class-card
  CSS.
- Checks: the page's tags balance (the same Python parser check as before), the members
  match `firmware/kernel.h`, `firmware/safety_core.h`, `firmware/status_server.h`,
  `firmware/zmq_sub.h` and `core/monitor.h`, and the page is opened in a browser at full
  and narrow widths.
