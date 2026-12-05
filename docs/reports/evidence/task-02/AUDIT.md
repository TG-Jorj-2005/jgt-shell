# Task 2 final audit: implementation and benchmark methodology

Date 2026-12-05.

Codex audited the implementation and benchmark method independently, read-only, at `d2c5c44`. See [AUDIT-PART-2A.md](AUDIT-PART-2A.md). The High findings were fixed in `6a2127d`. The benchmark matrix was then rerun from a fresh Release build of `6a2127d`. Later commits change only documentation and evidence. This file states the verdict, the verified build, graphics and memory facts, and the remaining decisions.

## Recommendation

**CONDITIONAL GO for Task 3, scoped to closing Phase 2 and preparing the Phase 3 gate.**
**NO-GO for Phase 3 exit, Phase 4 services, feature parity or any migration of the running shell.**

Task 3 can start once the user authorizes it and records decisions on these points:

1. **OPEN-5:** which memory metric gates Phase 3. See [§5.1](#51-open-5-the-gating-memory-metric).
2. **ADR-0006:** librsvg stays the interim SVG backend. See [§5.2](#52-adr-0006-images-and-svg).
3. **ADR-0020:** the condition that would reopen a Lite CPU raster backend. See [§5.3](#53-adr-0020-the-cpu-raster-backend).
4. **The GLVND test-harness exception in ADR-0016:** accept it, or ask for another approach. See [§2](#2-gpu-and-graphics-stack-identity).

Phase 3 itself cannot start yet. The roadmap requires Phase 2 to pass first, and the blockers in [§7](#7-remaining-blockers) are open.

Key facts behind the verdict:

- **Build provenance is now verified.** One fresh Release build of `6a2127d` produced the executable for all 20 runs.
- **Every variant rendered on the Intel iGPU (i915, Mesa 26.2.8).** No run opened an NVIDIA device.
- **The RSS budgets cannot be met by any GLES client on this driver stack.** The shell's own allocations are about 1 MiB.
- **Under the default vendor order, the native subset's PSS is 54.8–57.0% of the QML subset's.** That misses the proposed ≤ 50%. Pinned to Mesa it is 37.7–46.8%.
- **Absolute PSS and USS move by about 30 MiB with the host's page-cache state.** The relative result does not.

## 1. Build and executable provenance

- **Masked failure, historical.** The `574741d` archive was built through a pipeline that piped the build into `grep` and `head`. Its exit status did not prove that compilation succeeded, and no binary revision or hash was recorded. It stays only as historical evidence. Its numbers are not used for any decision.
- **Current pipeline.** `benchmarks/run_all.sh` does the following:
  - configures with `cmake --fresh --preset release` and builds with `--clean-first`;
  - stops on any configure or build error;
  - refuses a dirty checkout unless `--allow-dirty` is given, and records both the opt-in and the actual state;
  - checks that the revision embedded in the binary equals `HEAD`;
  - records the SHA-256 of `jgt-shell` and of Quickshell, and re-checks the checkout, both hashes and the inode of the running target before every run.
- **Final matrix.** Git HEAD `6a2127dd2364a1143b9af5d36e079accd4a74f13`, a clean tree, a Release build, JGT SHA-256 `f8724662adf0cbc872dd486a1efe404056ad79f98b28844a8d058253fcc1197f` and Quickshell SHA-256 `f73998c2…`. All 20 runs are valid and none were rejected, and every run records the same revision and hash. The output is in [bench-final/](bench-final/summary.md). An earlier attempt at the same revision stopped in its second run, when the orchestrating session ended. It is not used.
- **Build quality at the final revision.**

  | Build | Result |
  |---|---|
  | Release (`run_all.sh`) | Built. GCC reported 14 `-Wmaybe-uninitialized` warnings, all in three unit-test translation units (`os/worker_pool.cpp`, `engine/images.cpp` and `niri/adapter.cpp`), inside libstdc++ `std::move_only_function` moves at `-O2`. Product code has 0. |
  | GCC 16 debug | 0 warnings, 110/110 tests |
  | Clang 23 debug | 0 warnings, 110/110 tests |
  | ASan/UBSan, with leak detection and the shell E2E variant | 107/107 |
  | TSan, with one documented exclusion | 105/105 |

  Under both sanitizers, the LunaSVG branch of one SVG test is skipped, because those builds compile only librsvg.
- **Remaining gaps.**
  - Library versions are identified only through the GL version string (Mesa 26.2.8) and the Quickshell hash.
  - The thermal state and page cache are not controlled.
  - Variants always run in the order JGT system, JGT Mesa, QML system, QML Mesa.

## 2. GPU and graphics-stack identity

Final matrix at `6a2127d`. The `d2c5c44` matrix shows the same identity in every column.

| Variant | EGL vendor (reported) | GL renderer | GL version | DRM driver of open render FDs | NVIDIA vendor libraries mapped | NVIDIA device FDs | Render node | dGPU runtime-active (ms, max) |
|---|---|---|---|---|---|---:|---|---:|
| JGT, system order | Mesa Project | Mesa Intel(R) Graphics (RPL-S) | OpenGL ES 3.2 Mesa 26.2.8 | i915 | 9 | 0 | boot_vga (boot_vga) | 0 |
| JGT, Mesa pinned | Mesa Project | Mesa Intel(R) Graphics (RPL-S) | OpenGL ES 3.2 Mesa 26.2.8 | i915 | 0 | 0 | boot_vga (boot_vga) | 0 |
| QML, system order | not reported | Mesa Intel(R) Graphics (RPL-S) | 4.6 (Compatibility Profile) Mesa 26.2.8 | i915 | 9 | 0 | boot_vga (boot_vga) | 24558 |
| QML, Mesa pinned | not reported | Mesa Intel(R) Graphics (RPL-S) | 4.6 (Compatibility Profile) Mesa 26.2.8 | i915 | 0 | 0 | boot_vga (boot_vga) | 0 |

- **GPU.** Every run of every variant rendered on the Intel boot-VGA GPU, through the i915 driver and Mesa 26.2.8. The open render FDs are i915 only. No run opened an NVIDIA device FD.
- **Render node.** The harness selects the boot-VGA render node. Since `6a2127d` it refuses to fall back to the first node, which can be discrete, unless `--render-node` is given.
- **What the system variant actually does.** In the `system` variant, GLVND loads the NVIDIA EGL vendor stack into both targets:
  - `libEGL_nvidia`, `libnvidia-eglcore`, `libnvidia-glsi` and `libnvidia-gpucomp`;
  - the egl-wayland, gbm, xcb and xlib platform libraries.

  The selected EGL vendor is still Mesa. That is the vendor JGT reports, and the GL renderer string confirms it for both targets.
- **Why QML's EGL vendor is "not reported".** Quickshell and Qt print GL strings under `QSG_INFO`, but not the EGL vendor string. For QML, identity therefore rests on three things: the GL renderer string, the mapped vendor libraries, and the DRM driver of the open FDs. All three agree with the native target.
- **dGPU activity.** The dGPU counter is the device-wide runtime-PM `runtime_active_time`. It cannot attribute activity to a process.
  - All 20 JGT runs across the two verified matrices recorded 0 ms. In the final matrix, one QML system-order run (run 3) recorded 24.6 s. The kernel logged a dGPU resume at 14:10:32, 27 s after the user unlocked the session at 14:10:05. The QML target ran with no NVIDIA device FD.
  - In the `d2c5c44` matrix, one QML Mesa run recorded 24.6 s of dGPU activity. That target had no NVIDIA library mapped and no NVIDIA FD open, so the activity came from elsewhere on the host.
  - Recommendation: the harness should mark such runs as contaminated, rather than include them silently.
- **GLVND variable in child environments.**
  - The harness sets `__EGL_VENDOR_LIBRARY_FILENAMES` in two places only, both inside its private runtime:
    - for the private compositor, which stays on Mesa so the dGPU stays suspended;
    - for the measured target, but only in the labelled `mesa` variant.
  - The tests in `tests/integration/` already set it on the process under test for llvmpipe fixtures.
  - Product code complies with AGENTS.md. The shell spawns nothing, `jgtctl` strips the variable before spawning, and `jgt-gpu-probe` unsets it before its first EGL call.
  - ADR-0016 now documents this as a test-harness exception pending the owner's acceptance. AGENTS.md is unchanged.

## 3. Memory attribution: why the RSS budgets are missed

Main-process medians over five valid runs per variant. In these runs the process tree equals the main process.

| Metric | [JGT, system order](bench-final/jgt-system/summary.md) | [JGT, Mesa pinned](bench-final/jgt-mesa/summary.md) | [QML, system order](bench-final/qml-system/summary.md) | [QML, Mesa pinned](bench-final/qml-mesa/summary.md) |
|---|---:|---:|---:|---:|
| RSS (MiB) | 118.9 (118.8–119.1) | 78.8 (78.6–79.0) | 192.9 (192.7–193.2) | 152.2 (152.1–152.5) |
| PSS (MiB) | 43.9 (43.9–44.0) | 30.4 (30.3–30.7) | 80.2 (80.0–80.4) | 65.0 (64.9–65.1) |
| USS (MiB) | 29.8 (29.8–29.8) | 22.9 (22.9–23.2) | 51.7 (51.6–52.0) | 45.0 (44.9–45.1) |
| Anonymous PSS (MiB) | 27.8 (27.8–27.9) | 21.0 (21.0–21.2) | 50.8 (50.7–51.0) | 43.5 (43.5–43.6) |
| File-backed PSS (MiB) | 16.1 (16.0–16.1) | 9.4 (9.3–9.4) | 29.1 (29.0–29.2) | 21.2 (21.0–21.2) |
| Threads | 7 (7–7) | 7 (7–8) | 23 (23–24) | 23 (23–23) |
| FDs | 18 (18–18) | 18 (18–18) | 35 (35–35) | 35 (35–35) |
| Startup (ms) | 97.6 (95.9–105.7) | 86.2 (78.1–97.0) | 215.3 (204.2–239.7) | 191.3 (182.5–213.0) |
| Idle CPU (% of one CPU) | 0.000 (0.000–0.017) | 0.000 (0.000–0.017) | 0.017 (0.000–0.033) | 0.000 (0.000–0.017) |
| Idle context switches/s | 0.033 (0.033–0.033) | 0.033 (0.033–0.250) | 0.533 (0.433–0.633) | 0.583 (0.567–0.667) |
| Idle RSS growth (KiB/min) | 0.0 (0.0–0.0) | 0.0 (0.0–0.0) | -144.5 (-865.8–55.1) | -216.8 (-243.7–-200.2) |
| CPU per workspace switch (ms) | 2.50 (2.00–2.50) | 2.00 (2.00–2.50) | 5.50 (5.00–6.50) | 6.00 (5.50–6.00) |
| Native frame CPU p50 (µs) | 490 (453–503) | 468 (370–491) | — | — |
| Native frame CPU p95 (µs) | 1867 (1583–2130) | 1693 (1680–4058) | — | — |
| Idle dGPU runtime-active (ms) | 0 (0–0) | 0 (0–0) | 0 (0–24558) | 0 (0–0) |

JGT/QML median ratios at `6a2127d`:

- System order: PSS 54.8%, USS 57.7%, RSS 61.6%.
- Mesa pinned: PSS 46.8%, USS 50.9%, RSS 51.8%.

At `d2c5c44` the PSS ratios were 57.0% and 37.7%.

Mappings by category. The categories come from filename heuristics on `smaps`; see `benchmarks/attribution.py`.

| Category (MiB, median) | JGT, system order RSS / PSS / private | JGT, Mesa pinned RSS / PSS / private | QML, system order RSS / PSS / private | QML, Mesa pinned RSS / PSS / private |
|---|---:|---:|---:|---:|
| gl_egl | 77.0 / 20.3 / 8.0 | 39.1 / 8.9 / 3.2 | 77.2 / 20.3 / 7.9 | 39.3 / 8.1 / 3.1 |
| heap_anon | 18.0 / 18.0 / 18.0 | 15.9 / 15.9 / 15.9 | 37.6 / 37.6 / 37.6 | 35.3 / 35.3 / 35.3 |
| qt | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 | 31.6 / 12.1 / 1.8 | 31.6 / 12.6 / 2.4 |
| text_fonts | 7.3 / 1.0 / 0.2 | 7.3 / 1.0 / 0.2 | 8.7 / 1.1 / 0.2 | 8.7 / 0.6 / 0.2 |
| image_svg | 1.3 / 1.0 / 0.9 | 1.3 / 1.0 / 0.9 | 0.2 / 0.0 / 0.0 | 0.2 / 0.0 / 0.0 |
| wayland_shm | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 |
| drm_gpu_buffers | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 | 0.0 / 0.0 / 0.0 |
| executable | 1.4 / 1.4 / 1.4 | 1.4 / 1.4 / 1.4 | 2.7 / 1.6 / 0.4 | 2.7 / 1.6 / 0.5 |
| c_cpp_runtime | 4.4 / 0.4 / 0.1 | 4.3 / 0.3 / 0.1 | 4.5 / 0.4 / 0.1 | 4.4 / 0.3 / 0.1 |
| glib | 2.0 / 0.1 / 0.1 | 2.1 / 0.1 / 0.1 | 3.3 / 0.2 / 0.1 | 3.3 / 0.2 / 0.1 |
| stacks | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 |
| other | 7.5 / 1.6 / 1.1 | 7.3 / 1.5 / 1.1 | 27.0 / 6.6 / 3.5 | 26.9 / 6.1 / 3.3 |

### 3.1 Where the native shell's memory goes

| Component | Evidence | Size (system order / Mesa pinned) | Owner and reducibility |
|---|---|---|---|
| NVIDIA EGL vendor libraries, loaded and never used | smaps, `mapped_gl_libraries`, 0 NVIDIA FDs | About 35 MiB RSS under system order, all of it private in the aged session at `d2c5c44` (35.4 MiB) and 4.4 MiB private in the fresh session at `6a2127d`. 0 when pinned. | GLVND vendor enumeration (ADR-0016). Removed only by the guarded `graphics.eglVendor = mesa` opt-in, or by a system-level vendor order. |
| Mesa GL stack (`libgallium`, `libLLVM`, `libEGL_mesa`, `libdrm*`, `libgbm`) | smaps `gl_egl`, Mesa variant | 39.1 MiB RSS, 8.9 MiB PSS, 3.2 MiB private (Mesa variant, `6a2127d`) | Shared with the compositor and other Mesa clients. RSS counts it in full in every process. Not reducible from JGT. |
| Heap allocated by Mesa iris/gallium | Valgrind Massif on the identical release binary (system order, 60 s idle) | about 10.9 MiB of 14.0 MiB live heap: 6.8 MiB from compiling and linking the single GLSL program, 1.8 MiB from context creation, 2.3 MiB on driver threads | Fixed driver cost, mostly compiler state. Could be investigated with program-binary caching. Not a JGT leak. |
| Heap allocated by JGT code | Massif | about 0.85 MiB, of which the diagnostics ring is 0.52 MiB | Bounded and already small. |
| Heap from fontconfig and other libraries | Massif | about 0.5 MiB from fontconfig. NVIDIA EGL adds 0.8 MiB in the system variant. | |
| glibc arena slack | `mallinfo2` `fordblks` | 12.1 MiB in use and 2.9 MiB free under system order (11.1 MiB and 2.9 MiB pinned) | Allocator retention. The glibc tunables trade it against RSS oscillation; see the hotplug probe. |
| Font files and text libraries | smaps `text_fonts` | 7.4 MiB RSS, 0.9 MiB PSS, 0.2 MiB private | Shared page cache. |
| Glyph atlas, a GPU texture | native ledger | 256 KiB (R8) | Bounded by profile. |
| Image and SVG libraries | smaps `image_svg` | 1.3 MiB RSS, 0.9 MiB PSS, 0.8 MiB private. No SVG was rendered, and the texture cache held 0 bytes. | librsvg and codecs, mostly relocation and data pages. |
| Wallpaper shm | native ledger | 4 bytes, all charged to the ledger (`image_ledger_used_bytes` = 4) | The fixture uses a 1×1 viewporter fill. A real 1080p image costs about 7.9 MiB per output until A-1 is resolved. |
| Window buffers and framebuffers | native estimate, DRM fdinfo | Bar and dock estimated at 1.2 MiB. i915 resident 34.0 MiB for JGT against 41.4–41.9 MiB for QML. | GPU buffer objects in system RAM, which the kernel does not itemize. They are outside RSS and PSS, so report them as a separate GPU line, as ADR-0013 requires. |

### 3.2 Conclusions

- **The RSS budgets cannot be met by any GLES client on this stack, whatever JGT does.**
  - Pinned to Mesa, the shared Mesa libraries alone are about 39 MiB RSS, and Mesa's own heap adds about 11 MiB more. That is already above Lite's 45 MiB before JGT allocates anything. The Task 1 floor for the same configuration was 60.2–60.6 MiB.
  - Under the default vendor order, roughly 38–40 MiB of unused NVIDIA libraries come on top.
  - The miss is therefore a property of the metric and the driver stack. It is not a defect of the implementation.
- **PSS and USS of file-backed pages depend on the host, and two verified matrices show it.**

  | JGT, system order (main process, median MiB) | RSS | PSS | USS | Host state |
  |---|---:|---:|---:|---|
  | `574741d` (unverified build) | 116.9 | 49.1 | 29.3 | Not recorded |
  | `d2c5c44` (verified) | 118.8 | 72.6 | 63.3 | Session 16 h old. Host processes held 0–2.9 MiB of `libnvidia-gpucomp`. |
  | `6a2127d` (verified, final) | 118.9 | 43.9 | 29.8 | Session restarted 10 min before the matrix (niri exit at 13:56). niri, Quickshell, VS Code and Xwayland each held 29.5 MiB of `libnvidia-gpucomp`, shared. |

  - Under the system order, the target loads the NVIDIA vendor libraries but never uses them. `libnvidia-gpucomp` alone is about 29 MiB of the pages it touches.
  - In a session that has aged, the kernel has reclaimed those initialization-only pages from the host processes. The target faults them in alone, so they count as private: PSS and USS rise by about 30 MiB.
  - In a fresh session the host processes still map the same pages. The target's share is then divided, and the pages drop out of USS.
  - RSS stays flat, and anonymous PSS stays flat: JGT 27.9 → 27.8 MiB, QML 50.8 → 50.8 MiB. JGT pinned moved only from 32.9 to 30.4 MiB PSS.
  - QML moved too, by about 22 MiB of PSS in both variants (87.3 → 65.0 MiB pinned). Its Qt libraries are shared with the user's live Quickshell, which had just restarted: QML's `qt` private memory fell from 17.6 to 1.8 MiB.
  - The swings therefore come from shared library pages, not from either shell's own allocations. The ratio between the shells is host-sensitive as well.
  - Any absolute PSS or USS gate must control or separate this effect. See [§5.1](#51-open-5-the-gating-memory-metric).
- **The native shell's own share is small.**
  - Anonymous memory is 27.8 MiB of anonymous PSS under system order and 21.0 MiB pinned. The anonymous heap is 18.0 and 15.9 MiB of that, about 11 MiB of it allocated by Mesa according to Massif. Of that, JGT allocates about 0.85 MiB itself.
  - Compared with QML, the largest gaps are Qt (about 24 MiB PSS), the QML heap (about 35–38 MiB anonymous) and `other` (about 11 MiB PSS).

## 4. Benchmark methodology review

This section merges Codex's part 2A methodology findings with Claude's verification.

| Topic | Status |
|---|---|
| Matched conditions | Matched inside each pair: private headless Sway 1.12 with GLES2 on the boot-VGA node, one 1920×1080 output at scale 1, fresh XDG paths, the same fake niri state and 20 workspace switches 250 ms apart, 10 s warmup and 60 s idle. The rendering and text stacks differ by design. |
| Fixture realism | No real niri, so the Tier 2 gap remains. The wallpaper is a solid 1×1 viewporter fill, so wallpaper memory and A-1 are not exercised. The compositor's memory is not counted. |
| Repeatability | Five valid runs per variant, reported as median and range. The 20 switches inside a run are not independent samples. The order is fixed, and thermal state and caches are uncontrolled. |
| Startup | Native uses `READY=1` after bar and wallpaper submission. QML uses its bar's first `frameSwapped`. These are not the same milestone. Cold start is not measured. |
| CPU and wakeups | One tick is about 0.017 percentage points of one CPU over 60 s. Context switches stand in for wakeups. |
| Frame timing | Only native render-thread CPU is instrumented. No settled-window frame-counter trace exists for the strict zero-idle-frames criterion. |
| Memory | Main-process and tree snapshots after warmup, with category and top-25 mapping attribution, DRM fdinfo per driver and the native ledger. Host-state sensitivity is described in [§3.2](#32-conclusions). |
| GPU | Graphics identity is recorded per run. The device-wide dGPU counter cannot attribute activity to a process. Since `6a2127d` there is no first-node fallback. |
| Provenance | Verified. See [§1](#1-build-and-executable-provenance). |

## 5. Decisions

### 5.1 OPEN-5, the gating memory metric

| Option | Advantages | Disadvantages | Evidence |
|---|---|---|---|
| A. RSS, as the spec states | It is the spec's metric, simple and comparable with old reports. | Shared driver pages are counted in full in every process. No GLES path can meet Lite or Balanced here: the floor is about 60 MiB pinned and about 100 MiB under the default order. It forces ADR-0020. | Final medians: JGT 118.9 and 78.8 MiB, QML 192.9 and 152.2 MiB. Every run of every variant misses Lite (45) and Balanced (60). |
| B. PSS and USS, with RSS always reported (ADR-0013) | Shared pages are apportioned, and private cost isolates the shell. It supports the roadmap's relative criterion, native PSS ≤ 50% of QML PSS. | PSS and USS of file-backed pages move with host state, by about 30 MiB here. Whether the system-order variant passes an absolute target depends on the session: at `d2c5c44` it missed the proposed Lite PSS of 45 MiB and USS of 30 MiB, and at `6a2127d` it met both, with 43.9 and 29.8 MiB. | The relative criterion fails under system order in both verified matrices (57.0% and 54.8%) and passes pinned (37.7% and 46.8%). The QML side is also host-sensitive, because it shares Qt pages with the live Quickshell. |
| C. B plus a split of USS: anonymous and dirty (gating) against file-backed clean (reported), with DRM resident reported, and shell plus niri measured together for the wallpaper | Robust to page-cache history. Catches buffers that move to the compositor. Keeps GPU memory visible. | More fixture work: a niri baseline and a paired run order. The thresholds need agreement. | Anonymous PSS JGT 27.8 against QML 50.8 MiB under system order (54.7%), and 21.0 against 43.5 MiB pinned (48.3%). The values were stable across the two matrices: JGT 27.9 → 27.8 and QML 50.8 → 50.8. DRM resident 34.0 against 41.4–41.9 MiB. |

**Recommendation: option C.**

- Gate on these two criteria:
  - native PSS ≤ 50% of the QML subset's PSS, measured in the same session with the variant order alternated;
  - an absolute Lite target on anonymous and dirty private memory.
- Report RSS against the spec budgets, with misses shown.
- Report file-backed private pages, DRM resident memory and the combined shell-plus-niri delta separately.
- If the user prefers option B unchanged, require a fresh-boot or controlled page-cache procedure before any absolute comparison.
- Option C makes the measurement stable. It does not change the outcome: the anonymous-memory ratio is 54.7% under system order and 48.3% pinned. Under any of the three options, the native subset reaches the relative criterion only with the guarded Mesa opt-in, [§5.3](#53-adr-0020-the-cpu-raster-backend) option B.

### 5.2 ADR-0006, images and SVG

| Option | Advantages | Disadvantages | Evidence |
|---|---|---|---|
| A. Keep librsvg (current default) | Distro-packaged on Fedora and Arch. Memory-safe Rust parser. Its cairo, Pango and GLib dependencies are already loaded by the text stack. It is the ADR's choice on a tie. | Slower per icon and a larger isolated PSS delta. | In the shell at idle, the `image_svg` category is 0.9 MiB PSS and 0.8 MiB private, and Massif shows no librsvg heap. |
| B. Switch to LunaSVG with PlutoVG | Less memory and about 2.7× faster on the spike corpus. | Not in Arch's official repositories, so it would need vendoring and pinning. Fidelity has not been checked against a reference. Cancellation was slower in the spike. | Debug spike, three paired runs: PSS delta 706 KiB against librsvg's 3,031 KiB; mean time 67.5 µs against 180.3 µs per icon. Both child processes linked both libraries. |
| C. Keep both behind `SvgRasterizer`, with LunaSVG as a build option (current code) | The decision can be deferred without lock-in. | Two dependency surfaces to test. | `JGT_SVG_LUNA` is off by default. |
| D. Pre-rasterize shipped icons and decode only untrusted SVG at runtime | Removes runtime SVG cost for bundled assets. | Does not help third-party icons such as tray items and notifications. | Not measured. |

**Recommendation: A, with C kept as it is.** Do not change the dependency on the strength of the isolated microbenchmark. That respects the user's instruction and ADR-0006's tie rule.

Revisit only if an in-shell measurement shows a material difference. It needs three parts:

- peak PSS and cancellation through the real worker path, under a mixed import workload;
- fidelity against an independent reference corpus;
- the Arch vendoring cost.

### 5.3 ADR-0020, the CPU raster backend

| Option | Advantages | Disadvantages | Evidence |
|---|---|---|---|
| A. GLES only (current) | One backend and the full effect set. Matches the spec's "OpenGL ES first". | Misses the RSS budgets on this stack in every configuration. | [§3.2](#32-conclusions) |
| B. GLES plus the guarded `graphics.eglVendor = mesa` (ADR-0016) | Removes about 40 MiB of RSS on hybrid systems with no second backend. In this fixture the pinned native shell meets the proposed Lite PSS of 45 MiB and USS of 30 MiB. | Needs the compositor main-device check (dmabuf feedback) before EGL loads, refusal on the `nvidia` driver, and tests with outputs on both GPUs. | JGT pinned: PSS 32.9 and 30.4 MiB, USS 23.6 and 22.9 MiB, RSS 78.6 and 78.8 MiB in the two verified matrices. The PSS ratio against QML is 37.7% and 46.8%. |
| C. A Lite-only CPU raster backend (cairo and pixman into `wl_shm`) | The only measured path under Lite RSS: the Task 1 floor is 29.7–30.0 MiB. | A second renderer and pixel-parity tests. Compositor uploads, and more CPU for animation. It has only been measured without a surface, not as a full subset. | Task 1 `render-path-floor.txt` |
| D. Lazy EGL initialization | None for idle. | Libraries stay mapped after first use. | Rejected in the ADR. |

**Recommendation: keep C deferred.** Make B the primary memory lever and implement it during Phase 3 preparation. Reopen C only if the user keeps RSS as the gate (OPEN-5 option A), or if the gating Lite target is still missed with B in place.

## 6. Implementation findings: status

| Finding (part 2A) | Severity | Status |
|---|---|---|
| Wallpaper shm outside the aggregate ledger | High | **Fixed** in `6a2127d`. The reservation lasts the buffer's lifetime, and a budget failure falls back to a solid fill with `RES_002`. Stats report `wallpaper_shm_bytes` and `image_ledger_used_bytes`. The smoke and hotplug E2E checks assert the charge and its release; a mutation check confirmed they fail without it. |
| Invalid-config archival is unbounded and repeats on every launch | High | **Fixed** in `6a2127d`. Copies are capped at 4 MiB with a `-truncated` name, an unchanged file is not archived again, and only the newest 8 are kept (ADR-0007). Unit tests cover all three. |
| Benchmark falls back to the first DRM node | Medium | **Fixed** in `6a2127d`. The harness refuses, unless `--render-node` is given. |
| GLVND variable in the benchmark's child environments | Medium | **Documented** as a test-harness exception (ADR-0016). Awaits the owner's acceptance. |
| GCC `-Wshadow` warnings in seat and surface constructors | Low | **Fixed** in `6a2127d`. |
| Nested GLES clips can paint pixels that reject input | Medium | Open. Blocks Phase 2. |
| GPU failure recovered only by process exit; shader diagnostic callback not wired | Medium | Open (Phase 8 gate). |
| `markLastKnownGood` has no production caller; `bar.position` and log verbosity are ignored | Medium | Open. |
| Driver strings are logged without home-path redaction | Medium | Open. Fix before any run on a real session. |
| niri output metadata can stay stale after a failed `Outputs` request or a mode or scale change | Medium | Open. Blocks the Tier 2 run. |
| Worker deadlines bound delivery, but native calls can outlive them | Medium | Open. |
| Wall-clock steps, removed optional globals, bar and dock keyboard mode | Low | Open. |

## 7. Remaining blockers

**Before Phase 3 entry**, the roadmap's gate:

1. **The relative criterion is not met under the default vendor order.** Native PSS is 57.0% and 54.8% of the QML subset in the two verified matrices, against the proposed ≤ 50%. Pinned to Mesa it is met, at 37.7% and 46.8%. The anonymous-memory ratio is 54.7% under system order and 48.3% pinned. Phase 3 therefore needs both the guarded Mesa opt-in (ADR-0016) and an agreed metric. Otherwise the gate stays inconclusive.
2. **Phase 2 acceptance.** It needs all of the following:
   - fix the nested-clip defect;
   - layout, pointer, focus and keyboard checks at fractional scale and on multiple outputs;
   - the Unicode corpus: Latin, Romanian diacritics, CJK, Arabic RTL and emoji ZWJ;
   - golden images for the full-repaint path, with `damage_buffer` regions;
   - the recorded SVG decision.
3. **OPEN-5 and the fixture definition.** Decide the metric and its thresholds, how host page-cache state is controlled, the variant order, and a common startup milestone.
4. **Tier 2 real-niri evidence.** It needs an isolated niri instance, the A-1 wallpaper release test with combined shell-plus-niri memory, and the stale-output-metadata fix.
5. **Benchmark contamination guard.** Runs with nonzero device-wide dGPU activity must be invalidated or flagged.
6. **Owner decisions** on the GLVND harness exception and on ADR-0020's trigger.

**Before Phase 3 exit and any migration:**

- the four hard criteria, under the agreed metric;
- a zero-render settled trace with clock updates controlled;
- cold startup under 500 ms;
- zero regressions on the ported checks;
- guarded Mesa selection and buffer-age redraw, decided and validated;
- the Medium robustness findings above, of which redaction comes first.

## 8. Peer usage and validation

- **Codex part 2A.** Read-only audit. 319.8 s, 2,950,851 input tokens (208,195 uncached), 13,630 output tokens, 55 steps.
- **Codex part 2B, step 1.**
  - Write mode. It ended after 133.4 s at the Codex plan's usage limit, which resets at 15:06.
  - Its partial wallpaper-ledger and `-Wshadow` changes were kept. Claude reviewed and completed them, and also wrote the archive bounds, the GPU-node policy, the documentation, all tests and this audit.
  - The usage limit returns no token counts.
- **Claude's validation.**
  - The full test matrix in [§1](#1-build-and-executable-provenance).
  - The mutation check of the ledger assertions.
  - Two Valgrind Massif heap profiles of the release binary, in a private headless Sway on the boot-VGA node, with 0 ms of dGPU activity.
  - The host-residency check of the NVIDIA libraries.
  - The verified benchmark matrix at `6a2127d`.
