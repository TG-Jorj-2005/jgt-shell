# JGT Shell Performance

The Task 1 section records pre-implementation probes and the running QML shell. The Task 2 section records the native prototype and its feature-matched QML subset. Task 1 evidence files are in `docs/reports/evidence/task-01/raw/`. The proposed decisions are in [ADR-0013](docs/adr/0013-memory-metrics.md), [ADR-0016](docs/adr/0016-gpu-selection.md) and [ADR-0020](docs/adr/0020-cpu-raster-backend.md).

## Task 1 evidence

### Reference machine

**VERIFIED** (`environment-snapshot.txt`, `cpu-memory-storage.txt`, `gpu-power-and-processes.txt`):

- **Machine:** Lenovo LOQ 15IRX10 (83JE) with an i7-13650HX (14 cores, 20 threads; x86-64-v3, no AVX-512).
- **Memory:** 15.3 GiB RAM plus 15.3 GiB zram.
- **System:** Fedora 45 Workstation, kernel 7.3.6-300.fc45, niri 26.04, Mesa 26.2.8, libglvnd 1.7.0.
- **Display:** the internal eDP-1, driven by Intel, runs at 1920×1080 and 144.001 Hz, scale 1.0, VRR off.
- **Intel GPU:** i915 uses `card1`/`renderD128`.
- **NVIDIA dGPU:** RTX 5060 Max-Q/Mobile, driver 620.73.04, on `card0`/`renderD129`.
- **dGPU power:** RTD3 is enabled (fine-grained).
  - At 21:45 the dGPU was briefly in D0.
  - At 22:23 and 22:29 it was `suspended`, although niri still held its nodes. It had been active 111 s and suspended 3,532 s since boot.
  - Holding the nodes does not prevent runtime suspend.
- **QML shell (`qs`):** holds only `renderD128`.

### QML baseline

**MEASURED**, uncontrolled: user active, shell idle. Quickshell is `0.2.1^git20260209.dacfa9d`. Evidence: `qml-shell-baseline-60s.txt` (21:45, a 60 s sample, 17 minutes after boot) and `qml-shell-mappings.txt` (22:34, one `smaps` sample).

| Metric | 21:45 | 22:34 |
|---|---:|---:|
| `qs` RSS | 254.1 MiB (anon 90.2, file 163.9) | 196.3 MiB |
| `qs` PSS | 142.5 MiB | 95.9 MiB |
| Anonymous memory | 90.2 MiB | 57.0 MiB |
| Threads / FDs | 25 / 67 | not sampled |
| `nmcli monitor` child | 12.3 MiB RSS, 3.1 MiB PSS | not sampled |
| Tree PSS | 145.6 MiB | not sampled |
| CPU | 0.033 % of one logical CPU over 60.2 s (2 ticks; resolution about 0.017 percentage points) | not sampled |
| Context switches | 0.95 voluntary/s, 0.10 involuntary/s | not sampled |
| DRM memory (i915) | 76.1 MiB total, 31.9 MiB resident | not sampled |

- The QML shell's PSS changed by about 47 MiB within one hour. A single sample is therefore not a baseline. Phase 3 uses the repeated, matched protocol below.
- Mappings in `qs` at 22:34 (RSS / PSS, MiB):
  - NVIDIA EGL vendor libraries 33.1 / 6.6;
  - libLLVM 22.6 / 3.8;
  - libgallium 12.6 / 2.9;
  - Qt6 19.2 / 11.5;
  - fonts 4.5 / 1.3.
- Historical QML reports give RSS 182.7–224.4 MiB, measured by different methods (`peer-codex-qml-audit.md`).

### Native memory floor

**MEASURED** with `mem_floor.c`, 3 runs each, Intel iris, surfaceless. Values are RSS / anon / PSS in MiB. Evidence: `memory-floor.txt` (default vendor order) and `glvnd-pinning-floor.txt` (glvnd vendor pinned to Mesa).

| Stage | Default glvnd order | Pinned to Mesa |
|---|---|---|
| `eglInitialize` | 79.0–79.2 / 11.9 / 22.1 | 39.2 / 5.0 / 9.7 |
| GLES3 context current | 82.9–83.1 / 13.9 / 24.4 | 43.0 / 7.1 / 12.0 |
| Two FBOs (1920×48, 800×600) + one shader program | 92.9–93.2 / 19.9 / 31.1 | 53.1–53.2 / 13.0 / 18.6–18.7 |
| + fontconfig, FreeType (95 glyphs), HarfBuzz | 100.4–100.6 / 21.1 / 32.5 | 60.2–60.6 / 14.2 / 20.1 |
| llvmpipe, final stage (1 run) | 75.5 / 24.8 / 36.6 | — |

- Pinning saves 40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS at the final stage. Rendering stays on Mesa iris.
- With the default order, the largest mappings at context creation (RSS / PSS) are:
  - `libnvidia-gpucomp` 29.6 / 7.4;
  - libLLVM 24.1 / 4.7;
  - libgallium 7.8 / 2.6;
  - `libnvidia-eglcore` 6.7 / 2.5.
- glvnd loads the NVIDIA EGL vendor first (`10_nvidia.json`), then renders with Mesa. The probe kept only `renderD128` open.

**MEASURED** with `render_path_floor.c`, 3 runs each. It adds the planned text stack (Pango/cairo, including a fallback line in Romanian, Greek, Cyrillic, CJK and emoji). Evidence: `render-path-floor.txt`.

| Path, final stage | RSS | PSS | USS |
|---|---:|---:|---:|
| CPU raster: cairo/pixman into 2×2 memfd buffers (bar and panel) | 29.7–30.0 | 12.1–12.2 | 10.1–10.2 |
| GLES3 pinned to Mesa: 2 FBOs, one program and one draw, text uploaded as a texture | 75.3–75.7 | 26.1 | 18.7 |

- The memfd buffers count fully in the probe. A real `wl_shm` client shares them with the compositor.
- The fallback line alone adds about 7.6 MiB RSS and 3.4 MiB PSS, mostly file-backed font pages.
- The first shader program adds about 6 MiB anon on iris.
- **ESTIMATE**: the GLES path with the default vendor order would be about 115 MiB RSS / 38 MiB PSS.
- The dGPU stayed suspended during every CPU-raster and pinned run (`runtime_active_time` unchanged at 111,006 ms).

These are probes, not a shell. Real shell code, caches and surfaces come on top.

### EGL/GLES

**VERIFIED** with `egl_probe.c` (`egl-gles-probe.txt`):

- Mesa EGL 1.5 on `card1`/`renderD128`.
- GLES 3.2 on Mesa Intel RPL-S, GLSL ES 3.20.
- Maximum texture size 16384; 168 GL extensions.
- Present: buffer age, partial update, swap with damage, dma-buf import with modifiers, context robustness, timer queries and parallel shader compile.
- llvmpipe (LLVM 23.1.5) also gives GLES 3.2.

Timings are single runs, not a controlled benchmark:

| Conditions | Wayland connect + `eglInitialize` | Context + make current | Evidence |
|---|---:|---:|---|
| Default vendor order, Intel (2 runs) | 30.9, 34.2 ms | 1.5–1.8 ms | `egl-gles-probe.txt`, `glvnd-pinning-floor.txt` |
| Pinned to Mesa, Intel (7 runs; slow values were first runs after a rebuild) | 17.0–33.5 ms | 1.5–2.4 ms | `glvnd-pinning-floor.txt`, `render-path-floor.txt` |
| llvmpipe | 18.4 ms | 12.4 ms | `egl-gles-probe.txt` |

## Task 2 measurements

**MEASURED, VERIFIED BUILD at `1f4cda7`, the final Task 2 source revision.** Twenty valid runs: five per target and per target EGL setting. All used the same private headless Sway on the Intel GPU, the deterministic fake niri fixture, 10 s warmup, 60 s idle and 20 workspace switches per run. `benchmarks/run_all.sh` built Release from a clean tree and verified the binary's revision and hash before every run.

Native median idle memory, in MiB:

| Target EGL setting | RSS | PSS | USS | Anonymous PSS |
|---|---:|---:|---:|---:|
| System order | 119.0 | 41.4 | 29.5 | 27.8 |
| Mesa pinned by the harness | 78.7 | 28.8 | 22.5 | 21.0 |

- Native PSS was 48.6% of the QML subset under the system order and 40.0% with Mesa pinned. In two earlier verified matrices it was 54.8% and 57.0% under the system order, and 46.8% and 37.7% pinned.
- The anonymous-memory ratio is stable across all three matrices: about 55% under the system order and 48.2% pinned.
- Every run missed the Lite and Balanced RSS budgets.
- Absolute PSS and USS move by up to about 30 MiB with the host's page-cache state. The verified `d2c5c44` matrix, taken in a session 16 h old, measured system-order PSS/USS of 72.6/63.3 MiB, and `6a2127d` measured 43.9/29.8 MiB.
- The `574741d` archive is unverified.

[Final audit](docs/reports/evidence/task-02/AUDIT.md)

The report records the spawn-to-readiness timing boundaries, frame instrumentation, the aborted nested-niri attempt, the hotplug resource probe, and limits on applying subset results to the full QML shell or the Phase 3 gate. [Task 2 report](docs/reports/TASK-02.md)

## Targets

The spec's budgets (source-00 §16, source-03 §9) stay **as written, in RSS**. Every report shows them, misses included. [ADR-0013](docs/adr/0013-memory-metrics.md) adds PSS and USS targets alongside them. Which metric gates Phase 3 is **OPEN-5**, a user decision.

| Graphics profile | Spec RSS idle / interactive | Texture cache start | Proposed additional PSS idle / interactive | Proposed additional USS idle / interactive |
|---|---:|---:|---:|---:|
| Lite | ≤45 / ≤80 MiB | 16 MiB | ≤45 / ≤80 MiB | ≤30 / ≤50 MiB |
| Balanced | ≤60 / ≤100 MiB | 32 MiB | ≤60 / ≤100 MiB | ≤40 / ≤70 MiB |
| Ultra | ≤80 / ≤150 MiB | 64 MiB | ≤80 / ≤150 MiB | ≤60 / ≤110 MiB |

What the measured floors mean for the RSS budgets on this machine:

| Profile | GLES, default glvnd order | GLES, pinned to Mesa | CPU raster ([ADR-0020](docs/adr/0020-cpu-raster-backend.md), deferred) |
|---|---|---|---|
| Lite 45 | missed (floor ≈ 115, estimate) | missed (floor 75.3–75.7) | about 15 MiB headroom |
| Balanced 60 | missed | missed | about 30 MiB headroom |
| Ultra 80 | missed | about 4 MiB headroom | not applicable (Lite only) |

- Recommendation: gate Phase 3 on PSS and USS, and keep RSS visible.
- Revisit ADR-0020 at the Phase 3 gate if the user keeps RSS gating, or if Lite misses its PSS target.

The spec's other targets are engineering goals pending validation:

- idle CPU ≤ 0.1 % of one logical CPU in controlled steady state;
- cold startup ≤ 500 ms on the reference hardware;
- display-synchronised animations and no idle frames;
- bounded resource growth;
- no avoidable dGPU activation;
- diagnostics overhead below 5 MiB, with a recent-diagnostics ring ≤ 512 KiB and application-managed logs of about 20 MiB or less by default.

USS is `Private_Clean + Private_Dirty` from `smaps_rollup`; PSS apportions shared pages. Record the main process and the required process tree. Report GPU memory separately, from DRM fdinfo.

## Profiles and resource policy

| Graphics | Selection and effects | Texture cache | Glyph atlas R8 + RGBA | In-flight decode | Workers (cap) |
|---|---|---:|---:|---:|---:|
| Auto | Lite if MemTotal < 6 GiB, a software renderer (`notify` mode), or maximum texture size < 4096. Balanced otherwise. Never Ultra automatically. | profile | profile | profile | profile |
| Lite | No compositor blur requests. Simple shadows. Animations ≤ 150 ms, no wallpaper transitions, visualizer ≤ 30 fps. | 16 MiB | ≤ 1 + 2 MiB | 24 MiB | 2 |
| Balanced | Compositor blur where available, SDF shadows, crossfade transitions. | 32 MiB | ≤ 2 + 4 MiB | 48 MiB | 3 |
| Ultra | Explicit selection. Optional dynamic palettes, richer animations. | 64 MiB | ≤ 4 + 8 MiB | 96 MiB | 4 |
| Custom | Overrides validated against engine ceilings, capability, energy and pressure constraints. Omitted values come from the base profile. | bounded | bounded | bounded | bounded |

- **One aggregate memory ledger.** It tracks:
  - textures and atlases;
  - in-flight decodes and staging uploads;
  - per-output surface buffers (width × height × 4 × buffer count).

  It reports the total. Under pressure it sheds in this order: optional effects → transitions → thumbnails → texture cache → atlas trim. Correctness never degrades.
- **Worker pool.**
  - It is lazy: no threads before the first job.
  - The queue holds 256 jobs, of which 32 are reserved for interactive work.
  - Every job reserves its peak bytes before admission. A refused reservation is `JGT-RES-002`.
  - Each admitted job owns one completion slot.
  - Lifecycle and critical control work never enter the queue ([ADR-0003](docs/adr/0003-event-loop.md)).
- **Decoding.** Images decode at target size. Untrusted images are bounded to 16 MiB encoded, 8192 px per side and 64 MiB decoded, and never more than the profile's in-flight decode budget. Lists are virtualised and transient render targets are limited.

| Energy | Policy |
|---|---|
| Eco | Visualizer off by default, clock seconds off, reduced animations, animation cap 60 fps, intervals of optional polling (system monitor, weather, update checks) ×4. |
| Balanced | Default cadence and effects within graphics and accessibility limits. |
| Performance | Animate at each output's refresh rate, subject to compositor pacing and harder caps such as Lite's visualizer limit. |

- Essential state is event-driven and never slowed by an energy profile: battery critical, notifications, lock and session, the clock minute.
- Frame caps resolve per output, as min(output refresh, profile cap), honouring visibility and reduced motion.
- AC/battery auto-switching is configurable. It defaults to AC → Balanced and battery → Eco, follows UPower where available, and is re-evaluated after resume.
- Changes affect JGT's resource policy only. The explicit Control Center power-profile action is the separate, user-initiated path to system settings.

Detect at startup, and re-evaluate on change:

- `MemTotal`, `MemAvailable` and PSI availability;
- renderer type and EGL/GLES limits;
- negotiated Wayland protocols;
- output topology, refresh and scale;
- power source and service availability.

The minimum reference is x86-64, 4 GB RAM, an i3 8th-generation / Ryzen 3 3000 class CPU or comparable, compatible Wayland/EGL/GLES, a working niri and 720p. Selection uses capabilities, without CPU-model or RAM admission gates.

Software renderers are governed by `graphics.softwareRendering`:

- `notify` (default): forced Lite, `JGT-GPU-005` as a warning, a persistent indicator and one notification;
- `refuse`: exit with an actionable report;
- `allow`: tests and CI only.

Memory pressure ([DECISIONS.md] v2 §3):

- Arm a PSI trigger `some 150000 2000000` on `/proc/pressure/memory`. Unprivileged windows must be multiples of 2 s; a 1 s window is rejected (VERIFIED, `psi-unprivileged-triggers.txt`).
- On a trigger, enter Reduce at once and log `JGT-RES-001`: caches to 50 %, thumbnails evicted, optional effects off. Then sample `some avg10` at 1 Hz.
- Exit when `avg10` < 2 % for 120 s; sampling then stops. Caches regrow on demand, never by prefetch.
- Without PSI, sample `MemAvailable` every 10 s. Enter below 10 % of MemTotal; exit above 15 %.

## GPU selection and frame pacing

GPU selection ([ADR-0016](docs/adr/0016-gpu-selection.md)):

- Keep the system glvnd vendor order by default.
- Compare the EGL device's render node with the dmabuf feedback main device, and report `JGT-GPU-004` on a mismatch.
- Never force the dGPU, open dGPU nodes for telemetry, call NVML or `nvidia-smi`, or read `/proc/driver/nvidia`. Read only the sysfs `runtime_status`, which does not wake the device.
- Use fdinfo only on FDs the shell already holds, and label it "JGT (this process)".
- Sample the system monitor only while it is visible.
- `graphics.eglVendor = mesa` is a guarded opt-in:
  - it is allowed only for a Mesa-served main device;
  - it is refused with `JGT-GPU-006` on `nvidia`;
  - the variable is removed from every child environment.
- Measured benefit on this laptop: −40.0 MiB RSS and −12.4 MiB PSS. Default-on is decided in Phase 3.

Frame pacing ([ADR-0004](docs/adr/0004-renderer.md)):

- One EGL display and one shared GLES context serve the UI surfaces. Programs are pre-linked before interaction.
- Each frame runs the same pipeline: process events, update models, invalidate affected nodes, lay out the dirty subtree, batch commands, render.
- Swap interval 0 leaves pacing to Wayland frame callbacks. Each output schedules visible animations against monotonic time and its frame opportunities. Pending changes coalesce, and callbacks are deduplicated.
- `wp_presentation` records observed presentation; missing or discarded feedback is recorded too.
- Damage is staged:
  - precise `damage_buffer` regions always;
  - in Phase 2, a full repaint of dirty surfaces;
  - in Phase 3, buffer-age repair behind `render.partialRedraw`. It becomes the default only after pixel tests pass and a benefit is measured.

An idle surface with zero visible changes produces **zero animation ticks, EGL swaps or buffer commits**.

- Initial configure and real events such as clock updates, notifications and hotplug may create damage. Record their reasons separately.
- Stop hidden animations, capture and polling.

The static wallpaper ([ADR-0014](docs/adr/0014-wallpaper-path.md)):

- It uses one output-sized `wl_shm` commit and keeps no EGL swapchain.
- After `wl_buffer.release` the client may free the buffer. It must rebuild on configure, hotplug or compositor restart.
- Whether niri releases early was ASSUMPTION A-1. It was observed false for niri 26.04 on 2026-12-05: niri releases a wallpaper buffer only when a new one replaces it. The buffer stays mapped, about 7.9 MiB per full-HD output, and PSS splits it between the shell and niri ([ADR-0014](docs/adr/0014-wallpaper-path.md#verification)).
- Benchmarks measure both the shell and niri, so memory that moves into the compositor stays visible.
- Transitions are deferred. Solid colours use a 1×1 shm buffer with viewporter.

## Benchmark protocol

The following protocol and regression thresholds are proposed. Run instrumented release builds with identical instrumentation across matched runs. Capture expensive profiles separately. Use isolated XDG directories and a controlled compositor session, with private D-Bus and PipeWire or fixed fixtures appropriate to the scenario. Keep integration and physical-display results identifiable. Use software-rendered CI for deterministic checks and native hardware for presentation, driver and energy claims.

### Equivalence and procedure

1. Record build commits, build flags, tool versions, compositor configuration, service/provider ownership, driver/vendor order, GPU and power state, clock or frequency policy, temperatures and background workload. Match monitor count, logical and buffer sizes, refresh, scaling, VRR, wallpaper, fonts, blur, animations, data volume, enabled services, and interaction script. Record any material differences. Keep per-output presentation and compositor cost visible.
2. In Phase 3, run a **QML subset harness** matching the native bar, dock and wallpaper: same visible widgets, fixture data, interactions, wallpaper, effect eligibility, module scope, and output geometry. Verify both render and exercise those functions, with a scenario manifest and representative captures. Retain the complete QML session as a separately labelled reference. Run a whole-shell comparison only when matching feature and provider coverage is available.
3. Alternate implementation order across independent runs, with thermal settling and a fresh process for each repetition. Use at least ten paired steady-state and interaction runs and twenty cold and twenty warm launches per implementation and scenario. Cold launches use a documented controlled cold-cache procedure. Warm launches retain the system caches after a priming launch. Record cache state and avoid global cache drops on the user's session.
4. For steady state, allow at least 60 s for initialization and record a five-minute idle window. Include a quiescent window with no scheduled visible changes for the strict zero-frame gate and a normal idle window with expected clock/service changes. For interaction, run the same fixed input and event sequence at defined offsets: launcher open/type/scroll, dock reveal, panel toggles, notifications and, where supported, visualizer or wallpaper transition. Include matched mixed-refresh, fractional-scale and multiple-output scenarios. Report effect-bearing Ultra scenarios separately.
5. For soak, run an eight-hour repeated event and interaction workload, then a 24-hour release qualification on representative hardware. Sample steady-state memory, caches, threads, FDs, GPU memory, frame outcomes and recovery. Cycle visibility, provider loss/reconnect, image churn and allowed output changes in isolation. After a cooldown, compare the same idle workload to the warmed baseline. Run ASan/UBSan/LSan and TSan as separate correctness jobs. Record faults and sanitizer outcomes separately from release resource and timing results.

### Metrics and tools

The Phase 3 JGT spawn-to-READY probe creates fresh XDG state and cache after the ordinary run. It preserves files mapped by readable same-UID processes, records unreadable PIDs, and applies `POSIX_FADV_DONTNEED` to the remaining eligible files. It records `mincore(2)` resident bytes before and after advice, including residual bytes. The sample is a VERIFIED cold start when the JGT executable has zero resident bytes after advice. Libraries may remain resident. Otherwise the summary reports “fresh-XDG start, page cache not evicted” with a separate timing distribution.

| Metric | Collection |
|---|---|
| CPU memory | Sample `/proc/<pid>/status` and `smaps_rollup` at documented intervals. Record RSS, PSS and USS per process and tree, plus settled idle and scripted interactive peak. Track child membership explicitly and capture short-lived helpers through a dedicated scope or launch accounting. A tree RSS sum can count shared pages more than once. |
| GPU and compositor | Read DRM fdinfo for held FDs, deduplicating by DRM device/client ID where exposed. Report memory totals, residency, and engine deltas with field availability. Run the same workload with a compositor-only control to characterize compositor CPU, PSS, and GPU memory deltas. Record dGPU runtime status and node ownership without polling vendor APIs. |
| CPU and wakeups | Use monotonic wall time and process/tree CPU time from `/proc` or `perf stat` when available. Report `100 × CPU seconds / wall seconds` and counter resolution. Collect threads, FDs and context switches. Measure scheduler/timer wakeups separately using tracepoints when available or report instrumented event-loop wake reasons as a proxy. Collect `perf` and `heaptrack` diagnostics separately when installed. |
| Frame pacing | Timestamp invalidation, layout, CPU render submission and presentation per surface/output. Use disjoint-aware GL timer queries where supported and omit disjoint samples. Report p50/p95/p99, frame count, damage, swaps, discarded feedback and deadline misses. Count misses against the intended per-output, profile-limited cadence, excluding clean intervals. Mark callback timing as a proxy when presentation feedback is absent. |
| Input and startup | Use a repeatable input injector in the isolated test session, correlate monotonic input timestamps to the first presented responding frame, and report end-to-end testing limitations. Measure exec-to-ready and exec-to-first-presentation separately, with the latter as the startup target endpoint. Report cold/warm distributions and classify failures. |
| Energy | Use a calibrated wall meter for whole-system AC energy where available, or battery energy-counter deltas over longer matched discharge windows. Keep brightness, refresh, radio state, load, temperature, and charge/discharge behaviour comparable. Record time, Wh or J, and average W, and run a matched idle control. Optional RAPL readings describe available package domains. Report measurement precision, unavailable sensors, and any workload that changes dGPU state. |
| Durability | Track cache, queue and allocation high-water marks, PSS/USS trend, FD/thread growth, post-churn return, and recovery latencies. Compare the same run with diagnostics instrumentation disabled and enabled to estimate overhead. Verify log rotation and ring bounds directly. |

Report each metric per run, with median, spread (IQR and min–max), sample counts, and a 95% paired confidence interval where supported by the data. Use per-run quantiles and identify pooled frame counts separately so a long run cannot silently dominate. Collect at least 1,000 comparable presented samples before using a frame p99 as a regression gate. Publish failed runs and predefined exclusions with reasons. Treat insufficient precision or repeatability as inconclusive.

### Regression gates and report

Apply thresholds to matched release runs of the same profile and scenario. These proposed change thresholds complement the aspirational budgets.

| Gate | Proposed threshold |
|---|---|
| Idle and GPU behaviour | Any unexpected idle animation frame, swap or buffer commit in the quiescent window, or any shell-caused dGPU wake. |
| Memory | Idle or interactive PSS/USS increases by both >10% and >5 MiB against the accepted baseline. Independently enforce cache, queue and diagnostics limits. Report raw RSS changes with the floor delta. |
| CPU and wakeups | Idle CPU exceeds 0.1% of one logical CPU in the controlled window. Flag >10% CPU or wakeup regression when the change exceeds counter resolution and the measured noise. |
| Timing | Flag >10% slowdown in median cold startup or p95 frame/input latency, or an increase of >1 percentage point in missed deadlines. Report p99 and the 500 ms cold goal independently. |
| Energy and growth | Flag >10% energy increase in matched conditions with instrument resolution and repeatability sufficient to distinguish it. Fail reproducible unbounded growth or leaked FDs/threads after equivalent churn cycles. |

Re-run noisy or threshold-crossing comparisons and require a reproducible difference before attributing a regression. The Phase 3 gate requires a meaningful demonstrated benefit under equivalent workloads or explicit user acceptance of the tradeoff before full migration.

Use this record for each benchmark:

```text
Scenario, implementation, commit, preset, profile, manifest and deviations
Host, kernel, compositor, driver, GPU/device, output modes and power/thermal state
Provider ownership, fixtures, run order, repetitions, warmup and sampling windows
Metric, unit, per-run values, median, spread, sample count and paired interval
Per-process/tree, compositor control, per-output presentation and instrumentation cost
Baseline, absolute and relative delta, applicable goal or gate, pass/fail/inconclusive
Commands, raw artifact paths, measurement limits, excluded runs and reasons
```
