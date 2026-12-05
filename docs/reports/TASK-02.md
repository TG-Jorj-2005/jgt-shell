# Task 2 report

## Summary

**VERIFIED** Task 2 delivered the C++23 foundation and an isolated shell prototype with a bar, workspace controls, clock, focused app ID, basic dock, static wallpaper and xdg calendar popup. The user authorized the workspace, MIT licence and development packages. The prototype was exercised with headless Sway and fake niri. The archived runs show lower memory use and quicker readiness for the native subset in both EGL variants, alongside missed Lite and Balanced RSS budgets. Phase 3 remains on hold. [Task 2 plan](../tasks/TASK-02-PLAN.md), [Orchestration record](evidence/task-02/ORCHESTRATION.md), [Headless prototype screenshot](evidence/task-02/headless-sway-prototype.png)

## Scope delivered vs. requested

The repository retains an unnumbered summary of the brief. The 15 rows below reconstruct its scope from that summary, the work-package notes and the recorded handoff. The original section numbering could not be verified. [Task 2 plan](../tasks/TASK-02-PLAN.md), [Task 1 handoff](TASK-01.md#task-2--phase-1-wp-11)

| § | Scope | Status | Delivery and evidence |
|---:|---|---|---|
| 1 | Repository and toolchain | Partial | Local MIT repository, C++23, CMake/Ninja, the five preset families in the implementation plan, generated catalogue and shader/protocol bindings. The earlier WP-1.1 handoff also listed CI and dedicated `coverage` and `benchmark` presets. Those are absent. [Task 1 handoff](TASK-01.md#task-2--phase-1-wp-11), [Licence](../../LICENSE), [Presets](../../CMakePresets.json), [Build](../../CMakeLists.txt) |
| 2 | Event-driven runtime | Done | RAII file descriptors, epoll/eventfd/timerfd/signalfd, monotonic deadlines, typed state, and lazy bounded workers with cancellation, coalescing and a memory ledger. [P1 notes](../tasks/P1-NOTES.md) |
| 3 | Wayland platform | Done | Negotiated globals, output lifecycle, layer surfaces, xdg popups, seat and xkbcommon input, fractional scaling, shm, frame callbacks and optional presentation feedback. Output transforms and dmabuf main-device feedback are gaps for future work. [P3 notes](../tasks/P3-NOTES.md) |
| 4 | Retained engine | Done | Scene ownership, measure/arrange layout, clipping and transforms, hit testing, focus, widgets and scroll, eased animation and reduced motion, Pango fallback and budgeted glyph atlases. [P4 notes](../tasks/P4-NOTES.md), [Scene checks](../../tests/unit/engine/scene.cpp), [Text checks](../../tests/unit/engine/text.cpp) |
| 5 | Rendering and EGL | Partial | GLES 3 behind a GL-free contract, with pixel-readback and init-failure tests. Partial redraw is off by default and buffer-age repaint is unimplemented. `graphics.eglVendor = mesa` reports `JGT-GPU-006` and keeps system order. CPU raster is deferred. [Render contract](../../libs/engine/include/jgt/engine/render_backend.hpp), [GLES checks](../../tests/integration/gles_smoke.cpp), [Shell graphics handling](../../apps/shell/shell.cpp), [ADR-0020](../adr/0020-cpu-raster-backend.md) |
| 6 | Configuration and themes | Done | Bounded, versioned JSON validation, private XDG storage, atomic commits, archive and last-known-good recovery, and a theme engine with dark/light tokens, switching and contrast checks. [P2 notes](../tasks/P2-NOTES.md), [Config checks](../../tests/unit/config/config.cpp), [Theme checks](../../tests/unit/theme/theme.cpp) |
| 7 | Niri adapter | Done | Independent typed JSON adapter with snapshot barrier, generation-scoped actions, bounded reconnect and resync, verified against a fake server. [Protocol observations](../tasks/NIRI-IPC-FACTS.md), [Adapter checks](../../tests/unit/niri/adapter.cpp) |
| 8 | Diagnostics, local IPC and CLI | Done | Stable codes, structured logs and health, read-only Doctor with optional bounded GPU child, config validation, version, status and recovery commands. The shell serves `status` and `quit` over bounded same-UID IPC. [P1 notes](../tasks/P1-NOTES.md), [P2 notes](../tasks/P2-NOTES.md), [CLI tests](../../tests/integration/jgtctl.cmake) |
| 9 | Shell prototype | Done | Per-output bar, workspace focus, minute clock and app ID, grouped running-app dock, one-shot shm wallpaper, xdg calendar, READY and orderly signal handling. [P6 notes](../tasks/P6-NOTES.md), [Headless screenshot](evidence/task-02/headless-sway-prototype.png) |
| 10 | Tests and acceptance | Partial | GCC, Clang and sanitizer suites passed in the orchestration environment. Headless Sway and fake niri cover lifecycle and recovery. No completed automated real-niri functional run. Nested niri was used for manual functional checks and an aborted timing attempt. [Test results](evidence/task-02/ORCHESTRATION.md), [E2E driver](../../tests/integration/shell_e2e.py), [Aborted run](evidence/task-02/bench-aborted-host-lock/README.txt) |
| 11 | Matched performance benchmark | Partial | All 20 headless-GPU subset runs completed. RSS budgets missed, and the headless results leave the full Phase 3 gate open. [Results](#performance-results), [Method](../../benchmarks/bench.py) |
| 12 | Image pipeline and SVG spike | Partial | Asynchronous PNG/JPEG/WebP decode, bounded texture cache and two SVG backends. Three spike runs were captured. Peak PSS, mixed-workload cancellation and the final backend choice are open. [P4 notes](../tasks/P4-NOTES.md), [SVG data](evidence/task-02/svg-spike.jsonl) |
| 13 | Security review and isolation | Done | Independent IPC, storage and niri review with fixes and regression tests. Two low-severity items remain open. No desktop deployment or service configuration changes. [Review](evidence/task-02/REVIEW.md), [Orchestration record](evidence/task-02/ORCHESTRATION.md) |
| 14 | Documentation and handoff | Done | This report, implementation status, parity status, performance notes and test commands. [Architecture](../../ARCHITECTURE.md#implementation-status-task-2), [Parity](../../FEATURE_PARITY.md#native-status-after-task-2), [Performance](../../PERFORMANCE.md#task-2-measurements), [Testing](../../TESTING.md#task-2-shell-e2e-commands) |
| 15 | Studio and widget gallery | Not done | Task 3 scope, pending authorization. The current build produces the shell, CLI and GPU probe. [Architecture status](../../ARCHITECTURE.md#implementation-status-task-2), [Build](../../CMakeLists.txt) |

## Build and test commands

The restricted review recorded these command forms verbatim for both debug presets. Configure and build passed. Each CTest invocation had 69 passes, 13 failures at Unix `bind()` with `EPERM`, and 17 skips that required private sockets, across 99 tests. [Review validation](evidence/task-02/REVIEW.md#validation)

```sh
cmake --preset debug
cmake --build --preset debug --parallel 3
ctest --preset debug --parallel 2 --output-on-failure
cmake --preset debug-clang
cmake --build --preset debug-clang --parallel 3
ctest --preset debug-clang --parallel 2 --output-on-failure
```

The final orchestration record identifies the presets, leak detection and the E2E opt-in. The commands below reproduce those configurations. The complete final invocations, including parallelism and any filters, were not archived. The release preset built the native benchmark target. The P3 headless Wayland smoke, llvmpipe readback and GPU-init failure paths ran in the orchestration environment. The offline CLI test checked versioned Doctor JSON with no session or sibling GPU probe, and the link check verified that the CLI has no EGL, GLES or Wayland client dependency. [Final runs](evidence/task-02/ORCHESTRATION.md#final-test-status-claudes-runs-2026-12-05), [Offline CLI test](../../tests/integration/jgtctl.cmake), [Link check](../../tests/integration/jgtctl-link.cmake)

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
cmake --preset debug-clang
cmake --build --preset debug-clang
ctest --preset debug-clang --output-on-failure
cmake --preset asan-ubsan -DJGT_ENABLE_ASAN_UBSAN_E2E=ON
cmake --build --preset asan-ubsan
ASAN_OPTIONS=detect_leaks=1 ctest --preset asan-ubsan --output-on-failure
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan --output-on-failure
cmake --preset release
cmake --build --preset release
```

| Final run, 2026-12-05 | Recorded result |
|---|---|
| `debug` (GCC 16) | 108/108 |
| `debug-clang` (Clang 23) | 108/108, zero warnings |
| `asan-ubsan` with `ASAN_OPTIONS=detect_leaks=1` | 105/105. The optional shell E2E ASan/UBSan variant also passed. |
| `tsan` | 103/103, with one decoder test excluded from TSan presets because uninstrumented libpng/libjpeg `longjmp` triggers a TSan interceptor abort. `called_from_lib` suppressions cover calls from specific uninstrumented libraries. |

The E2E harness checks workspace actions, popup grab and dismissal, output hotplug and resource cleanup, niri reconnection, corrupt config archival and fallback, GPU initialization failure, non-Latin labels and graceful SIGTERM. [Shell E2E driver](../../tests/integration/shell_e2e.py), [E2E option](../../tests/integration/CMakeLists.txt), [TSan suppressions](../../tests/sanitizers/tsan.supp)

The effective final benchmark settings can be reproduced with the following commands. Output directory names are local examples. The archive preserves run settings and JSON results. [Runner](../../benchmarks/bench.py), [Run metadata](evidence/task-02/bench/jgt-system/run-001.json)

```sh
python3 benchmarks/bench.py --target jgt --compositor headless-gpu --egl-vendor system --runs 5 --warmup 10 --idle 60 --out build/bench/task-02-jgt-system
python3 benchmarks/bench.py --target jgt --compositor headless-gpu --egl-vendor mesa --runs 5 --warmup 10 --idle 60 --out build/bench/task-02-jgt-mesa
python3 benchmarks/bench.py --target qml --compositor headless-gpu --egl-vendor system --runs 5 --warmup 10 --idle 60 --out build/bench/task-02-qml-system
python3 benchmarks/bench.py --target qml --compositor headless-gpu --egl-vendor mesa --runs 5 --warmup 10 --idle 60 --out build/bench/task-02-qml-mesa
```

The SVG spike uses the opt-in commands recorded in P4. Its archive contains three runs with two results per run. [P4 notes](../tasks/P4-NOTES.md#benchmark-and-gaps), [SVG JSONL](evidence/task-02/svg-spike.jsonl)

```sh
cmake -S . -B build/svg-spike -G Ninja -DCMAKE_BUILD_TYPE=Debug -DJGT_BUILD_SVG_SPIKE=ON
cmake --build build/svg-spike --target jgt_svg_spike
build/svg-spike/jgt_svg_spike
```

## Performance results

**MEASURED** All four variants completed five runs each, archived at `574741d` before the review fixes and the final image implementation. Within each EGL pair the runner held the recorded conditions identical for JGT release and Quickshell 0.2.1. Both used private headless Sway 1.12 with its GLES2 renderer, the Intel i915 boot GPU, one 1920×1080 headless output at scale 1, private XDG paths, the same deterministic fake niri state and workload, 10 s warmup, 60 s idle and 20 switches scheduled 250 ms apart. JGT itself uses GLES 3. The available metadata does not establish a controlled thermal state or cleared caches. [JGT sample](evidence/task-02/bench/jgt-system/run-001.json), [QML sample](evidence/task-02/bench/qml-system/run-001.json), [Runner](../../benchmarks/bench.py)

This is a feature-matched subset of bar, workspace pills, focused app ID, clock, dock, solid wallpaper and calendar. The full production QML shell is outside the comparison. The switch workload exercises workspace updates. It leaves calendar and dock interactions to functional checks. The results support no claim of overall superiority. Host dimming and locking stalled the initial nested-niri attempt, with 4 failures across 16 attempts. Those samples are excluded. [QML fixture](../../benchmarks/qml-subset/shell.qml), [Benchmark guide](../../benchmarks/README.md), [Aborted run](evidence/task-02/bench-aborted-host-lock/README.txt)

In both modes the harness pinned Mesa for the private compositor. It then used system glvnd order or pinned Mesa for both targets in the corresponding pair. The Mesa target variant is a what-if experiment. A separate compositor setup probe recorded 7.3 s of dGPU activity in 8 s during default-order wlroots EGL device enumeration, and 0 ms after pinning the private compositor. The 20 final idle samples each recorded 0 ms of device-wide dGPU runtime activity. [Orchestration record](evidence/task-02/ORCHESTRATION.md), [ADR-0016](../adr/0016-gpu-selection.md)

Values are median (min–max) across the five runs per variant, rounded from the linked summaries. Memory, threads and FDs describe the post-warmup target process tree, which matched the main process in these runs. PSS apportions shared pages and USS counts private clean and dirty pages. Startup measures spawn to native `READY=1` or the QML bar's first frame swap. Idle CPU is a percentage of one logical CPU. Context switches are a wakeup proxy. RSS growth is a fitted slope over the idle interval. Switch CPU is the per-run mean across the 20 switch windows. Native frame CPU covers render-thread work from `beginFrame` through swap, and the rows summarize each run's percentile. QML frame CPU was uninstrumented. [Benchmark guide](../../benchmarks/README.md), [Memory ADR](../adr/0013-memory-metrics.md)

| Metric | [JGT system](evidence/task-02/bench/jgt-system/summary.md) | [JGT Mesa](evidence/task-02/bench/jgt-mesa/summary.md) | [QML system](evidence/task-02/bench/qml-system/summary.md) | [QML Mesa](evidence/task-02/bench/qml-mesa/summary.md) |
|---|---:|---:|---:|---:|
| RSS (MiB) | 116.94 (116.82–117.09) | 76.80 (76.69–76.94) | 193.00 (192.88–193.07) | 152.37 (152.09–153.20) |
| PSS (MiB) | 49.11 (49.09–49.23) | 31.03 (30.99–31.06) | 103.55 (103.49–103.60) | 84.97 (84.88–85.92) |
| USS (MiB) | 29.28 (29.25–29.49) | 22.11 (22.10–22.13) | 73.12 (73.04–73.24) | 65.43 (65.38–66.44) |
| Threads | 7 (7–8) | 7 (7–7) | 23 (23–24) | 23 (23–23) |
| FDs | 16 (16–16) | 16 (16–16) | 35 (35–35) | 35 (35–35) |
| Startup (ms) | 103.27 (92.41–117.09) | 85.54 (75.26–93.84) | 210.55 (203.79–234.56) | 193.50 (183.32–205.68) |
| Idle CPU (%) | 0 (0–0.0167) | 0 (0–0.0167) | 0.0167 (0.0167–0.0333) | 0.0167 (0–0.0333) |
| Idle context switches/s | 0.0333 (0.0333–0.0333) | 0.0333 (0.0333–0.0667) | 0.6667 (0.5167–0.8000) | 0.5667 (0.4667–0.6833) |
| Idle RSS growth (KiB/min) | 0 (0–0) | 0 (0–0) | −198.33 (−432.79 to −90.20) | −220.48 (−246.59 to −23.21) |
| CPU per workspace switch (ms) | 2.50 (2.00–2.50) | 2.50 (2.50–2.50) | 5.50 (5.50–6.00) | 5.50 (5.00–6.00) |
| Frame CPU p50 (µs) | 489.74 (407.60–493.66) | 471.50 (423.38–515.23) | — | — |
| Frame CPU p95 (µs) | 2123.33 (1374.37–3202.18) | 1781.85 (1744.13–2434.78) | — | — |
| Frame CPU p99 (µs) | 6617.76 (4826.91–7315.16) | 5188.46 (4272.41–6854.51) | — | — |
| Idle dGPU runtime active (ms) | 0 (0–0) | 0 (0–0) | 0 (0–0) | 0 (0–0) |

### Budgets and bottleneck

- **MEASURED** Every sample in all four variants exceeded both the Lite 45 MiB and Balanced 60 MiB idle RSS budgets. All samples met the idle CPU limit of 0.1%. Native rendering met the no-continuous-rendering goal in this fixture. The engine idles when clean, and measured native per-surface presentation intervals included roughly 70 s idle gaps. A changed clock minute may request a frame. The archive has no separate settled-window frame-counter trace for the strict Phase 3 idle criterion. [Scene checks](../../tests/unit/engine/scene.cpp), [JGT system summary](evidence/task-02/bench/jgt-system/summary.md), [JGT Mesa summary](evidence/task-02/bench/jgt-mesa/summary.md)
- Driver and GL library mappings dominate the RSS floor on this reference stack. Task 1 mapping probes identified NVIDIA vendor libraries, LLVM and Gallium as large mappings. Task 2 pinning reduced median RSS by 40.13 MiB for JGT and 40.64 MiB for QML (calculated from unrounded KiB). USS fell by only 7.16 and 7.69 MiB, respectively, and PSS by 18.08 and 18.58 MiB. The smaller private-memory changes are consistent with shared mappings driving much of the RSS delta. Task 2 did not collect a mapping-by-mapping breakdown. [Task 1 pinned EGL evidence](evidence/task-01/raw/glvnd-pinning-floor.txt), [Task 1 QML mappings](evidence/task-01/raw/qml-shell-mappings.txt), [JGT system summary](evidence/task-02/bench/jgt-system/summary.md), [QML system summary](evidence/task-02/bench/qml-system/summary.md)
- **OPEN-5.** Native median PSS was 47.42% of the QML subset with system EGL order and 36.51% with Mesa. Both pairs meet the roadmap's proposed relative ≤50% criterion in this fixture. The proposed absolute Lite PSS target of ≤45 MiB was missed under system order and met with the experimental pin. Both JGT variants met the proposed Lite USS target of ≤30 MiB. Keeping RSS visible and using PSS/USS to judge memory cost is supported by this evidence, pending user approval of the gate. If RSS remains gating, or the applicable Lite target still misses PSS, reopen ADR-0020. The deferred CPU raster path has Task 1 floor data only and needs full subset measurement, including compositor cost. [Roadmap](../../ROADMAP.md#phase-gates), [ADR-0013](../adr/0013-memory-metrics.md), [ADR-0020](../adr/0020-cpu-raster-backend.md)

### SVG spike and ADR-0006

**MEASURED** Three paired runs, each rendering 20 fixtures at 24, 48 and 96 px per backend. Values are median (min–max) across runs. Both child processes link both libraries. PSS delta spans the fixture pass and peak RSS is `VmHWM` sampled after that pass. The program did not measure peak PSS. Timing excludes fixture I/O and pipe writes. [P4 notes](../tasks/P4-NOTES.md#benchmark-and-gaps), [Spike source](../../benchmarks/svg_spike.cpp), [Raw SVG results](evidence/task-02/svg-spike.jsonl)

| Metric | librsvg | LunaSVG + PlutoVG |
|---|---:|---:|
| PSS increase (KiB) | 3031 (3002–3052) | 706 (701–763) |
| Peak RSS (KiB) | 18512 (18376–18604) | 15012 (14792–15168) |
| Mean time per icon (µs) | 180.34 (167.14–181.50) | 67.51 (62.88–69.66) |
| p95 time per icon (µs) | 280.87 (252.09–282.36) | 123.97 (108.08–132.23) |
| Cancellation latency (µs) | 52.64 (41.66–78.06) | 72.93 (63.68–89.54) |

Fidelity is a pairwise comparison of the two rendered images. The mean of the 60 per-icon/size MAEs was 0.2891 per 8-bit premultiplied RGBA channel, and the largest per-icon/size MAE was 0.8459, in all three pairs. This measures agreement on the fixture set. There is no independent golden reference. Cancellation was requested 1 ms into a synthetic 18,000-path job. It is cooperative, and the stage at cancellation was uninstrumented. The requested mixed import workload remains unmeasured. [Raw SVG results](evidence/task-02/svg-spike.jsonl), [P4 notes](../tasks/P4-NOTES.md)

**Recommendation pending user decision.** Retain librsvg as the default until a mixed import run measures peak PSS and cancellation through native parse and raster calls. LunaSVG + PlutoVG used less memory on both available measures and was faster on this corpus. librsvg had the lower median cancellation latency, with overlapping ranges. Fidelity did not distinguish a winner against a reference. If follow-up confirms a material LunaSVG peak-PSS advantage with acceptable fidelity and cancellation, consider selecting it after the dependency audit. Apply ADR-0006's librsvg preference if the measured criteria tie. [ADR-0006](../adr/0006-images-and-svg.md), [Build defaults](../../libs/engine/CMakeLists.txt)

## Security review

The independent review found one high-severity IPC dispatch lifetime issue. The fix covers a handler stopping the server and a denying policy stopping it before a rejection callback. Review fixes also tightened JSON and reply validation, IPC ownership and directory handling, config archive collision handling and storage permissions, backup rotation and recovery, and niri parsing, directory replacement recovery and subscription deadlines. Fourteen findings were fixed. A review of niri callback lifetime required no code change. The remaining low-severity items are same-UID endpoint replacement and interrupted startup, and crash or directory-sync failure during backup publication. The archived review run was restricted by the Unix socket sandbox. Claude's subsequent runs supplied the private-socket test evidence. [Review findings and regressions](evidence/task-02/REVIEW.md), [Final test record](evidence/task-02/ORCHESTRATION.md)

## Engineering benefit assessment

The native subset used less PSS and USS, fewer threads and FDs, fewer idle context switches and less CPU per workspace switch than its matched QML subset. It reached its readiness marker sooner in both EGL pairs. The short native idle RSS slope was flat. The implementation establishes a typed compositor port, render contract, testable private IPC, bounded asset work and offline diagnostics. Isolated tests can now exercise rendering, input, hotplug and recovery through the real native entry points. [Benchmarks](#performance-results), [Architecture status](../../ARCHITECTURE.md#implementation-status-task-2), [E2E driver](../../tests/integration/shell_e2e.py)

The native foundation carries the graphics and text dependency floor, plus implementation and test ownership for scene, Wayland, rendering, storage and IPC. The prototype still exceeds the target RSS budgets. Task 2 gives no measured maintenance-cost or full-shell parity result. It leaves real-niri lifecycle, battery energy, GPU memory, physical mixed-output behavior and production readiness unproven. [Roadmap](../../ROADMAP.md#phase-gates), [Performance protocol](../../PERFORMANCE.md#benchmark-protocol)

## Limitations and risks

- The benchmark measures target-process costs with a fake niri and a solid wallpaper. It omits combined shell-plus-niri memory and does not establish wallpaper buffer retention after release on real niri (A-1). At the recorded 100 Hz tick rate, one tick in 60 s is about 0.017 percentage points of one logical CPU. Native switch windows include shell responses to additional frame-counter IPC queries. Frame CPU includes startup and interaction samples, and no corresponding QML frame instrument exists. The subset benchmark should be repeated on the post-fix tree before a gate decision. [Benchmark guide](../../benchmarks/README.md), [Runner](../../benchmarks/bench.py), [ADR-0014](../adr/0014-wallpaper-path.md)
- Headless llvmpipe hotplug initially failed the ordinary E2E 2 MiB limit in 4 of 24 runs. A glibc allocator probe saw RSS oscillating by about 10 MiB. With a fixed mmap threshold the release probe levelled at +2.4 MiB by 500 cycles and held through 800, with FDs and threads constant. The 2 MiB assertion remained in the 20-cycle test, with the allocator threshold fixed for the test process and 30/30 repeat passes. The ASan variant checks FDs and threads and records RSS separately. [Hotplug probe](evidence/task-02/hotplug-rss-probe.txt), [P6 notes](../tasks/P6-NOTES.md)
- Real-niri functional evidence is limited to manual nested checks, with no archived step-by-step manual log. Tier 2 automated scenarios, physical hotplug and mixed-scale acceptance, full parity ports, visual goldens, fuzzing and crash/durability fault injection remain open. `render.partialRedraw` stays off, guarded in-shell Mesa selection requires main-device feedback, and both CPU raster and Studio/gallery remain pending. [Testing plan](../../TESTING.md), [Wayland notes](../tasks/P3-NOTES.md), [Security review](evidence/task-02/REVIEW.md)

| Gate | Result | Evidence and remaining work |
|---|---|---|
| Phase 1, native foundation | Pass for recorded engineering checks | Isolated configured frame, clean teardown and actionable EGL-init failure. Offline Doctor JSON and final CTest/sanitizer results were recorded. [Final tests](evidence/task-02/ORCHESTRATION.md), [Offline CLI test](../../tests/integration/jgtctl.cmake) |
| Phase 2, interactive engine | Hold | Unit and isolated rendering checks passed. Fractional-scale and full multi-output interaction acceptance, the full Unicode/visual corpus and the SVG decision remain open. [Engine notes](../tasks/P4-NOTES.md), [Roadmap](../../ROADMAP.md#phase-gates) |
| Phase 3, proof of performance | Hold | Relative PSS medians meet the proposed ratio in the headless fixture and measured readiness is below 500 ms. Cold-start conditions, the strict settled-frame criterion, zero regressions against the ported parity checks, wallpaper A-1, guarded Mesa selection and buffer-age redraw validation remain unverified. OPEN-5 and ADR-0020 still need a decision. [Measurements](#performance-results), [Phase 3 contract](../../ROADMAP.md#phase-3-measurement-contract) |

## Changed files

The Task 2 implementation is recorded in `b1d82ab..ecdb5ef`, following the Task 1 import at `b1d82ab`. `git log --oneline b1d82ab..ecdb5ef` lists the implementation, tests, fixes and evidence commits. `git diff --stat b1d82ab..ecdb5ef` lists the paths.

| Paths | Changes |
|---|---|
| Repository root and `cmake/` | CMake targets and presets, warnings and sanitizer helpers, error catalogue generation, asset embedding, clang-format and clang-tidy configuration. |
| `libs/` | Core, diagnostics, platform API/Linux/Wayland, config, theme, local IPC and retained engine including image decoders, texture cache and SVG rasterizers. |
| `backends/` and `shaders/` | Independent niri adapter and GLES renderer with embedded shaders. |
| `apps/` and `modules/` | Shell and desktop views, CLI and GPU-probe executables. |
| `tests/` | Catch2 suites, headless smoke/E2E, fake niri, sanitizer configuration and SVG fixtures. |
| `benchmarks/` | Runner, QML subset, SVG spike and archived Python bytecode in the implementation range. |
| `docs/tasks/`, `docs/reports/` and root docs | Plan and handoffs, protocol notes, review and raw evidence, this report and updates to architecture, parity, performance and testing. |

Outside the repository, development packages were installed, including dependent packages. DNF upgraded fontconfig to 2.18.4 and invalidated a pending offline update transaction. VS Code gained `files.watcherExclude` entries for `Projects/jgt-shell/build/**` and `Projects/jgt-shell/.dev/**`. The local repository's Git identity was copied from the QML repository's local configuration. [Orchestration record](evidence/task-02/ORCHESTRATION.md#environment-side-effects-to-report), [DNF transaction 29](evidence/task-02/dnf-transaction.txt)

## Rollback

1. Preserve any local work or evidence you want to keep, then delete `~/Projects/jgt-shell` to remove the project, build outputs and its local Git configuration.
2. Restore `~/.vscode/settings.json` from `~/.vscode/settings.json.bak-2026-12-04-jgt` if no later edits need preserving. Otherwise remove the two JGT `files.watcherExclude` entries from the current file.
3. Use the transaction list below to review a proposed package removal. Check reverse dependencies and DNF's proposed removals before confirming. Packages may now be shared by other development tools or by the desktop. `fontconfig` was upgraded on x86_64 and i686 and belongs to a separate rollback decision. The orchestration record identifies `dnf5daemon-server` for rescheduling the invalidated offline transaction. [DNF transaction 29](evidence/task-02/dnf-transaction.txt), [Orchestration record](evidence/task-02/ORCHESTRATION.md#environment-side-effects-to-report)

| Transaction 29 installs | Removal candidates to review |
|---|---|
| Explicit | `sway`, `catch-devel`, `json-devel`, `libasan`, `libubsan`, `liblsan`, `libtsan`, `wayland-devel`, `wayland-protocols-devel`, `libxkbcommon-devel`, `pango-devel`, `fontconfig-devel`, `freetype-devel`, `harfbuzz-devel`, `libpng-devel`, `libjpeg-turbo-devel`, `libwebp-devel`, `librsvg2-devel`, `lunasvg-devel`, `plutovg-devel`, `systemd-devel` |
| Dependencies | `catch`, `cairo-devel`, `libGLEW`, `harfbuzz-cairo`, `harfbuzz-gpu`, `harfbuzz-raster`, `harfbuzz-vector`, `lunasvg`, `plutovg`, `cairo-gobject-devel`, `gdk-pixbuf2-devel`, `glib2-devel`, `libdav1d-devel`, `graphite2-devel`, `libicu-devel`, `libffi-devel`, `libmount-devel`, `libselinux-devel`, `libsepol-devel`, `pcre2-devel`, `sysprof-capture-devel`, `brotli-devel`, `brotli`, `bzip2-devel`, `fribidi-devel`, `libXft-devel`, `libthai-devel`, `libdatrie-devel`, `libblkid-devel`, `glycin-devel`, `pixman-devel`, `lzo-devel`, `lzo-minilzo`, `libseccomp-devel`, `libxml2-devel`, `xz-devel`, `sway-config-upstream`, `sway-wallpapers`, `redhat-display-fonts`, `redhat-text-fonts`, `python3-i3ipc`, `python3-tenacity`, `python3-xlib` |
| Weak dependencies | `xdg-desktop-portal-wlr`, `gi-docgen-fonts`, `foot`, `sway-systemd`, `wmenu` |

The recorded rollback affects the workspace, editor settings and package transaction. Niri and QML configuration, system services, drivers, PAM, power and lock policy require no rollback. The Task 1 draft folder at `~/Documents/jgt-shell-phase0/` is still OPEN-9. [Orchestration record](evidence/task-02/ORCHESTRATION.md)

## Peer usage and cost

The orchestration database records 17 Codex calls in write mode since 2026-12-04 23:20, totaling 146 minutes of wall time. Ten reached the 600 s timeout and received continuation calls. One call reached the Codex plan's usage limit. Completed calls recorded 8,879,596 input tokens (8,352,128 cached and 527,468 uncached) and 115,512 output tokens. Timed-out calls have no recorded token counts. The record supplies no monetary cost. Claude prepared briefs, integrated changes and ran private-socket validation outside the restricted peer environment. [Peer ledger and task IDs](evidence/task-02/ORCHESTRATION.md#peer-usage-ai-peer-usage-database)

## Next steps requiring user decisions

1. **OPEN-5.** Choose the Phase 3 memory gate. Continue reporting RSS against its current budgets. Decide whether PSS and USS govern acceptance, with the relative and absolute thresholds stated explicitly. [ADR-0013](../adr/0013-memory-metrics.md)
2. **ADR-0006.** Confirm the interim SVG default and authorize the peak-PSS, mixed-workload cancellation and dependency evidence needed for a final choice. [SVG spike](#svg-spike-and-adr-0006)
3. **ADR-0020.** Decide whether to reopen a Lite CPU raster prototype if RSS remains gating or the applicable Lite PSS target is missed. [ADR-0020](../adr/0020-cpu-raster-backend.md)
4. **Task 3.** Review the holds and authorize the next bounded scope, including Studio/gallery if desired. Full migration still requires the separate Phase 3 go/no-go. [Phase gates](../../ROADMAP.md#phase-gates)
