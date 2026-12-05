# Task 3 plan: Task 2 gate closure, then desktop services and features

Status: **active**. Owner: Claude (lead) with Codex (primary engineering partner). This file and `.ai/STATE.md` together hold the resume point across sessions. Update the status column when a package is integrated.

## Authorization (user, 2026-12-05)

1. OPEN-5 option C, provided Codex independently confirms its justification and consequences.
2. Keep librsvg (ADR-0006). LunaSVG remains a possible future backend.
3. Keep ADR-0020 deferred.
4. Accept the GLVND benchmark-harness exception only if it is isolated, documented and reproducible, and does not conceal production compatibility problems.
5. Complete the remaining Phase 2 validation and the Phase 3 proof-of-performance gate. Aspirational RSS targets are not absolute blockers when measured evidence shows a meaningful native architectural benefit and the remaining overhead is understood and documented.
6. After the Task 2 gate passes, implement Task 3.
   - Scope: system services, a modular bar and dock, the Control Center, the notification center, media controls with a real audio visualizer, a wallpaper manager, the provider-based launcher, clipboard, calculator, emoji, settings and shortcuts, multi-monitor support, the widget registry, adaptive resources, ThemeEngine and Studio, ten theme families plus Monochrome, custom themes, accessibility, config migration, and continuous diagnostics, security and regression tests.
   - Stop before Task 4.

Not authorized:

- installing packages, `sudo`, or changing system services;
- deploying to the live desktop or changing the active niri or QML session;
- publishing or pushing.

The "Master spec Part 3 of 5" received earlier was sent by mistake and is obsolete. It is not a source of requirements.

## Environment constraints that shape the design (VERIFIED 2026-12-05)

| Capability | State | Consequence |
|---|---|---|
| sd-bus (`libsystemd` 262) | Available | D-Bus services use sd-bus. Tests use a private `dbus-daemon`. |
| PipeWire development headers (`libpipewire-0.3`, `libspa-0.2`) | **Missing**. The runtime and `wpctl`, `pw-dump` and `pw-cat` are present. | **OPEN-10:** installing `pipewire-devel` needs user authorization. Until then the audio service uses an out-of-process backend: `pw-dump --monitor` for state, `wpctl` with explicit argv for actions, and `pw-cat --record` for visualizer capture only while the visualizer is visible. The `AudioBackend` interface keeps a native backend as a drop-in. |
| FFTW, libqalculate, `qalc` | Missing | An in-tree radix-2 FFT. A built-in bounded calculator, with `qalc` as an optional provider when present. |
| wayland-protocols 1.50 | `ext-data-control`, `ext-foreign-toplevel-list`, `ext-workspace`, `fractional-scale`, `viewporter`, `linux-dmabuf`, `cursor-shape`, `single-pixel-buffer` | Clipboard uses `ext-data-control`, plus `wlr-data-control` if it is vendored with its licence. |
| Fonts | Noto CJK, Noto Arabic, Noto Color Emoji, DejaVu | The Unicode corpus can run. |
| niri 26.04 | Installed | Tier 2 runs niri nested as a winit client **inside the private headless sway**. It is invisible to the live desktop and immune to its idle and lock policy. |

## Packages

Owners: **C** is Claude and **X** is Codex. Status: todo, active, done (commit) or blocked (reason).

### Stage G: Task 2 acceptance gate (Phases 2 and 3)

| ID | Package | Depends on | Owner | Status |
|---|---|---|---|---|
| G0 | Independent review of OPEN-5 option C and of the GLVND harness exception against the four conditions. Gap list for the Phase 2 and 3 gates. | — | X (read-only) | done (Codex review recorded in ADR-0013, 6499e1e) |
| G1 | Phase 2 engine validation. Fix the nested GLES clip defect. Layout, pointer, focus and keyboard checks at fractional scale and on several outputs. Unicode corpus goldens. Full-repaint goldens with `damage_buffer` regions. Image-ledger pressure with several outputs and without viewporter. Settled idle frame counter. A check that no GL type appears outside the renderer. | — | X then C | done (c9cbe60, d2bfc46, 2ebcfd3) |
| G2 | Robustness findings from the Task 2 audit: home-path redaction of driver strings; stale niri output metadata; a production caller for `markLastKnownGood`; `bar.position` and log verbosity; GPU-loss handling and the shader diagnostic callback; worker native-call deadlines; a file replaced after `EFBIG`. | — | X then C | done (745d5b8) |
| G3 | Phase 3 features: guarded `graphics.eglVendor = mesa` per ADR-0016 (compositor main device from dmabuf feedback, `nvidia` refused, variable stripped before spawn); `render.partialRedraw` with buffer age and pixel-equality tests; wallpaper buffer-release observation (A-1). | G1 | X then C | done (cf04368, 15369af; A-1 observed false, allocator fix f55fb3c) |
| G4 | Gate harness: ABBA variant order; settled-frame trace with clock control; cold start measured with eviction of non-shared files; dGPU contamination flag; Tier 2 nested niri inside the headless sway; combined shell-plus-niri memory; ported parity checks. | — | X then C | done (7874a0f) |
| G5 | Gate run and decision records: matrix, Tier 2, sanitizers; ADR-0006, 0013, 0016 and 0020; ROADMAP; TASK-02.md; an independent gate review. | G0–G4 | C, X review | done: Phase 2 PASS, Phase 3 engineering GO at e12bdbe after two Codex reviews (a781ede, b77bd91, f55fb3c, 3b2d4cb, e12bdbe). Report: TASK-02.md addendum |

### Stage T: Task 3 (starts after G5 records a pass)

| ID | Package | Depends on | Owner | Status |
|---|---|---|---|---|
| T1 | Module framework: lifecycle (id, schema, dependencies, capabilities, init, activate, deactivate, shutdown), health, resource ownership; widget registry with shared subscriptions; adaptive resource manager for memory pressure, cache shrink and effect reduction. | G5 | X | done (e00af25) |
| T2 | Niri adapter completion (WP-4.1): snapshot barrier, bounded reconnect, Wayland-authoritative outputs, multi-monitor model, windows and workspaces per output. | G5 | X | done (4226597; Tier 2 contract 15/15) |
| T3 | D-Bus services (WP-4.2): battery and power (UPower, power-profiles-daemon), network (NetworkManager), Bluetooth (BlueZ), MPRIS, notifications bridge and opt-in server, SNI tray. Tests run on a private bus. | T1 | X | todo |
| T4 | Audio service and visualizer: out-of-process PipeWire backend (OPEN-10), volume and mute, devices, in-tree FFT, capture only while visible. | T1 | X | todo |
| T5 | ThemeEngine: versioned schema, semantic tokens, inheritance limits, validation, last-known-good, runtime switching with targeted invalidation, styles, ten verified theme families plus Monochrome with licences recorded, contrast checks. | T1 | X | todo |
| T6 | Desktop surfaces: modular bar, auto-hide dock, Control Center, notification center and popups, OSD, media controls, wallpaper manager with gallery and rotation, all multi-monitor. | T2–T5 | X and C | todo |
| T7 | Launcher and providers: applications, windows, settings, wallpapers, system actions with confirmation, emoji, calculator, clipboard (`ext-data-control`, secret filtering, opt-in persistence). | T6 | X | todo |
| T8 | Settings, keyboard shortcuts, Studio (live preview, edit, import and export, rollback), accessibility (keyboard navigation, scalable text, reduced motion, contrast), config migration from QML (dry run by default, explicit apply). | T5, T6 | X | todo |
| T9 | Continuous verification: unit and integration tests, private-bus and fake-service tests, parser fuzzing, sanitizers, Tier 2 runs, benchmark regression, independent security review, `TASK-03.md`. | all | C, X review | todo |

## Rules for every package

- **Worktrees.** One writer per file. Parallel write packages run in separate git worktrees under `~/Projects/jgt-shell-wt/<id>` on branch `wp/<id>`. Claude merges them into `main`.
- **Codex's sandbox cannot bind Unix sockets.** Claude runs the Wayland, IPC, D-Bus, E2E, sanitizer and benchmark validation.
- **Integration order** (AGENTS.md): status, diff review, build, tests, regressions, docs, evidence.
- **Never mark untested work complete.** Unavailable prerequisites are reported, never simulated as a success.
