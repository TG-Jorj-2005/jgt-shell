# Task 2 report

## Summary

**VERIFIED** Task 2 delivered the C++23 foundation and an isolated shell prototype with a bar, workspace controls, clock, focused app ID, basic dock, static wallpaper and xdg calendar popup. The user authorized the workspace, MIT licence and development packages. The prototype was exercised with headless Sway and fake niri. The verified release matrix at `1f4cda7`, the final source revision, shows the following for the native subset, in both EGL variants: lower PSS, USS, threads, FDs, idle wakeups and switch CPU, and quicker readiness. It misses the Lite and Balanced RSS budgets. Under the default vendor order, its PSS was 48.6% of the QML subset's in the final matrix, and 54.8% and 57.0% in two earlier verified matrices. The ratio depends on host page-cache state. Its anonymous-memory ratio is stable at about 55%, above the proposed 50%. The final audit recommends a **CONDITIONAL GO** for a Task 3 limited to Phase 2 closure and Phase 3 preparation. Phase 3 remains on hold. [Final audit](evidence/task-02/AUDIT.md) [Task 2 plan](../tasks/TASK-02-PLAN.md), [Orchestration record](evidence/task-02/ORCHESTRATION.md), [Headless prototype screenshot](evidence/task-02/headless-sway-prototype.png)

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
| 11 | Matched performance benchmark | Partial | All 20 runs of the verified release matrix at `1f4cda7` were valid. Every run missed the RSS budgets. The relative criterion is met reliably only with Mesa pinned. The full Phase 3 gate remains open. [Results](#performance-results), [Audit](evidence/task-02/AUDIT.md), [Method](../../benchmarks/run_all.sh) |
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

| Final run at `1f4cda7`, 2026-12-05 | Recorded result |
|---|---|
| `debug` (GCC 16) | 110/110, zero warnings in a full clean rebuild |
| `debug-clang` (Clang 23) | 110/110, zero warnings in the rebuild of the affected files |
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

**MEASURED, VERIFIED BUILD.** These results come from the final matrix, built from a clean tree at `1f4cda7`. `benchmarks/run_all.sh` ran a fresh configure and a `--clean-first` Release build, which succeeded. The executable recorded HEAD `1f4cda7` and SHA-256 `32d3b138…`, and both were re-checked before each run. All 20 runs were valid. [Final summary](evidence/task-02/bench-final/summary.md), [Final audit](evidence/task-02/AUDIT.md)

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
| RSS (MiB) | 119.0 (118.8–119.0) | 78.7 (78.6–78.9) | 192.3 (191.9–192.5) | 152.1 (151.8–152.1) |
| PSS (MiB) | 41.4 (41.3–41.4) | 28.8 (28.8–28.8) | 85.2 (85.1–85.7) | 72.1 (72.0–72.3) |
| USS (MiB) | 29.5 (29.5–29.5) | 22.5 (22.4–22.5) | 64.4 (64.2–64.8) | 56.3 (56.2–56.5) |
| Anonymous PSS (MiB) | 27.8 (27.8–27.9) | 21.0 (21.0–21.0) | 50.6 (50.4–51.0) | 43.5 (43.4–43.6) |
| Threads | 7 (7–7) | 7 (7–7) | 23 (23–25) | 23 (23–24) |
| FDs | 18 (18–18) | 18 (18–18) | 35 (35–35) | 35 (35–35) |
| Startup (ms) | 104.0 (98.1–145.2) | 85.5 (82.7–98.1) | 201.9 (198.9–250.4) | 199.7 (195.9–207.9) |
| Idle CPU (% of one CPU) | 0.017 (0.000–0.017) | 0.017 (0.000–0.017) | 0.017 (0.000–0.033) | 0.017 (0.000–0.017) |
| Idle context switches/s | 0.033 (0.033–0.050) | 0.033 (0.033–0.033) | 0.550 (0.517–0.667) | 0.533 (0.450–0.750) |
| CPU per workspace switch (ms) | 2.00 (2.00–2.50) | 2.50 (2.00–2.50) | 5.50 (5.00–5.50) | 5.50 (5.50–6.00) |
| Native frame CPU p50 / p95 (µs) | 464 / 1976 | 476 / 1788 | — | — |
| i915 DRM resident (MiB, outside RSS) | 34.0 | 34.0 | 41.4 | 41.5 |
| Idle dGPU runtime-active (ms) | 0 (0–0) | 0 (0–0) | 0 (0–0) | 0 (0–0) |

No run of the final matrix recorded dGPU activity. In the earlier verified matrices, two QML runs recorded about 24.6 s each. Both coincided with host dGPU resumes that the kernel logged, the second 27 s after the user unlocked the session. The counter covers the whole device and cannot attribute activity to a process. [Audit §2](evidence/task-02/AUDIT.md#2-gpu-and-graphics-stack-identity)

**Earlier archives.**

- `574741d` ([bench/](evidence/task-02/bench/)) is **unverified**. Its build ran through a pipeline that hid the build's exit status, and no binary revision or hash was recorded. It is historical only.
- `d2c5c44` ([bench-audit/](evidence/task-02/bench-audit/summary.md)) is verified. It differs from the final matrix mainly in the system-order PSS and USS: JGT 72.6 / 63.3 MiB against 41.4 / 29.5 MiB. That is host page-cache state, not code.
- `6a2127d` ([bench-6a2127d/](evidence/task-02/bench-6a2127d/summary.md)) is verified. It ran 10 minutes after a session restart. JGT measured 43.9 / 29.8 MiB and QML 80.2 / 51.7 MiB system-order PSS / USS. [Audit §3.2](evidence/task-02/AUDIT.md#32-conclusions)

### Budgets and bottleneck

- **MEASURED. Idle RSS budgets: every run of every variant misses Lite (45 MiB) and Balanced (60 MiB).**
  - Pinned to Mesa, the shared Mesa libraries alone are about 39 MiB RSS, and Mesa's own heap adds about 11 MiB more.
  - Under the default order, about 35 MiB of unused NVIDIA vendor libraries come on top.
  - JGT's own heap is about 0.85 MiB, according to a Valgrind Massif profile of the release binary.
  - No GLES client can meet these budgets on this stack. [Attribution](evidence/task-02/AUDIT.md#31-where-the-native-shells-memory-goes)
- **MEASURED. Idle CPU.** All runs met the 0.1% limit. The native engine renders nothing when idle and clean, but no settled-window frame-counter trace exists for the strict Phase 3 criterion.
- **OPEN-5. The relative criterion is not reliably met under the default order.**
  - Native PSS as a share of the QML subset under system order was 48.6% in the final matrix, 54.8% at `6a2127d` and 57.0% at `d2c5c44`, against the proposed ≤ 50%. Pinned to Mesa it was 40.0%, 46.8% and 37.7%.
  - The anonymous-memory ratio is stable across the three sessions. It is 54.9–55.1% under system order, which fails, and 48.2% pinned, which passes.
  - Absolute PSS and USS move by up to about 30 MiB with host page-cache state. The JGT system variant met the proposed Lite targets (PSS 45, USS 30 MiB) in the two later sessions and missed them in the aged one. The QML side moves too, because it shares Qt pages with the user's live Quickshell: its system-order PSS was 127.5, 80.2 and 85.2 MiB.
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

- The benchmark measures target-process costs with a fake niri and a solid wallpaper. It omits combined shell-plus-niri memory and does not establish wallpaper buffer retention after release on real niri (A-1). At the recorded 100 Hz tick rate, one tick in 60 s is about 0.017 percentage points of one logical CPU. Native switch windows include shell responses to additional frame-counter IPC queries. Frame CPU includes startup and interaction samples, and no corresponding QML frame instrument exists. The subset benchmark was repeated on both post-fix trees (`6a2127d` and `1f4cda7`). Absolute PSS and USS depend on host page-cache state and on the user's live Quickshell; see [Audit §3.2](evidence/task-02/AUDIT.md#32-conclusions). [Benchmark guide](../../benchmarks/README.md), [Runner](../../benchmarks/bench.py), [ADR-0014](../adr/0014-wallpaper-path.md)
- Headless llvmpipe hotplug initially failed the ordinary E2E 2 MiB limit in 4 of 24 runs. A glibc allocator probe saw RSS oscillating by about 10 MiB. With a fixed mmap threshold the release probe levelled at +2.4 MiB by 500 cycles and held through 800, with FDs and threads constant. The 2 MiB assertion remained in the 20-cycle test, with the allocator threshold fixed for the test process and 30/30 repeat passes. The ASan variant checks FDs and threads and records RSS separately. [Hotplug probe](evidence/task-02/hotplug-rss-probe.txt), [P6 notes](../tasks/P6-NOTES.md)
- Real-niri functional evidence is limited to manual nested checks, with no archived step-by-step manual log. Tier 2 automated scenarios, physical hotplug and mixed-scale acceptance, full parity ports, visual goldens, fuzzing and crash/durability fault injection remain open. `render.partialRedraw` stays off, guarded in-shell Mesa selection requires main-device feedback, and both CPU raster and Studio/gallery remain pending. [Testing plan](../../TESTING.md), [Wayland notes](../tasks/P3-NOTES.md), [Security review](evidence/task-02/REVIEW.md)

| Gate | Result | Evidence and remaining work |
|---|---|---|
| Phase 1, native foundation | Pass for recorded engineering checks | Isolated configured frame, clean teardown and actionable EGL-init failure. Offline Doctor JSON and final CTest/sanitizer results were recorded. [Final tests](evidence/task-02/ORCHESTRATION.md), [Offline CLI test](../../tests/integration/jgtctl.cmake) |
| Phase 2, interactive engine | Hold | Unit and isolated rendering checks passed. Fractional-scale and full multi-output interaction acceptance, the full Unicode/visual corpus and the SVG decision remain open. [Engine notes](../tasks/P4-NOTES.md), [Roadmap](../../ROADMAP.md#phase-gates) |
| Phase 3, proof of performance | Hold | Under the default order, relative PSS medians were 48.6–57.0% across three verified matrices, and the anonymous-memory ratio is stable at about 55%. Pinned to Mesa, both meet the proposed ratio: 40.0% PSS and 48.2% anonymous in the final matrix. Measured readiness is below 500 ms. Cold-start conditions, the strict settled-frame criterion, zero regressions against the ported parity checks, wallpaper A-1, guarded Mesa selection and buffer-age redraw validation remain unverified. OPEN-5 and ADR-0020 still need a decision. [Measurements](#performance-results), [Phase 3 contract](../../ROADMAP.md#phase-3-measurement-contract) |

## Changed files

The Task 2 implementation is recorded in `b1d82ab..ecdb5ef`, following the Task 1 import at `b1d82ab`. `git log --oneline b1d82ab..ecdb5ef` lists the implementation, tests, fixes and evidence commits. `git diff --stat b1d82ab..ecdb5ef` lists the paths. The report draft and the final audit follow in `ecdb5ef..HEAD`: `8dce6c8` adds the report draft, `d2c5c44` adds benchmark provenance and attribution, `6a2127d` and `1f4cda7` contain the audit fixes, and the remaining commits add evidence and documentation.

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

- Codex part 1 (benchmark provenance and attribution, write mode) ended at the 600 s timeout with its changes in place. Claude completed them as `d2c5c44`. A timeout leaves no token record.
- Codex part 2A, a read-only independent audit at `d2c5c44`, took 319.8 s and used 2,950,851 input tokens (208,195 uncached) and 13,630 output tokens.
- Codex part 2B stopped at the plan's usage limit after 133.4 s. Its partial changes were completed and verified by Claude. The usage limit leaves no token record.
- Codex's final review of the fixes and audit took 168.3 s and used 928,694 input tokens (105,654 uncached) and 7,299 output tokens. It agreed with the verdict and found five issues.
- The resulting fix package ran in write mode on a new task, because the first task's token budget was spent. It took 357.1 s and used 1,358,944 input tokens (91,616 uncached) and 15,956 output tokens. Claude verified and committed it as `1f4cda7`.
- Claude ran the three verified matrices, the Massif heap profiles and the full test matrix. [Audit §8](evidence/task-02/AUDIT.md#8-peer-usage-and-validation) [Peer ledger and task IDs](evidence/task-02/ORCHESTRATION.md#peer-usage-ai-peer-usage-database)

## Next steps requiring user decisions

1. **OPEN-5.** Choose the Phase 3 memory gate. Continue reporting RSS against its current budgets. Decide whether PSS and USS govern acceptance, with the relative and absolute thresholds stated explicitly. [ADR-0013](../adr/0013-memory-metrics.md)
2. **ADR-0006.** Confirm the interim SVG default and authorize the peak-PSS, mixed-workload cancellation and dependency evidence needed for a final choice. [SVG spike](#svg-spike-and-adr-0006)
3. **ADR-0020.** Decide whether to reopen a Lite CPU raster prototype if RSS remains gating or the applicable Lite PSS target is missed. [ADR-0020](../adr/0020-cpu-raster-backend.md)
4. **GLVND test-harness exception.** Accept it as written in ADR-0016, or ask for another approach. AGENTS.md is unchanged until you decide. [ADR-0016](../adr/0016-gpu-selection.md#test-harness-exception-accepted-by-the-owner-with-conditions-2026-12-05)
5. **Task 3.** The audit's verdict is **CONDITIONAL GO** for a Task 3 scoped to Phase 2 closure and Phase 3 preparation, and **NO-GO** for Phase 3 exit, services or migration. Review the blockers and authorize the next bounded scope, including Studio/gallery if you want it. Full migration still requires the separate Phase 3 go/no-go. [Audit](evidence/task-02/AUDIT.md#recommendation), [Phase gates](../../ROADMAP.md#phase-gates)

## Addendum: Task 2 gate closure (Task 3 stage G, 2026-12-05)

This addendum records the gate-closure work that the owner authorized on 2026-12-05 ([Task 3 plan](../tasks/TASK-03-PLAN.md), stage G). The sections above remain the Task 2 record at `1f4cda7`.

### Owner decisions applied

| Decision | Result | Record |
|---|---|---|
| OPEN-5, Phase 3 memory gate | Option C, adopted after Codex confirmed it independently (package G0) with one change: anonymous PSS instead of total PSS. The gate is: median JGT `Pss_Anon` ≤ 50% of the QML subset per like-for-like EGL pair, and JGT private memory excluding clean file pages ≤ 30 MiB. RSS stays reported and non-gating. | [ADR-0013](../adr/0013-memory-metrics.md), [ROADMAP](../../ROADMAP.md#phase-gates) |
| SVG backend | librsvg retained. LunaSVG + PlutoVG remain a possible future alternative. | [ADR-0006](../adr/0006-images-and-svg.md) |
| ADR-0020, CPU raster | Deferred. The memory gate passes without it. | [ADR-0020](../adr/0020-cpu-raster-backend.md) |
| GLVND harness exception | Accepted on four conditions, each with its evidence. Product runs use no injection. | [ADR-0016](../adr/0016-gpu-selection.md#test-harness-exception-accepted-by-the-owner-with-conditions-2026-12-05) |
| Licence (OPEN-2) | MIT. The approval was given on 2026-12-04; ADR-0015 and AGENTS.md now say so. | [ADR-0015](../adr/0015-licence.md) |

### Work packages

| Package | Commit | Content |
|---|---|---|
| G2 | `745d5b8` | Redaction at every log sink, niri metadata retry, config contracts, GPU recovery, bounded worker shutdown |
| G4 | `7874a0f` | Phase 3 harness: ABBA matrix, `product` policy, gate evaluator, Tier 2 real-niri fixture, ported parity checks |
| G1a | `c9cbe60` | Nested rounded clips, fractional-scale input, renderer boundary check |
| G3a | `cf04368` | `graphics.eglVendor = auto`, `malloc_trim` after bursts, wallpaper release counters |
| G3b | `15369af` | Buffer-age partial redraw behind `render.partialRedraw`, with precise swap damage |
| G1b | `d2bfc46`, `2ebcfd3` | Unicode corpus, golden images, image-ledger pressure without `wp_viewporter` |
| Fixes | `bccc2bc`, `d0a9860`, `3db526e`, `e703ba9`, `0b19cae`, `4dada0d`, `bde0b22` | journald isolation, shutdown after a detached worker, settled idle counter, release warnings, benchmark keys |
| Keyboard focus | `09c5a62`, `95ed244` | The bar never takes keyboard focus implicitly. An explicit, bounded bar keyboard mode, and the stale-leave fix |
| Sanitizers | `03b39d2`, `dec220b`, `a781ede` | Allocation-count test excluded from sanitizer builds. TSan suppresses data races with a libgallium frame, and TSan builds read every texture-upload byte in instrumented code |
| Gate review fixes | `b77bd91` | Cold-start eviction verified with `mincore`; `bar.focus` rate limit and no renewal; wire-level `damage_buffer` check |
| Allocator | `f55fb3c` | Fixed glibc mmap threshold: an image-wallpaper reconfigure no longer keeps 8 MiB of free heap |
| Hygiene | `3b2d4cb` | Python bytecode is no longer tracked; it dirtied the tree that the benchmark provenance check inspects |
| Gate review 2 fixes | `e12bdbe` | Startup measured to first presentation; `bar.focus` sessions bounded across output switches, with a 30 s cooldown after an unattended timeout; feedback on retained-shm commits; parser object lifetimes |

### Final gate matrix (MEASURED, `e12bdbe`)

Command: `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa build/bench/g5-gate2-product-mesa`. It ran from 19:55 to 20:11 UTC on 2026-12-05, with nothing else built or tested at the same time. [Summary](evidence/task-02/g5/gate-product-mesa-summary.md)

- **Build and provenance.** A fresh configure and a `--clean-first` release build succeeded with 0 warnings. Git HEAD was `e12bdbe2`, not dirty. JGT SHA-256 `57744fa4…a01bad`, Quickshell SHA-256 `f73998c2…9688`. Both were recorded and re-checked during the matrix.
- **Environment.** A private headless Sway hosts niri 26.04 as a winit client, never `--session`. Rendering uses GLES2 on the boot-VGA Intel RPL-S (i915, Mesa 26.2.8). The output is 1920×1080 at scale 1, with the Lite profile. Each target ran 6 times in interleaved ABBA blocks, with 10 s warmup and 60 s idle.
- **Graphics identity (VERIFIED, per run).** JGT used the `product` policy with no injection and selected `auto → i915 → mesa` (EGL vendor "Mesa Project" 1.5, renderer "Mesa Intel(R) Graphics (RPL-S)", OpenGL ES 3.2). The QML fixture was pinned to Mesa under the ADR-0016 exception: the same renderer, OpenGL 4.6 Compatibility Profile.
- **dGPU.** It was `suspended` before and after, and `runtime_active_time` stayed at 541019 ms. All 12 runs were accepted at the first attempt.
- **Cold start (VERIFIED).** Before each cold run, the JGT executable's 1.8 MiB of page cache was advised out, and `mincore` confirmed 0 resident bytes in 6 of 6 runs. The 130 system libraries that the live desktop also maps stay cached, as they would at any session login.

| Metric (main process, median of 6, min–max) | JGT product | QML Mesa |
|---|---:|---:|
| Pss_Anon (MiB) | 20.16 (20.12–20.25) | 42.97 (42.23–43.57) |
| Private excluding clean file (MiB) | 20.17 | 43.25 |
| PSS / USS (MiB) | 33.2 / 22.7 | 86.4 / 65.6 |
| RSS (MiB) | 80.4 | 151.2 |
| Shell plus niri, Pss_Anon (MiB) | 55.1 | 77.9 |
| Threads / FDs | 8 / 19 | 22 / 35 |
| Cold start: exec to first presentation (ms) | 111.0 (106.0–119.5) | — |
| Cold start: exec to READY (ms) | 97.4 (92.3–105.2) | — |
| Warm start: exec to first presentation (ms) | 106.1 (100.8–160.3) | — |
| Startup: exec to READY (ms) | 92.1 | 227.0 |
| Idle CPU (% of one CPU) / context switches per second | 0 / 0.22 | 0.017 / 0.71 |
| CPU per workspace switch (ms) | 2.5 | 5.0 |
| Frames in the settled window | 0 in 6 of 6 runs | — |

QML has no first-presentation figure, because the Quickshell fixture exposes no shell IPC. `gate.py`: **PASS**.
- Pss_Anon ratio: 46.91% (limit 50%).
- JGT private memory: 20.2 MiB (limit 30 MiB).
- Cold start to first presentation: 111.0 ms (limit 500 ms).
- RSS budgets missed: Lite idle (45 MiB), Lite interactive (80 MiB), Balanced idle and Ultra idle. They are non-gating and shown. An intermediate gate matrix at `3b2d4cb` gave 47.31%. [Summary](evidence/task-02/g5/gate-3b2d4cb-product-mesa-summary.md)

### Pre-review release matrix (MEASURED, `95ed244`)

Command: `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa build/bench/g5-final-product-mesa`. The run lasted from 18:25 to 18:40 UTC on 2026-12-05. Nothing else was built or tested during it. [Summary](evidence/task-02/g5/prereview-product-mesa-summary.md)

- **Build and provenance.** A fresh configure and a `--clean-first` release build succeeded with 0 warnings. Git HEAD was `95ed2441`, not dirty. The JGT binary SHA-256 is `f6525e8c…a01ff` and the Quickshell SHA-256 is `f73998c2…9688`; both were recorded and re-checked during the matrix.
- **Environment.** A private headless Sway hosts niri 26.04 as a winit client, never `--session`. Rendering uses GLES2 on the boot-VGA Intel RPL-S (i915, Mesa 26.2.8). The output is 1920×1080 at scale 1, with the Lite profile. Each target ran 6 times, interleaved ABBA, with 10 s warmup and 60 s idle.
- **Graphics identity (VERIFIED, per run).** JGT ran with the `product` policy and no injection. It selected `auto → i915 → mesa` (reason `mesa-driver`): EGL vendor "Mesa Project" 1.5, renderer "Mesa Intel(R) Graphics (RPL-S)", OpenGL ES 3.2 Mesa 26.2.8. The QML fixture was pinned to Mesa under the accepted ADR-0016 exception: renderer "Mesa Intel(R) Graphics (RPL-S)", OpenGL 4.6 Compatibility Profile.
- **dGPU.** It was `suspended` before and after the pair, and `runtime_active_time` stayed at 541019 ms, so it never woke. All 12 runs were accepted at their first attempt.

| Metric (main process, median of 6) | JGT product | QML Mesa |
|---|---:|---:|
| Pss_Anon (MiB) | 20.43 | 42.45 |
| Private excluding clean file (MiB) | 20.45 | 42.72 |
| PSS (MiB) | 31.3 | 84.2 |
| USS (MiB) | 22.9 | 67.1 |
| RSS (MiB) | 81.0 | 151.1 |
| Shell plus niri, Pss_Anon (MiB) | 56.6 | 78.6 |
| Threads / FDs | 8 / 19 | 22 / 35 |
| Startup to ready (ms) | 98.4 (94.9–149.3) | 234.9 (211.2–273.1) |
| Fresh-XDG start, page cache not evicted (ms) | 93.6 (80.9–99.6) | — |
| Idle CPU (% of one CPU) | 0.017 | 0.017 |
| Idle context switches/s | 0.20 | 0.70 |
| CPU per workspace switch (ms) | 2.0 | 5.25 |
| Frames in the settled window | 0 in 6 of 6 runs | — |

`gate.py`: **PASS**.
- The Pss_Anon ratio is 48.13% (limit 50%), and JGT private memory is 20.4 MiB (limit 30 MiB).
- The RSS budgets for Lite idle (45 MiB), Lite interactive (80 MiB), Balanced idle and Ultra idle are missed. They are shown as non-gating.
- Earlier matrices agree: 48.03% at `2ebcfd3` and 48.13% at `bde0b22`.

**Superseded matrices.**
- `2ebcfd3` (`build/bench/g5-product-mesa`, 48.03%) is archived as earlier evidence only. Its JGT sample 5 needed a third attempt after host dGPU activity.
- The preliminary `bde0b22` matrix gave 48.13%.

**Context pair.** The `product-system` matrix at `95ed244` compares the same JGT with the QML subset under the system's default vendor order. `gate.py` correctly rejects it as gate evidence: JGT selected Mesa while the QML shell used the system order. For context, the Pss_Anon ratio is 41.39% (JGT 20.41 MiB, QML 49.32 MiB). The QML shell's RSS is 191.1 MiB, because its default order loads the NVIDIA EGL libraries. The dGPU stayed suspended, and both pairs reproduced the JGT binary digest `f6525e8c…`. [Summary](evidence/task-02/g5/final-product-system-summary.md)

### Remaining memory overhead (MEASURED, `95ed244`, smaps categories of JGT run 1)

- **RSS** is about 81 MiB. The shared Mesa driver accounts for 39.1 MiB of it, but only 9.5 MiB of PSS. Mapped files account for most of the rest: fonts 7.4, C/C++ runtime 4.3, GLib 2.1 and the executable 1.4 MiB. Those file pages are shared with other clients of the same libraries. So this subset on this stack cannot meet the Lite RSS budget (45 MiB) while it links the GLES driver. ADR-0020 (CPU raster) remains the documented path if RSS ever becomes gating.
- **Anonymous memory** is about 20.4 MiB, of which the heap is 15.7 MiB. `mallinfo2` reports 12.2 MB in use. The archived Massif profile attributes about 10.9 MiB of live heap to Mesa: 6.8 MiB from compiling the GLSL program, plus context creation and driver threads. JGT's own heap is about 0.85 MiB.
- **The shader cache matters.** With a warm Mesa shader cache, the normal production case, JGT's Pss_Anon falls from 20.67 to 18.72 MiB (−1.95 MiB) (`benchmarks/probes/shader_cache_probe.py`, [raw](evidence/task-02/g5/shader-cache.txt)). The gate matrix measures the cold-cache case.
- **Surfaces.** The glyph atlas and the GPU textures are 256 KiB each. The solid wallpaper is a 4-byte 1×1 buffer, and the image ledger holds 4 bytes.

### Partial redraw evaluation

Pixel equality holds on llvmpipe and Intel. In real niri, GPU render-engine time fell by about 52% (median 73.8 → 35.5 ms over 40 switches), with no measurable CPU change. The default stays off. Still OPEN before it can default on: mixed 60/144 Hz pixel equality, frame-time and missed-presentation distributions with and without damage tracking, power, and AMD and NVIDIA drivers. Phase 3 asks only for the evaluation, so these do not block the gate. [ADR-0004](../adr/0004-renderer.md#implementation-status-phase-3-2026-12-05)

### Correctness evidence at the final revision (VERIFIED, `e12bdbe`)

| Suite | Result | Notes |
|---|---|---|
| Debug, GCC 16 | 148/148 | `ctest --test-dir build/debug`, 0 warnings |
| Clang | 148/148 | 0 warnings |
| ASan + UBSan, `detect_leaks=1` | 137/137 at `f55fb3c`, 139/139 at `e12bdbe` | Includes `shell_e2e_asan_ubsan`. The LunaSVG branch of one SVG test is skipped, because sanitizer builds compile only librsvg |
| TSan | 137/137 | Same LunaSVG skip; the allocator test is skipped under sanitizer allocators. The preset excludes the `longjmp` decoder test, as documented in `tests/sanitizers/tsan.supp` |
| Release, fresh configure and `--clean-first` | 0 warnings | Built by `run_all.sh` for the final matrix |
| Ported checks, `parity_checks.py` | PASS, PASS | Release `e12bdbe` (SHA-256 `57744fa4…`) on fake niri and on real nested niri 26.04. [Raw](evidence/task-02/g5/parity-e12bdbe.txt) |

Sanitizer changes, each reviewed against the rule that tests are never weakened:

- `03b39d2`. `jgt_gles_allocation_tests` replaces the global `operator new` to count heap allocations per frame. That conflicts with the sanitizer runtimes, and TSan's static runtime defines `operator new` itself, so the test is built only without sanitizers. It still runs in the debug, Clang and release builds.
- `dec220b`. TSan reported a data race inside Mesa's Gallium driver: memory allocated on its shader-compiler thread and freed on the main thread, with every frame inside `libgallium` or libc. The suppression is `race:libgallium`, so only data-race reports with a libgallium frame are hidden. An earlier `called_from_lib:libgallium` hid the driver's mutexes and produced false lock-order inversions, so it was rejected.

### Keyboard-focus regression found by the ported checks

- **Found.** On real nested niri 26.04 (Tier 2), `parity_checks.py` failed at `2ebcfd3`. `c9cbe60` had mapped the bar with layer-shell keyboard interactivity `OnDemand`, and niri gives keyboard focus to an `OnDemand` layer surface when it maps. Starting the shell therefore took keyboard focus from the user's active window. Sway does not do this, so the Tier 1 suite missed it. [Probe output](evidence/task-02/g5/focus-regression.txt)
- **Fixed in `09c5a62`.** The bar maps with `None`. Keyboard navigation is an explicit mode, requested with `jgtctl bar focus [OUTPUT]` (IPC `bar.focus`, an Action-class method with strict parameters and the new code `JGT-IPC-006`). The mode commits `Exclusive` on one bar. Escape, activation, keyboard leave, an outside press, output removal or 10 s without key input releases it. `parity_checks.py` now asserts that niri's focused window is unchanged right after READY.
- **Follow-up in `95ed244`.** Under load, the Clang build failed `shell_e2e_fractional`. A release commits `None`, and the compositor sends `wl_keyboard.leave` afterwards. When `bar.focus` selected the same bar before the shell read that leave, the stale leave ended the new session. The shell now honours a leave or key only after the new session's keyboard enter. The E2E repeats the release-and-refocus cycle six times. Without the fix it failed in 3 of 3 loaded runs; with it, it passed 5 of 5.

### Independent gate review and resolutions

The lead asked Codex for a read-only review of the draft gate at `95ed244` (task `8d3410b8`, 172 s, 1.10M input tokens, 109k uncached). It recommended **HOLD** for both phases. Each finding and its resolution:

| Finding | Severity | Resolution | Evidence |
|---|---|---|---|
| The cold-start figure was not cold. Any non-dumpable same-UID process (user systemd, sd-pam, fusermount3, the benchmark's sway) made `cold_eviction` skip every file, so `evicted` was empty in all runs | High | `b77bd91`: unreadable processes no longer block. Files not mapped by a readable same-UID process are advised `DONTNEED`, and `mincore` verifies their residency. The label says cold only when the JGT binary has 0 resident bytes | Bench self-tests; the final matrix below |
| `bar.focus` had no action rate limit, and a same-UID client could renew the 10 s session indefinitely | High | `b77bd91`: a renewal on the active bar no longer re-arms the idle timer. New or switched sessions use a token bucket (burst 8, one per 2 s), and over-limit requests get `JGT-IPC-002`. Residual risk: a same-UID client already controls the compositor through niri IPC | E2E renewal and rate-limit checks, plus the mutants (burst 100; re-arm) |
| `damage_buffer` was checked only as the shell reported it, not on the wire | Medium | `b77bd91`: the fractional E2E traces the shell's Wayland requests with `WAYLAND_DEBUG=client` and checks each bar's `wl_surface.damage_buffer` at scale 1 and 1.5 | Mutant: EGL damage 1 px narrow → `[0, 0, 1279, 40]` |
| `race:libgallium` also hides races where one stack passes through Mesa | Medium | Narrowing to the allocating frame failed: the shader thread also writes through `realloc`. TSan never saw Mesa's own copy loops anyway. `a781ede` reads every upload byte in instrumented code in TSan builds, so a JGT race on an upload buffer is reported with JGT-only stacks | `__tsan_read1` in the TSan object; TSan 135/135 |
| A-1 was not observed for a full-size buffer, with both processes and a reconfigure | Medium | Observed with `wallpaper_release_probe.py`: niri 26.04 releases a buffer only when it is replaced. The probe also found 8 MiB of free heap kept after each reconfigure, fixed in `f55fb3c` | [A-1 raw](evidence/task-02/g5/a1-wallpaper-release.txt), [ADR-0014](../adr/0014-wallpaper-path.md#verification), unit-test mutant |
| ADR-0016 omitted the nested-niri pin and overstated CTest stripping | Medium | ADR-0016 now lists every harness case precisely. The physical fallback is OPEN (OPEN-6) | [ADR-0016](../adr/0016-gpu-selection.md) |
| The keyboard release paths were overstated; partial-redraw items were open | Medium | The text now names the covered paths. Leave and output removal are covered by review only. The open partial-redraw items are listed; the flag stays off | This addendum |
| Addendum accuracy: superseded matrix, shader-cache units, RSS scope, placeholders | Medium | Corrected | This addendum |

A second read-only review (task `67dbe22e`, 171 s, 851k input tokens, 118k uncached) confirmed these resolutions:
- verified cold eviction;
- wire damage;
- A-1 and the allocator fix;
- the ADR-0016 corrections.

It recommended HOLD on four remaining points, now resolved:

| Finding | Severity | Resolution | Evidence |
|---|---|---|---|
| An output switch restarted the 10 s deadline, so alternating bars kept `Exclusive` focus without user input | High | `e12bdbe`: a session has an absolute deadline that same-bar requests and switches keep; only real key input extends it. An unattended timeout starts a 30 s cooldown (`JGT-IPC-002`, `bar_focus_cooldown_ms`). Through `bar.focus` alone, a same-UID client gets at most 10 s of focus, then must wait 30 s | Mutants (switch resets the deadline; no cooldown) both fail |
| The startup criterion's endpoint is first presentation (PERFORMANCE.md), not READY | Medium | `e12bdbe`: the shell publishes the latest first `wp_presentation` sample of all initial surfaces. The bench derives exec-to-first-presentation on CLOCK_MONOTONIC. `gate.py` checks it against 500 ms only for a verified cold run without a proxy. A related defect was fixed: retained-shm commits requested no feedback, so a static wallpaper could never report a presentation | Fractional E2E startup check 1/3 → 5/5; final matrix below |
| The TSan suppression still hides mixed stacks, and the instrumented read cannot catch a write that lands during the driver call | Medium | Accepted residual risk. TSan cannot observe Mesa's own copy loops, so no suppression change restores that coverage. Upload buffers reach the main thread through the instrumented event-loop handoff, which TSan does see | `tests/sanitizers/tsan.supp` |
| ADR-0004 and ADR-0014 verification items were neither done nor deferred | Medium | Each is now marked done, not applicable or explicitly deferred, with a reason | ADR-0004, ADR-0014 |


### Gate verdicts

Phase 2, JGT Engine ([ROADMAP](../../ROADMAP.md#phase-gates)):

| Exit criterion | Evidence at `e12bdbe` | Verdict |
|---|---|---|
| The demonstrator passes layout, pointer, focus and keyboard checks at fractional scale and on several outputs | `shell_e2e_fractional`: two outputs at scale 1 and 1.5, wire-level `damage_buffer` checks, pointer activation, Tab and Enter navigation, and the release paths through activation, Escape, an outside press and the idle timeout, plus the refocus race. The keyboard-leave and output-removal release paths are covered by code review only. Unit tests: "Engine keeps layout pointer and keyboard focus separate across mixed-scale outputs", "Engine layout and input use logical edges at Wayland fractional scales", "Engine focus traversal wraps and skips disabled or hidden subtrees" | PASS (VERIFIED) |
| The Unicode corpus covers Latin, Romanian diacritics, CJK, Arabic RTL and emoji ZWJ | `tests/text_corpus.hpp`. The "Engine shapes …" unit tests per script, `gles_golden_text_100`, `gles_golden_text_150` and `shell_e2e_unicode` | PASS (VERIFIED) |
| Golden images cover the full-repaint path with correct `damage_buffer` regions | `gles_golden_geometry_100/150` and `gles_golden_text_100/150`. "GLES damage rounds outward and uses the buffer's lower-left origin". `shell_e2e_fractional` checks the `wl_surface.damage_buffer` requests sent for both bars, in buffer pixels at 1× and 1.5×. A mutant 1 px narrow fails | PASS (VERIFIED) |
| The SVG spike selects a backend with recorded measurements | [ADR-0006](../adr/0006-images-and-svg.md): librsvg, measured in the spike; the owner confirmed it on 2026-12-05. LunaSVG + PlutoVG stays a build-time alternative | PASS (VERIFIED) |
| No GL type appears outside the renderer module | `renderer_api_boundary` | PASS (VERIFIED) |
| Texture, atlas and ledger limits hold | The TextureCache and glyph-atlas budget tests, and `shell_e2e_ledger_pressure` (several outputs, no viewporter) | PASS (VERIFIED) |
| The settled idle frame counter does not increase | `assert_settled_idle` in the lifecycle and fractional E2E modes, and the matrix's settled window below | PASS (VERIFIED) |

**Phase 2: PASS.**

Phase 3, Proof of Performance ([ROADMAP](../../ROADMAP.md#phase-gates), [ADR-0013](../adr/0013-memory-metrics.md)). All four hard criteria must hold:

| Exit criterion | Evidence at `e12bdbe` | Verdict |
|---|---|---|
| Memory: median JGT `Pss_Anon` ≤ 50% of the QML subset per like-for-like EGL pair | `gate.py` on `product-mesa`: 46.91% (JGT 20.16 MiB, QML 42.97 MiB) | PASS (MEASURED) |
| Memory: JGT private excluding clean file ≤ 30 MiB | 20.17 MiB | PASS (MEASURED) |
| Zero idle frames after settling | 0 frames in the settled window in 6 of 6 runs; `assert_settled_idle` in Tier 1 | PASS (MEASURED) |
| Cold startup < 500 ms on the reference hardware | Exec to first presentation, page cache of the JGT binary evicted and verified with `mincore` in 6 of 6 runs: median 111.0 ms (106.0–119.5). Exec to READY: 97.4 ms | PASS (MEASURED) |
| Zero correctness regressions against the ported checks | `parity_checks.py` PASS on fake niri and on real nested niri 26.04, release `e12bdbe`. One regression was found and fixed (keyboard focus, `09c5a62`) | PASS (VERIFIED) |

Phase 3 scope items:

| Scope item | Result |
|---|---|
| Equivalent bar, dock and wallpaper subsets compared | ABBA matrix, 6 runs per target. The RSS budgets are reported with misses shown (Lite idle 45 MiB missed at 80.4 MiB) |
| A-1, wallpaper buffer release | Observed false on niri 26.04. The allocator retention it exposed is fixed (`f55fb3c`) |
| `render.partialRedraw` evaluation | Pixel-equal on llvmpipe and Intel, GPU render time −52%. The default stays off, and the remaining default-on checks are deferred (ADR-0004) |
| `graphics.eglVendor` guarded `auto` | Selects Mesa on the i915 boot-VGA node without injection. The dGPU stayed suspended for the entire final matrix. Other hardware is OPEN-6 |
| ADR-0020 decision | Deferred: the memory criterion passes without a CPU raster backend |

**Phase 3: GO** on the engineering gate. All four hard criteria are MEASURED or VERIFIED at the final revision, and two independent reviews have been resolved. Open items that do not block the gate:
- OPEN-6: AMD, NVIDIA-primary and other hybrid hardware are untested.
- Partial redraw: the default-on checks (ADR-0004).
- ADR-0014: compositor restart, deferred to Phase 9.
- The TSan residual risk for driver-side reads.
- OPEN-8, OPEN-9 and OPEN-10 (`pipewire-devel`).

Per AGENTS.md, a passed engineering gate grants no deployment, publication or live-desktop authorization. Full migration still needs the separate Phase 3 go/no-go review by the owner. Task 3 proceeds under the owner's 2026-12-05 authorization.
