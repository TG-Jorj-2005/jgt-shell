# JGT Shell architectural decision records

The decisions below are proposed as of 2026-12-04. Verification sections define future phase gates using `source-00.md` §24. Evidence filenames refer to `docs/reports/evidence/task-01/raw/`. `DECISIONS.md` refers to the lead architect's brief, version 2.1. ADRs changed by the red-team review carry a "Review (v2)" section with the verdict. Specification precedence is `03 > 02 > 01 > 00`.

| Number | Title | Status | Decision summary |
| --- | --- | --- | --- |
| 0001 | [Process model](0001-process-model.md) | Proposed | Run one modular shell with a renderer-independent CLI and narrowly scoped auxiliary processes. |
| 0002 | [Toolchain](0002-toolchain.md) | Proposed | Use C++23, GCC and Clang, CMake and Ninja, and a baseline x86-64 release ISA. |
| 0003 | [Event loop](0003-event-loop.md) | Proposed | Multiplex services on one epoll loop; keep critical work on the loop; use a lazy, budgeted worker pool. |
| 0004 | [Renderer](0004-renderer.md) | Proposed | Use callback-paced GLES 3.0. Phase 2 does a full repaint; buffer-age repair comes behind a flag. Software rendering is never silent. |
| 0005 | [Text](0005-text.md) | Proposed | Lay out text with Pango and rasterise glyphs into bounded atlases. |
| 0006 | [Images and SVG](0006-images-and-svg.md) | Proposed | Decode to target size within ledger budgets; choose librsvg or LunaSVG+PlutoVG in a Phase 2 spike. |
| 0007 | [Configuration and theme data](0007-configuration-and-theme-data.md) | Proposed | Use versioned JSON, atomic writes with flock plus base-hash commits, and last-known-good after a healthy apply. |
| 0008 | [D-Bus](0008-d-bus.md) | Proposed | Integrate sd-bus and preserve existing notification and tray service owners. |
| 0009 | [Compositor adapter](0009-compositor-adapter.md) | Proposed | Use an independent Niri JSON client with a snapshot barrier, independent output refresh and time-bounded reconnect with event re-arm. |
| 0010 | [Local IPC](0010-local-ipc.md) | Proposed | Use a same-UID Unix socket with a version handshake, resource limits and one action policy. |
| 0011 | [Diagnostics](0011-diagnostics.md) | Proposed | Use template logging with no private content at any level, health states and one error catalogue. |
| 0012 | [Recovery and supervision](0012-recovery-and-supervision.md) | Proposed | Signal readiness, escalate to Safe Mode after two startup failures, and keep TTY recovery. |
| 0013 | [Memory metrics](0013-memory-metrics.md) | Proposed | Keep the spec's RSS budgets visible, add PSS and USS targets; the gating metric is OPEN-5. |
| 0014 | [Wallpaper path](0014-wallpaper-path.md) | Proposed | Use a one-shot shm wallpaper that is rebuilt on configure; defer transitions. |
| 0015 | [Licence](0015-licence.md) | Proposed — user decision required | Use MIT subject to user approval and track dependency and asset obligations. |
| 0016 | [GPU selection](0016-gpu-selection.md) | Proposed | Keep the system vendor order, check device identity, and offer guarded opt-in Mesa pinning (−40 MiB RSS measured). |
| 0017 | [Extensions](0017-extensions.md) | Proposed | Start declarative; providers later, with each sandbox control verified by a test. |
| 0018 | [Theming](0018-theming.md) | Proposed | Resolve semantic tokens at runtime and preview edits transactionally through Studio. |
| 0019 | [Build and test](0019-build-and-test.md) | Proposed | Use build presets, Tier 1 isolated tests on every change and a Tier 2 real-niri release gate. |
| 0020 | [CPU raster backend for Lite](0020-cpu-raster-backend.md) | Proposed — deferred | Do not implement now; keep the renderer interface free of GL types; revisit at the Phase 3 gate. |
