# Prototype performance benchmark

Run from the repository root on Linux. Use Python 3, foot, niri and Quickshell
0.2.1 for the matched comparison. Start the driver from a Wayland session with
`XDG_RUNTIME_DIR` and `WAYLAND_DISPLAY` set. Each niri run opens a nested window
with a minimal config and its own Wayland and niri sockets. Keep that window
visible and match the host output, scale, refresh, thermal state and background
load across runs.

```sh
cmake --preset release
cmake --build --preset release
python3 benchmarks/bench.py --target jgt --compositor nested-niri --egl-vendor system --out build/bench/niri-jgt
python3 benchmarks/bench.py --target qml --compositor nested-niri --egl-vendor system --out build/bench/niri-qml
```

The two held foot windows use distinct benchmark app IDs and separate
workspaces. Both shells show the solid wallpaper, workspace pills, focused
app ID, minute clock, running-app dock and clock calendar. Each interaction
run alternates focus between the two workspaces 20 times, scheduled 250 ms apart.
Calendar and dock clicks are available for manual parity checks.

Use `--egl-vendor mesa` with fresh output directories to repeat the comparison
on a Mesa-served graphics device. It sets the Mesa GLVND manifest in the
measured shell's environment. Every run creates private XDG paths and keeps
desktop D-Bus, PipeWire and PulseAudio endpoints outside the fixture.

Use sway 1.12 for a headless check with a 1280×720 pixman compositor and
llvmpipe clients. The shells exercise their fallback UI while the foot and
workspace fixture runs through sway IPC.

```sh
python3 benchmarks/bench.py --target jgt --compositor headless-sway --egl-vendor mesa --runs 1 --warmup 1 --idle 10 --out build/bench/sway-jgt
python3 benchmarks/bench.py --target qml --compositor headless-sway --egl-vendor mesa --runs 1 --warmup 1 --idle 10 --out build/bench/sway-qml
```

## Outputs and interpretation

- Each invocation writes numbered raw JSON files, `summary.json` and
  `summary.md` under a fresh `--out` directory. Failed or interrupted runs retain
  their status and available data. Summary medians, minima and maxima use
  successful runs and report sample counts.
- Startup is measured from spawn to the native `READY=1` notification or the
  QML bar's first frame-swap marker. Warmup starts after readiness. Defaults
  are five runs, 10 seconds of warmup and 60 seconds of idle sampling. System
  caches remain in their current state. The default executable is
  `build/release/apps/shell/jgt-shell`. Use `--jgt-binary` to select another build.
- The post-warmup snapshot records main-process, per-process and tree memory,
  threads and FDs. Tree RSS sums process RSS and can count shared pages more
  than once. PSS apportions them and USS sums private clean and dirty pages.
  The original idle RSS budgets remain 45 MiB for Lite and 60 MiB for
  Balanced. Idle CPU has a 0.1% single-logical-CPU budget. OPEN-5 tracks
  which PSS or USS goals will gate Phase 3.
- During idle the script samples tree RSS every five seconds and at both
  endpoints. The growth estimate is an ordinary least-squares slope. CPU
  ticks, thread context switches and DRM render time are differenced over
  adjacent samples for identities present at both boundaries. This sampling
  can miss short-lived processes, threads and DRM clients. Context switches
  are a wakeup proxy. DRM counters use device/client deduplication where
  available. NVIDIA PCI runtime-active time is a device-wide counter in
  milliseconds, so background activity can contribute. Unavailable counters
  are null. The switch records include elapsed offsets and target CPU
  milliseconds so the actual schedule and procfs tick resolution are visible.
- Native exit JSON includes `frame_cpu_us` and `presented_interval_us`.
  CPU time covers render-thread work from `beginFrame` through swap.
  Presentation intervals use consecutive observed timestamps on each EGL
  surface and can include idle gaps. Percentiles use the most recent 8,192
  samples per metric and CPU max covers the run. The presentation object is
  null when the protocol global is absent. `frames_rendered` includes the
  wallpaper commit. `frames_skipped_idle` counts configured EGL views found
  clean during a scheduled pass. It generates no additional render passes.

For longer runs and release evidence, use the procedure in
[PERFORMANCE.md](../PERFORMANCE.md). Run each target in alternating order with
separate output directories, and record the renderer, output geometry and
fixture conditions alongside the results.
