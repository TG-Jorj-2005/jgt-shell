# Task 2 report

## Summary

**VERIFIED** Task 2 delivered the C++23 foundation and an isolated shell prototype with a bar, workspace controls, clock, focused app ID, basic dock, static wallpaper and xdg calendar popup. The user authorized the workspace, MIT licence and development packages. The prototype was exercised with headless Sway and fake niri. The verified release matrix at `6a2127d` shows the following for the native subset, in both EGL variants: lower PSS, USS, threads, FDs, idle wakeups and switch CPU, and quicker readiness. It misses the Lite and Balanced RSS budgets. Under the default vendor order, its PSS is 54.8% of the QML subset's, above the proposed 50%. The final audit recommends a **CONDITIONAL GO** for a Task 3 limited to Phase 2 closure and Phase 3 preparation. Phase 3 remains on hold. [Final audit](evidence/task-02/AUDIT.md) [Task 2 plan](../tasks/TASK-02-PLAN.md), [Orchestration record](evidence/task-02/ORCHESTRATION.md), [Headless prototype screenshot](evidence/task-02/headless-sway-prototype.png)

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
| 11 | Matched performance benchmark | Partial | All 20 runs of the verified release matrix at `6a2127d` were valid. Every run missed the RSS budgets. The relative PSS criterion is met only with Mesa pinned. The full Phase 3 gate remains open. [Results](#performance-results), [Audit](evidence/task-02/AUDIT.md), [Method](../../benchmarks/run_all.sh) |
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

| Final run at `6a2127d`, 2026-12-05 | Recorded result |
|---|---|
| `debug` (GCC 16) | 110/110 |
| `debug-clang` (Clang 23) | 110/110, zero warnings |
| `asan-ubsan`, with `ASAN_OPTIONS=detect_leaks=1` and the shell E2E variant | 107/107 |
| `tsan` | 105/105. One decoder test is excluded from the TSan presets, because uninstrumented libpng/libjpeg `longjmp` triggers a TSan interceptor abort. `called_from_lib` suppressions cover calls from specific uninstrumented libraries. |
| `release`, through `benchmarks/run_all.sh` (fresh, `--clean-first`) | Built. 14 GCC `-Wmaybe-uninitialized` warnings, all in unit-test translation units inside libstdc++ `std::move_only_function` moves. Product code has 0. |

The E2E harness checks workspace actions, popup grab and dismissal, output hotplug and resource cleanup, niri reconnection, corrupt config archival and fallback, GPU initialization failure, non-Latin labels and graceful SIGTERM. [Shell E2E driver](../../tests/integration/shell_e2e.py), [E2E option](../../tests/integration/CMakeLists.txt), [TSan suppressions](../../tests/sanitizers/tsan.supp)

The verified matrix is reproduced with `benchmarks/run_all.sh <git-ignored-or-external-dir>`. It builds Release from a clean tree, stops on build errors and checks provenance; see the [benchmark guide](../../benchmarks/README.md). For a single variant, the effective settings are reproduced with the following commands. Output directory names are local examples. The archive preserves run settings and JSON results. [Runner](../../benchmarks/bench.py), [Run metadata](evidence/task-02/bench/jgt-system/run-001.json)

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

**MEASURED, VERIFIED BUILD.** These results come from the final matrix, built from a clean tree at `6a2127d`. `benchmarks/run_all.sh` ran a fresh configure and a `--clean-first` Release build, which succeeded. The executable recorded HEAD `6a2127d` and SHA-256 `f8724662…`, and both were re-checked before each run. All 20 runs were valid. [Final summary](evidence/task-02/bench-final/summary.md), [Final audit](evidence/task-02/AUDIT.md)

Run conditions were the same for JGT Release and Quickshell 0.2.1 within each EGL pair:

- private headless Sway 1.12 with GLES2 on the boot-VGA Intel GPU (i915, Mesa 26.2.8);
- one 1920×1080 output at scale 1;
- private XDG paths;
- the same deterministic fake niri;
- 10 s warmup and 60 s idle;
- 20 workspace switches 250 ms apart.

The private compositor is pinned to Mesa. In the `system` pair both targets use the default GLVND order. In the `mesa` pair both are pinned to Mesa as a what-if. Every run rendered on the iGPU and opened no NVIDIA device. Under the default order, both targets load the NVIDIA EGL vendor libraries without using them. [Graphics identity](evidence/task-02/AUDIT.md#2-gpu-and-graphics-stack-identity)

The comparison covers a feature-matched subset: bar, workspace pills, focused app ID, clock, dock, solid wallpaper and calendar. The full production QML shell is outside it. The results support no claim of overall superiority.

Values are median (min–max) of five runs, for the main process. In these runs the process tree equals the main process.

| Metric | [JGT system](evidence/task-02/bench-final/jgt-system/summary.md) | [JGT Mesa](evidence/task-02/bench-final/jgt-mesa/summary.md) | [QML system](evidence/task-02/bench-final/qml-system/summary.md) | [QML Mesa](evidence/task-02/bench-final/qml-mesa/summary.md) |
|---|---:|---:|---:|---:|
| RSS (MiB) | 118.9 (118.8–119.1) | 78.8 (78.6–79.0) | 192.9 (192.7–193.2) | 152.2 (152.1–152.5) |
| PSS (MiB) | 43.9 (43.9–44.0) | 30.4 (30.3–30.7) | 80.2 (80.0–80.4) | 65.0 (64.9–65.1) |
| USS (MiB) | 29.8 (29.8–29.8) | 22.9 (22.9–23.2) | 51.7 (51.6–52.0) | 45.0 (44.9–45.1) |
| Anonymous PSS (MiB) | 27.8 (27.8–27.9) | 21.0 (21.0–21.2) | 50.8 (50.7–51.0) | 43.5 (43.5–43.6) |
| Threads | 7 (7–7) | 7 (7–8) | 23 (23–24) | 23 (23–23) |
| FDs | 18 (18–18) | 18 (18–18) | 35 (35–35) | 35 (35–35) |
| Startup (ms) | 97.6 (95.9–105.7) | 86.2 (78.1–97.0) | 215.3 (204.2–239.7) | 191.3 (182.5–213.0) |
| Idle CPU (% of one CPU) | 0.000 (0.000–0.017) | 0.000 (0.000–0.017) | 0.017 (0.000–0.033) | 0.000 (0.000–0.017) |
| Idle context switches/s | 0.033 (0.033–0.033) | 0.033 (0.033–0.250) | 0.533 (0.433–0.633) | 0.583 (0.567–0.667) |
| CPU per workspace switch (ms) | 2.50 (2.00–2.50) | 2.00 (2.00–2.50) | 5.50 (5.00–6.50) | 6.00 (5.50–6.00) |
| Native frame CPU p50 / p95 (µs) | 490 / 1867 | 468 / 1693 | — | — |
| i915 DRM resident (MiB, outside RSS) | 34.0 | 34.0 | 41.4 | 41.9 |
| Idle dGPU runtime-active (ms) | 0 (0–0) | 0 (0–0) | 0 (0–24558) | 0 (0–0) |

The single QML run with dGPU activity coincided with a host dGPU resume. The kernel logged it at 14:10:32, 27 s after the user unlocked the session. The counter covers the whole device and cannot attribute activity to a process. [Audit §2](evidence/task-02/AUDIT.md#2-gpu-and-graphics-stack-identity)

**Earlier archives.**

- `574741d` ([bench/](evidence/task-02/bench/)) is **unverified**. Its build ran through a pipeline that hid the build's exit status, and no binary revision or hash was recorded. It is historical only.
- `d2c5c44` ([bench-audit/](evidence/task-02/bench-audit/summary.md)) is verified. It differs from the final matrix mainly in the system-order PSS and USS: JGT 72.6 / 63.3 MiB against 43.9 / 29.8 MiB. That is host page-cache state, not code. [Audit §3.2](evidence/task-02/AUDIT.md#32-conclusions)

### Budgets and bottleneck

- **MEASURED. Idle RSS budgets: every run of every variant misses Lite (45 MiB) and Balanced (60 MiB).**
  - Pinned to Mesa, the shared Mesa libraries alone are about 39 MiB RSS, and Mesa's own heap adds about 11 MiB more.
  - Under the default order, about 35 MiB of unused NVIDIA vendor libraries come on top.
  - JGT's own heap is about 0.85 MiB, according to a Valgrind Massif profile of the release binary.
  - No GLES client can meet these budgets on this stack. [Attribution](evidence/task-02/AUDIT.md#31-where-the-native-shells-memory-goes)
- **MEASURED. Idle CPU.** All runs met the 0.1% limit. The native engine renders nothing when idle and clean, but no settled-window frame-counter trace exists for the strict Phase 3 criterion.
- **OPEN-5. The relative criterion is not met under the default order.**
  - Native PSS as a share of the QML subset: 54.8% under system order (57.0% at `d2c5c44`), against the proposed ≤ 50%. Pinned to Mesa: 46.8% (37.7%).
  - The anonymous-memory ratio is stable across sessions, at 54.7% and 48.3%.
  - Absolute PSS and USS move by about 30 MiB with host page-cache state. The JGT system variant met the proposed Lite targets (PSS 45, USS 30 MiB) in the fresh session and missed them in the aged one. Shared Qt pages likewise lower the QML side while the user's live Quickshell runs.
  - The audit recommends an anonymous-memory and relative-PSS gate with RSS always reported. It also recommends the guarded Mesa opt-in as the main lever, and keeps ADR-0020 deferred. [Audit §5](evidence/task-02/AUDIT.md#5-decisions)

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

- The benchmark measures target-process costs with a fake niri and a solid wallpaper. It omits combined shell-plus-niri memory and does not establish wallpaper buffer retention after release on real niri (A-1). At the recorded 100 Hz tick rate, one tick in 60 s is about 0.017 percentage points of one logical CPU. Native switch windows include shell responses to additional frame-counter IPC queries. Frame CPU includes startup and interaction samples, and no corresponding QML frame instrument exists. The subset benchmark was repeated on the post-fix tree (`6a2127d`). Absolute PSS and USS depend on host page-cache state and on the user's live Quickshell; see [Audit §3.2](evidence/task-02/AUDIT.md#32-conclusions). [Benchmark guide](../../benchmarks/README.md), [Runner](../../benchmarks/bench.py), [ADR-0014](../adr/0014-wallpaper-path.md)
- Headless llvmpipe hotplug initially failed the ordinary E2E 2 MiB limit in 4 of 24 runs. A glibc allocator probe saw RSS oscillating by about 10 MiB. With a fixed mmap threshold the release probe levelled at +2.4 MiB by 500 cycles and held through 800, with FDs and threads constant. The 2 MiB assertion remained in the 20-cycle test, with the allocator threshold fixed for the test process and 30/30 repeat passes. The ASan variant checks FDs and threads and records RSS separately. [Hotplug probe](evidence/task-02/hotplug-rss-probe.txt), [P6 notes](../tasks/P6-NOTES.md)
- Real-niri functional evidence is limited to manual nested checks, with no archived step-by-step manual log. Tier 2 automated scenarios, physical hotplug and mixed-scale acceptance, full parity ports, visual goldens, fuzzing and crash/durability fault injection remain open. `render.partialRedraw` stays off, guarded in-shell Mesa selection requires main-device feedback, and both CPU raster and Studio/gallery remain pending. [Testing plan](../../TESTING.md), [Wayland notes](../tasks/P3-NOTES.md), [Security review](evidence/task-02/REVIEW.md)

| Gate | Result | Evidence and remaining work |
|---|---|---|
| Phase 1, native foundation | Pass for recorded engineering checks | Isolated configured frame, clean teardown and actionable EGL-init failure. Offline Doctor JSON and final CTest/sanitizer results were recorded. [Final tests](evidence/task-02/ORCHESTRATION.md), [Offline CLI test](../../tests/integration/jgtctl.cmake) |
| Phase 2, interactive engine | Hold | Unit and isolated rendering checks passed. Fractional-scale and full multi-output interaction acceptance, the full Unicode/visual corpus and the SVG decision remain open. [Engine notes](../tasks/P4-NOTES.md), [Roadmap](../../ROADMAP.md#phase-gates) |
| Phase 3, proof of performance | Hold | Relative PSS medians meet the proposed ratio only with Mesa pinned: 46.8%, against 54.8% under the default order. Measured readiness is below 500 ms. Cold-start conditions, the strict settled-frame criterion, zero regressions against the ported parity checks, wallpaper A-1, guarded Mesa selection and buffer-age redraw validation remain unverified. OPEN-5 and ADR-0020 still need a decision. [Measurements](#performance-results), [Phase 3 contract](../../ROADMAP.md#phase-3-measurement-contract) |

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

The orchestration database records 17 Codex calls in write mode since 2026-12-04 23:20, totaling 146 minutes of wall time. Ten reached the 600 s timeout and received continuation calls. One call reached the Codex plan's usage limit. Completed calls recorded 8,879,596 input tokens (8,352,128 cached and 527,468 uncached) and 115,512 output tokens. Timed-out calls have no recorded token counts. The record supplies no monetary cost. Claude prepared briefs, integrated changes and ran private-socket validation outside the restricted peer environment.

**Final audit.**

- Codex part 2A, a read-only independent audit at `d2c5c44`, took 319.8 s and used 2,950,851 input tokens (208,195 uncached) and 13,630 output tokens.
- Codex part 2B stopped at the plan's usage limit after 133.4 s. Its partial changes were completed and verified by Claude. The usage limit leaves no token record.
- Claude ran the verified matrices, the Massif heap profiles and the full test matrix. [Audit §8](evidence/task-02/AUDIT.md#8-peer-usage-and-validation) [Peer ledger and task IDs](evidence/task-02/ORCHESTRATION.md#peer-usage-ai-peer-usage-database)

## Next steps requiring user decisions

1. **OPEN-5.** Choose the Phase 3 memory gate. Continue reporting RSS against its current budgets. Decide whether PSS and USS govern acceptance, with the relative and absolute thresholds stated explicitly. [ADR-0013](../adr/0013-memory-metrics.md)
2. **ADR-0006.** Confirm the interim SVG default and authorize the peak-PSS, mixed-workload cancellation and dependency evidence needed for a final choice. [SVG spike](#svg-spike-and-adr-0006)
3. **ADR-0020.** Decide whether to reopen a Lite CPU raster prototype if RSS remains gating or the applicable Lite PSS target is missed. [ADR-0020](../adr/0020-cpu-raster-backend.md)
4. **GLVND test-harness exception.** Accept it as written in ADR-0016, or ask for another approach. AGENTS.md is unchanged until you decide. [ADR-0016](../adr/0016-gpu-selection.md#test-harness-exception-pending-owner-acceptance-2026-12-05)
5. **Task 3.** The audit's verdict is **CONDITIONAL GO** for a Task 3 scoped to Phase 2 closure and Phase 3 preparation, and **NO-GO** for Phase 3 exit, services or migration. Review the blockers and authorize the next bounded scope, including Studio/gallery if you want it. Full migration still requires the separate Phase 3 go/no-go. [Audit](evidence/task-02/AUDIT.md#recommendation), [Phase gates](../../ROADMAP.md#phase-gates)
