# Task 3 report (in progress)

**Status:** IN PROGRESS. This report records only implemented and tested work, and is updated as each package merges. The plan and package statuses are in [TASK-03-PLAN.md](../tasks/TASK-03-PLAN.md). Task 3 stops before Task 4.

## Authorization and entry

- **Authorization.** The user authorized Task 3 on 2026-12-05, after the Task 2 gate. The scope and constraints are recorded in [TASK-03-PLAN.md](../tasks/TASK-03-PLAN.md#authorization-user-2026-12-05).
- **Entry gate.** Task 2 closed at `03656bb`: Phase 2 PASS, Phase 3 engineering GO at `e12bdbe` after two independent Codex reviews ([TASK-02.md](TASK-02.md)).
- **Not authorized and not done:** package installation, sudo, changes to system services, deployment to the live desktop, and publication. The live niri session, the QML shell and its configuration were not modified. Every test ran in private XDG, Wayland, niri, D-Bus and PipeWire environments.

## Packages

| Package | Commit | Content | Validation |
|---|---|---|---|
| T1 Module framework | `e00af25` | Module lifecycle and registry, SubscriptionHub, ResourcePolicy, memory-pressure monitor, `jgt_extensions` (widget registry and launcher provider interface) | debug 165/165, Clang 165/165, ASan+UBSan 155/155, TSan 154/154, 0 warnings |
| T2 Niri adapter completion | `4226597` | Typed capabilities, casts, overview, focused output, four new actions | debug 170/170, Clang 170/170, ASan+UBSan 160/160, TSan 159/159, 0 warnings; Tier 2 contract 15/15 on niri 26.04 |
| T5 data: palette sources | on `wp/t5` | 29 upstream variants pinned with commit, file SHA-256 and licence | values checked against known reference colours for every family |

### T1 Module framework (`e00af25`)

**Implemented.**
- **`ModuleRegistry`** (`libs/core`):
  - activates modules in a stable, ID-ordered topological order and deactivates them in reverse;
  - rejects cycles (`JGT-CORE-004`), missing required dependencies (`JGT-CORE-005`) and invalid registrations (`JGT-CORE-006`) before any lifecycle call;
  - makes a module Unavailable, not Failed, when a required capability is missing;
  - bounds restarts: at most `maxAttempts`, each after `min(backoff·2ⁿ, maxBackoff)` on an injected clock;
  - exposes `nextDeadline()` and a change handler for the host loop, and a resource-ownership snapshot (bytes, fds, threads, subscriptions).
- **`SubscriptionHub<Topic, Value>`** shares one reference-counted upstream per topic. The upstream starts with the first subscriber and stops after the last, optionally after a linger timer.
- **`ResourcePolicy`**:
  - implements the ARCHITECTURE.md profile table;
  - Auto selection: Lite below 6 GiB of RAM, with a software renderer, or with a texture limit below 4096; never Ultra;
  - hysteresis: PSI enters Reduce at once and exits after 120 s of `avg10` below 2%; MemAvailable enters below 10% and exits above 15%;
  - notifies consumers in shed order.
- **`MemoryPressureMonitor`** (`libs/platform/os`):
  - arms the PSI trigger `some 150000 2000000` through a new `EPOLLPRI` interest on the event loop;
  - samples at 1 Hz only while in Reduce;
  - on `EACCES`, `ENOENT` or `EINVAL`, falls back to MemAvailable sampling every 10 s.
- **`jgt_extensions`**:
  - `WidgetRegistry` refuses widgets with a typed reason before invoking their factory;
  - the `LauncherProvider` interface carries bounded, cancellable queries.

**Process.**
- Codex implemented the package (task `04967c85`). It timed out at 600 s before writing its report.
- Claude reviewed every file against the brief and added the capped exponential backoff, `nextDeadline()` and the change handler, each with a test.

**Limitations.**
- The shell does not instantiate the registry yet; integration comes with the service and desktop packages.
- `CapabilityManager` aggregation and the Eco energy limits are not implemented. Energy mode is an input value.

### T2 Niri adapter completion (`4226597`)

**Implemented.**
- **Typed capabilities.** `CompositorCapabilities` is derived from the `Version` handshake plus the event domains observed, and is withdrawn when the connection is lost. `execute()` rejects unsupported actions (`JGT-NIRI-006`) and invalid output names (`JGT-NIRI-007`) before encoding anything.
- **Snapshot additions.** `overviewOpen` with its stale flag; `casts` (stream and session ID, kind, target, dynamic, active) with its stale flag; and `focusedOutput`.
  - The cast `pid` and `pw_node_id` fields are dropped.
  - Casts are capped at 4096. A malformed or duplicate cast invalidates only the casts domain, which then resyncs.
- **Actions.** `ToggleOverview`, `SwitchKeyboardLayout` (Next, Prev, Index), `FocusWorkspaceRelative` (Up, Down) and `FocusOutput`.
- **Shell status.** Reports `niri.overview_open`, `casts_active` (a count only) and `focused_output`.

**Evidence.**
- **VERIFIED** on niri 26.04 in the private nested fixture: `tests/integration/niri_real/contract_checks.py` passes 15/15 ([evidence](evidence/task-03/t2/niri-contract-26.04.txt)).
  - The initial burst carries `OverviewOpenedOrClosed` and `CastsChanged`.
  - Every new action form is answered `Handled`, and the overview and workspace forms produce their events.
  - Three negative controls are answered `Err`.
- A non-empty cast object cannot be produced in the fixture, because no screencast client is available. Its field shape comes from the niri-ipc 26.4.0 documentation (**UNVERIFIED** on the wire).

**Process.**
- Codex implemented the package (task `7430fe08`) and timed out at 600 s.
- Claude found and fixed a test that sent multi-line JSON on the line-delimited stream, added the Tier 2 contract with negative controls, and normalized the catalogue entries.

### T5 palette data (branch `wp/t5`)

- `third_party/theme-palettes/palette-sources.json` holds 29 variants of the ten families.
- It is extracted by `scripts/themes/extract_palettes.py` from upstream files pinned to exact commits, each with a SHA-256 and a copy of its licence ([provenance](../../third_party/theme-palettes/README.md)).
- **VERIFIED** values: Catppuccin Mocha base `#1e1e2e`, Tokyo Night bg `#1a1b26`, Gruvbox dark bg0 `#282828`, One Dark bg `#282c34` and text `#abb2bf` (evaluated from upstream HSL), Solarized base03 `#002b36`, Nord nord8 `#88c0d0`, Dracula background `#282a36`.
- Dracula's official light variant Alucard is present upstream at the pinned revision. Nord has no official light variant.

## Open items carried from Task 2

- OPEN-6: hardware matrix.
- OPEN-8, OPEN-9.
- OPEN-10: `pipewire-devel`; the audio backend is out of process until it is installed.
- Partial-redraw default-on checks.
- Compositor restart (Phase 9).
- TSan driver residual.
