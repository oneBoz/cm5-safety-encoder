# Design

## Context

Section 1 of `docs/firmware_architecture.html` is plain HTML and CSS, with no script and
no SVG. Each class is a `.card` with a `.hd` header and `.sec` blocks, and each `.sec`
holds `<div>` lines in a monospace font. `.card` and `.sec` are used only in section 1, so
their CSS can change without affecting sections 2–8. The layout classes `.cls`, `.row3`,
`.owns`, `.under`, `.vlink` and `.notes` are also section-1 only. One media query at
760 px collapses the rows to one column.

Comparing the cards with the headers turned up members the cards leave out:

- `CKernel`: `Run()`, `m_Core1Logged`, `m_LastStatusTicks`, `m_Seconds`.
- `ZmqSubTask`: `m_net`, `m_connected`, `m_connectStartMs`, `Connected()`.
- `StatusServerTask`: `m_net`, `m_ignoredLogged`.
- `SafetyCore`: `m_runSince` (only in the `FAULT=hang-core1` build).

The cards also leave the `*` off pointer types.

## Goals / Non-Goals

**Goals:**

- A reader can find any member by scanning one column of names.
- Every card is built from the same markup pattern, so the next refactor updates it by
  adding or removing a line.
- The cards match the headers exactly: every data member, and every method named in the
  header.

**Non-Goals:**

- No new diagram technology (SVG, Mermaid or a script). The page stays static HTML and
  CSS that opens offline.
- Parameter lists are not shown. Methods keep `Name()` with empty parentheses, apart from
  the `SafetyCore(Core1Hardware)` constructor, as today.

## Decisions

### D1. One member line

Each member is one `<div class="m">` with up to three parts:

```html
<div class="m"><span>m_ssi</span> : <span class="t">BitBangSsiPort*</span>
  <span class="n">zone build</span></div>
```

- The name comes first, then ` : Type` for fields. A method line has no type.
- `.n` notes stay muted. The line wraps with a hanging indent
  (`padding-left:1.5em; text-indent:-1.5em`), so a long note wraps under the member, not
  under the margin.
- Pointers are written `Type*`, with no space, to match how the header reads at a glance.

*Alternative:* a two-column table per card (name | type). It lines types up nicely, but a
note in a third column squeezes narrow cards, and tables per card are noisier to edit. The
`div` lines are closer to the markup the page already uses.

### D2. Sections and sub-labels

Every card has the same sections in this order:

1. Base, only when there is one.
2. Fields.
3. Methods.

Inside a section, a `.sub` label (small, muted, uppercase like today's `.lbl`, without the
dashed border) starts each group. Today's `.lbl` becomes the section title ("Fields",
"Methods").

The `CKernel` groups are:

- **Fields:**
  - Circle services, in declaration order ("order matters");
  - created in `Initialize()`;
  - loop state (`m_Console`, `m_Core1Logged`, `m_LastStatusTicks`, `m_Seconds`).
- **Methods:**
  - public: `CKernel()`, `Initialize()`, `Run()`, `PanicHandler()`;
  - `Initialize()` steps;
  - `Run()` steps.

`SafetyCore` uses two field groups, hardware and cycle state.

### D3. Numbered steps

Step groups are an `<ol class="steps-ol">` of `.m` lines, with the number from a CSS
counter in muted text, so adding a step renumbers itself.

- `CKernel::Initialize()` has steps 1–8.
- `CKernel::Run()` has five steps: `StartTasks()`, `Heartbeat()`, `PollConsole()`,
  `DrainEvents()` and `EverySecond()`. `StatusLine()` and `LogDiagnostics()` are indented
  under `EverySecond()` as sub-steps.
- `SafetyCore::Run()` has steps 1–6, with `ReadFrames()` indented under `ReadInputs()`.

`FaultTestHangCore0()` and `FaultTestHangCore1()` are listed after the numbered steps,
unnumbered, with the note "FAULT=hang-core0 only" (or core1). They run only in fault
builds, so a number would imply they always run.

*Alternative:* typing the numbers by hand. That is simpler, but a later refactor that
adds a step would have to renumber by hand.

### D4. The CKernel card in two columns

Inside the `CKernel` card, a `.cols` wrapper holds two `.sec` blocks side by side:

```css
.cols { display: grid; grid-template-columns: 1fr 1fr; }
```

- Fields go on the left, Methods on the right, with a dashed divider between them.
- Below 760 px the wrapper becomes one column, with Fields above Methods.
- `CKernel` and `Monitor` use `.cols`. The three task cards stay single column in the
  3-column row.
- `Monitor` has 14 methods and 32 fields, so it gets its own full-width row under the
  three task cards. A "contains" connector runs to it from under `SafetyCore`. Its
  field groups are components, last cycle's view, and zone inhibit. The two notes
  about `g_Shared` and `CSafetyCoreRunner` move under that row. (Decided during apply,
  2026-12-14. A one-third-width card would have been about 55 lines tall.)

### D5. Spacing

- `.cls` gap: 0 → 28 px between tiers.
- `.owns` connector line: 14 px → 24 px.
- `.sec` padding: `6px 10px` → `10px 14px`.
- Member line height: 1.5 → 1.65.
- Sub-labels: 8 px top margin, except the first.
- `.row3` gap: 14 px → 20 px.

These are starting values. The browser check in the tasks can adjust them, and the final
values are recorded in tasks.md.

### D6. The file-location note

The "Other" note on `CKernel` lists where helpers live. It moves to one `.src` line under
the diagram, next to the existing layering note:

- `CSafetyCoreRunner`: `firmware/core1_runner.h`;
- DIAG=psci probe: `firmware/diag_psci_probe.cpp`;
- log text: `core/log_format.h`;
- console reader: `firmware/console_reader.h`.

### D7. The headers are the source of truth

Each card lists every data member and every method declared in its header, in header
order within each group. Inline `#ifdef` members (`m_runSince`, `FaultTestHang*`) carry a
build-flag note. `Monitor` is checked against `core/monitor.h` in the same way.

Members that only exist in a zone build (`m_ssiEl`, `m_inhibit`, `m_encEl`, `m_crossEl`,
`m_zone`) keep a "zone build" note when the header guards them, or when they are unused
outside zone builds.

## Risks / Trade-offs

- [`Monitor` lists about 45 members.] → The full-width two-column card keeps it to
  about 25 rows.
- [The `CKernel` card becomes tall: about 22 field lines and 21 method lines.] → The two
  columns keep it to about 25 rows at full width. That is acceptable for the main class.
- [The cards drift from the headers again after the next refactor.] → One line per member
  makes the drift easy to see in a diff. Each refactor change already has a docs task.
- [CSS changes leak into other sections.] → `.card`, `.sec` and the layout classes are
  used only in section 1. Every new class (`.m`, `.t`, `.sub`, `.cols`, `.steps-ol`) is
  scoped under `.card`, and sections 2–8 are compared in the browser before and after.
- [The hanging indent breaks copy-paste of names.] → It only affects wrapping, not the
  text, so names still copy as written.

## Migration Plan

This is a single docs edit, with no migration. To roll back, revert the commit.
