# JGT Shell compatibility

**Status:** draft for review. No JGT build exists, so no row below is Verified.

## Minimum requirements and validation

The Phase 0 evidence describes the developer environment. Native acceptance tests must establish the supported minimums.

| Area | Requirement | Evidence and validation |
|---|---|---|
| Compiler and standard library | C++23 with provisional GCC ≥14 or Clang ≥18. | Fedora 45 has GCC 16.2.1 and Clang 23.1.6. Compile the actual targets on both floors with the intended standard libraries. Check `std::expected` for the planned typed `Result<T, Error>` implementation if selected, including move-only and `void` results. Gate additional C++23 facilities on concrete compile tests. C++ modules are excluded from the build. |
| Build tools | CMake ≥3.28 and Ninja. | CMake 4.3.0 and Ninja 1.13.2 are present. Validate 3.28 with the project presets, generation, packaging and CTest. A numeric Ninja floor remains open. |
| Processor | Release target is baseline x86-64, with no `-march=native`. An optional x86-64-v3 build may follow. | The development CPU supports v3, so test release binaries on baseline hardware or a VM with newer ISA features masked. Verify package and dependency ISA assumptions as well. |
| Memory and display | 4 GB system RAM and 720p form the initial Lite performance reference. An eighth-generation Core i3, Ryzen 3 3000 or comparable CPU is the reference class. | These are validation targets. Adequate systems with older CPUs, less RAM or different display sizes can run if their capabilities suffice. |
| ARM64 | Portability target. Keep Linux interfaces portable across architectures and keep x86 intrinsics out of portable paths. | Build and test on AArch64 before claiming support. Verify dependency availability, serialization, alignment, SIMD dispatch and native graphics on physical hardware. |
| Graphics | Wayland EGL 1.5, or EGL 1.4 with `EGL_EXT_platform_wayland`, the usable platform entry points and GLES 3 context creation. GLES 3.0 plus a compatible window config is the rendering baseline. | Probe verified Mesa EGL 1.5 and GLES 3.2 on Intel. Validate a GLES 3.0 context and GLSL ES 3.00 shaders, the EGL 1.4 fallback, surface creation and teardown. Driver version floors are open. Software rendering is never silent: `graphics.softwareRendering` is `notify` (default; runs and reports JGT-GPU-005), `refuse` or `allow`, and a software renderer implies Lite behaviour ([ADR-0004](docs/adr/0004-renderer.md)). |
| Compositor | niri 26.04 is the initial validation floor for the full desktop. | Fedora `26.04-3.fc45` was probed. Arch lists `26.04-1`. Check the IPC `Version` reply, initial snapshots, supported actions and Wayland capabilities. Older versions require their own contract and release validation. Sway provides isolated test surfaces. |

Challenge: Keep the provisional GCC 14 and Clang 18 floors. A compiler version check alone cannot establish C++23 library support, so record the actual compiler and library pair that passes the floor job before declaring either minimum verified.

## Wayland capability requirements

The client binds a version it understands up to the compositor's advertised version. The proposed binding minima below describe the operations being planned. Test them with older globals and omitted optional protocols before publishing them as supported floors.

| Capability | Minimum or fallback planned | niri 26.04 advertised |
|---|---|---|
| Core surfaces and SHM | `wl_compositor` v3 for integer buffer scale and `wl_shm` v1 for SHM surfaces. Use surface damage when buffer-coordinate damage from compositor v4 is unavailable. | Compositor v6, SHM v2 |
| Output discovery | `wl_output` v2 for scale and batched updates. Use v4 names or `zxdg_output_manager_v1` v2 for connector names required by per-output niri integration. Use defaults when a stable connector mapping cannot be established. | Output v4, xdg-output v3 |
| Input | `wl_seat` v1 and libxkbcommon for keyboard mapping. Gate compositor repeat information and newer pointer events by the bound version. | Seat v9 |
| Desktop surfaces | `zwlr_layer_shell_v1` v1 for foundational layers and exclusive zones. v2 enables changing the layer on an existing surface. v5 is needed only for explicit exclusive-edge requests if used. | v5 |
| Toplevels | `xdg_wm_base` v1 when opening Studio or other xdg-shell toplevels. | v7 |
| Scaling | `wp_fractional_scale_manager_v1` v1 with `wp_viewporter` v1 for fractional scaling. Fall back to integer scale. Without viewporter, use a correctly sized SHM buffer for solid wallpapers. | Both v1 |
| GPU feedback and frame timing | `zwp_linux_dmabuf_v1` v4 for default feedback and main-device identification. With older or absent feedback, keep EGL's default selection and report unavailable device verification. `wp_presentation` v1 enables actual presentation timing, with frame callbacks sufficient for pacing. | dmabuf v5, presentation v2 using `CLOCK_MONOTONIC` |
| Activation and input enhancements | `xdg_activation_v1` v1 for token-based activation, `wp_cursor_shape_manager_v1` v1 for standard cursors and `zwp_text_input_manager_v3` v1 for IME integration when implemented. Fall back to ordinary launch, a client cursor and baseline keyboard input respectively. | v1, v2 and v1 |
| Background effects | `ext_background_effect_manager_v1` v1 for compositor blur. Use a readable opaque or translucent fallback. | v1 |
| Clipboard history | `ext_data_control_manager_v1` v1 preferred, with `zwlr_data_control_manager_v1` v2 fallback. History integration is unavailable without a supported data-control path. | v1 and v2 |
| Lock and idle | `ext_session_lock_manager_v1` v1 is mandatory for the future native locker. The migration keeps the existing locker and idle provider. `ext_idle_notifier_v1` and `zwp_idle_inhibit_manager_v1` are optional for features that use them. | Lock v1, idle notifier v2, idle inhibit v1 |
| Future or auxiliary protocols | `ext_foreign_toplevel_list_v1` v1, `ext_workspace_manager_v1` v1, `zwlr_foreign_toplevel_manager_v1` v3, `zwlr_gamma_control_manager_v1` v1, `zwlr_output_manager_v1` v4 and `zwlr_screencopy_manager_v1` v3 were advertised. The primary niri path uses niri IPC for workspace/window models and screenshot actions. Native gamma control is deferred. | Versions listed at left |

`wp_single_pixel_buffer_manager_v1`, `wp_alpha_modifier_v1`, color management, FIFO/commit timing, tearing control, `xdg_toplevel_icon` and wlr output power management were absent from the capture. The baseline uses no request from those protocols. Phase 2 renders by full repaint with precise `damage_buffer` regions. EGL buffer age, partial update and swap with damage are used only behind `render.partialRedraw`, after Phase 3 pixel tests, with full repaint as the fallback. Robustness and other EGL extensions are used only when available.

The niri 26.04 event stream starts with Casts, ConfigLoaded, KeyboardLayouts, Overview, Windows and Workspaces events. The stream has no end-of-snapshot marker and carries no outputs, so the adapter uses a snapshot barrier with a 2 s deadline (JGT-NIRI-005). Wayland supplies output discovery. A separate niri `Outputs` request, sent at connect and on every Wayland output change, supplies compositor-specific details. A temporarily unavailable socket degrades niri-specific features and triggers a time-bounded reconnect (0.5–30 s backoff for at most 10 minutes, then event re-arm) ([ADR-0009](docs/adr/0009-compositor-adapter.md)).

## Linux kernel capabilities

The development snapshot reports Fedora kernel `7.3.6-300.fc45`. It establishes the reference kernel version. The minimum distribution kernel must be validated by exercising these interfaces, including permissions and container policy under the intended unprivileged user.

| Capability | Requirement and acceptance |
|---|---|
| `epoll` | Required for the event loop. Test Wayland prepare/read/cancel, `EAGAIN` write readiness and safe FD removal. |
| `timerfd` | Required for monotonic scheduling and the realtime wall clock with `TFD_TIMER_CANCEL_ON_SET`. Test clock changes and resume. |
| `eventfd` | Required for worker completion and cross-thread wakeups. Test bursts and a full queue. |
| `signalfd` | Required for orderly signal handling and child reaping. Test signal masks, shutdown and helper exits. |
| `memfd_create` | Required for the planned Wayland SHM path. Test allocation, mapping, lifetime and sandbox permission for the call. |
| `inotify` | Required for config/state and desktop-entry watches where implemented. Test atomic replacement, overflow and watch-limit recovery. |
| PSI triggers | Optional `/proc/pressure/memory` wakeup path. Check availability and trigger registration as the actual user, including a window that is a multiple of two seconds for unprivileged triggers. Use `MemAvailable` when PSI or registration is unavailable. |

The full desktop also assumes a user Wayland session and a valid XDG runtime directory. PipeWire, D-Bus service owners, logind and existing session providers determine feature availability. Doctor reports applicable dependencies and remains usable if graphics or desktop services fail.

## Distribution and GPU policy

Fedora 45 and Arch Linux are the first packaging and validation targets. Publish the exact tested builds and package snapshots. Revalidate Arch across rolling toolchain and driver updates. Audit reproducible build inputs and test each distribution's package in its own clean environment. Treat cross-distribution binaries, other distributions and AArch64 as separate evidence scopes.

Intel, AMD, NVIDIA and hybrid configurations are validation targets. Base selection on compositor dmabuf feedback and the EGL device where exposed. On the laptop the default feedback and Mesa EGL both point to Intel `renderD128` (`226:128`). A confirmed discrepancy produces `JGT-GPU-004`. Keep graphics probing bounded and out of the CLI process. There is no forced dGPU activation, CUDA requirement, NVML polling or `nvidia-smi` polling.

The laptop's glvnd order loads the NVIDIA EGL vendor first through `10_nvidia.json`. Mesa still renders on Intel. MEASURED: pinning the vendor to Mesa saves 40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS at the probe's final stage, and the dGPU stayed suspended (`glvnd-pinning-floor.txt`). `graphics.eglVendor = mesa` is a guarded opt-in: allowed only when the main device's driver is Mesa-served, refused with JGT-GPU-006 on `nvidia`, and `__EGL_VENDOR_LIBRARY_FILENAMES` is removed from every child environment. Default-on is decided in Phase 3 after tests with outputs on both GPUs, across runtime power states, and on NVIDIA-only and AMD machines when available ([ADR-0016](docs/adr/0016-gpu-selection.md)).

RTD3 is "Enabled (fine-grained)". The dGPU runtime-suspends while niri holds its device nodes: at 22:23 and 22:29 it was `suspended`, and since boot it had been active 111 s and suspended 3,532 s. It was briefly active at 21:45, cause not determined (`gpu-power-and-processes.txt`). Quickshell used Intel `renderD128` only, and the probes retained no `/dev/nvidia*` FDs. That evidence scopes the current result to the Intel path. Native JGT RTD3 acceptance requires a controlled compositor setup that permits suspend, before/after device FD and runtime-status observations, and checks for external outputs wired to the dGPU.

## Hardware validation matrix

**Verified** means the stated native acceptance suite passed on the recorded configuration. **Partially Verified** means evidence covers only the named subset. **Untested** means no qualifying run exists. **Unsupported** requires a documented capability gap or an explicit support exclusion. Each row also records whether its evidence is physical or simulated; simulated evidence never supports a physical support claim. How hardware beyond the developer laptop is obtained is OPEN-6 (recommended: a 4 GB VM now, other machines stay Untested).

| Target | Current status | Evidence type | Acceptance focus |
|---|---|---|---|
| Intel i3-class, 4 GB, Intel iGPU | Untested | Physical | Lite, idle memory, 720p and responsive input. |
| AMD Ryzen 3-class, 4 GB, AMD iGPU | Untested | Physical | Lite, Mesa graphics and constrained memory. |
| Intel and AMD systems with 8 GB | Untested | Physical | Balanced, interaction and cache pressure. |
| Intel discrete graphics | Untested | Physical | EGL, rendering, presentation and hotplug. |
| AMD discrete graphics | Untested | Physical | Driver, rendering, external outputs and resume. |
| NVIDIA discrete graphics | Untested | Physical | EGL and Wayland integration, frame pacing and external outputs. |
| Intel/NVIDIA hybrid | Untested | Physical | Both render paths, external routing and runtime power. |
| AMD/NVIDIA hybrid | Untested | Physical | Device selection, offload, external routing and runtime power. |
| AMD integrated/discrete hybrid | Untested | Physical | Device selection, power and hotplug. |
| Developer Lenovo LOQ 15IRX10 | Partially Verified | Physical | Intel iGPU path only. Fedora 45 probes confirmed niri 26.04, EGL 1.5, GLES 3.2 and Intel `renderD128`. MUX in hybrid mode: eDP-1 is on Intel; eDP-2 and HDMI-A-3 are NVIDIA connectors. The dGPU runtime-suspends while niri holds its nodes (`gpu-power-and-processes.txt`). Native shell, NVIDIA path and hybrid acceptance are pending. |
| Constrained VM | Untested | Simulated | 4 GB, virtio-gpu or llvmpipe, resource pressure and recovery. |
| Software-rendered CI | Untested | Simulated | Planned headless Sway and llvmpipe native suite. The standalone llvmpipe probe is environment evidence. |

Record the build, distro, kernel, compositor, driver, GPU path, display topology, scales, refresh rates and workload with each result. Simulations establish behavior in their own environments. Physical support claims require physical evidence.

## Compatibility claims

Use **Verified**, **Partially Verified**, **Untested** or **Unsupported** as defined in **Hardware validation matrix** above. Publish the tested shell build, distro, kernel, compiler where relevant, compositor, GPU and driver, rendering device, topology, refresh, scales, suite and limitations. The developer laptop is **Partially Verified** for the Intel iGPU probe path. All other matrix rows are **Untested**. Package availability, protocol advertisements, a software renderer and a context probe each support claims about their own scope.

Evidence comes from `environment-snapshot.txt`, `wayland-globals.txt`, `egl-gles-probe.txt`, the distribution package snapshots `gpu-power-and-processes.txt`, `glvnd-pinning-floor.txt`, and ADRs [0002](docs/adr/0002-toolchain.md), [0004](docs/adr/0004-renderer.md), [0009](docs/adr/0009-compositor-adapter.md), [0014](docs/adr/0014-wallpaper-path.md) and [0016](docs/adr/0016-gpu-selection.md).
