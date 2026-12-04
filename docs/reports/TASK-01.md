# JGT Shell — Task 1 report

**Date** 2026-12-04  
**Status** Task 1 drafts complete (decisions version 2.1, after the red-team review and a final spec check). Awaiting user review. Task 2 awaits authorization.  
**Proposed destination** `~/Projects/jgt-shell/docs/reports/TASK-01.md`

## Scope and authorization

Task 1 covered the existing QML shell, the local Fedora/niri session, a pinned Noctalia reference, and the engineering decisions and gates for an independent native Wayland shell. Phase 0 research wrote an assessment, ADR drafts, probe sources and raw evidence to `~/Documents/jgt-shell-phase0/` before Task 1 introduced the authorized-workspace rule. Nothing was added there afterwards; its fate is OPEN-9. No planning workspace has been authorized, so Task 1 wrote its drafts only to a temporary drafting directory, which a reboot clears. The proposed destination is `~/Projects/jgt-shell`. No repository, worktree or implementation was created.

Deliverables, each a draft for review:

- Root: [MASTER_SPEC.md](../../MASTER_SPEC.md) (the authoritative handoff), [AGENTS.md](../../AGENTS.md), [ARCHITECTURE.md](../../ARCHITECTURE.md), [DESIGN_SYSTEM.md](../../DESIGN_SYSTEM.md), [PERFORMANCE.md](../../PERFORMANCE.md), [SECURITY.md](../../SECURITY.md), [TESTING.md](../../TESTING.md), [ROADMAP.md](../../ROADMAP.md), [FEATURE_PARITY.md](../../FEATURE_PARITY.md), [DEPENDENCIES.md](../../DEPENDENCIES.md), [COMPATIBILITY.md](../../COMPATIBILITY.md), [TROUBLESHOOTING.md](../../TROUBLESHOOTING.md).
- [docs/adr/](../adr/README.md): ADRs 0001–0020 and the index.
- [docs/schemas/CONFIG_SCHEMA.md](../schemas/CONFIG_SCHEMA.md): the configuration and theme schema proposal.
- This report, and the evidence in `docs/reports/evidence/task-01/`.

Where each required Task 1 item lives:

| Required item | Location |
|---|---|
| Environment audit | This report, **Local environment audit**; [COMPATIBILITY.md](../../COMPATIBILITY.md) |
| Noctalia assessment | This report, **Noctalia architecture assessment**; `raw/peer-codex-noctalia-analysis.md` |
| Dependency graph and interface contracts | [ARCHITECTURE.md](../../ARCHITECTURE.md) |
| Dependency and licence assessment | [DEPENDENCIES.md](../../DEPENDENCIES.md); [ADR-0015](../adr/0015-licence.md) |
| Theme and config schema proposals | [CONFIG_SCHEMA.md](../schemas/CONFIG_SCHEMA.md); [DESIGN_SYSTEM.md](../../DESIGN_SYSTEM.md) |
| Threat model | [SECURITY.md](../../SECURITY.md) |
| Benchmark methodology | [PERFORMANCE.md](../../PERFORMANCE.md) |
| Hardware validation matrix | [COMPATIBILITY.md](../../COMPATIBILITY.md) |
| Ordered backlog | [ROADMAP.md](../../ROADMAP.md), work packages |
| Risk register and rollback strategy | This report, **Risk register** and **Rollback by phase** |
| Completed and remaining work | [MASTER_SPEC.md](../../MASTER_SPEC.md), **Status and authorization** |

The work preserved the active QML shell, its dirty worktree, niri configuration, drivers, PAM, packages and services. Task 1 used local read-only inspection, short probes that map no surface, and unauthenticated queries of public GitHub metadata (`public-repo-metadata.txt`). The binding requirements are the original specification and the later restatements, with precedence `source-03.md` → `source-02.md` → `source-01.md` → `source-00.md`.

## Actions and evidence

Evidence names below are relative to `docs/reports/evidence/task-01/`. The Phase 0 files there are byte-identical copies of `~/Documents/jgt-shell-phase0/evidence/` (checked with `cmp`); Task 1 files carry a capture timestamp. `DECISIONS.md` in the same folder is the lead architect's brief, version 2.1. Commands describe the recorded operations or reproduce them where only the command family was retained.

| Action | Commands or method | Evidence |
|---|---|---|
| Establish boot and inspect host, graphics and session | `uptime -s`, `uname -r`, `lscpu`, `lspci -nnk`, read `/etc/os-release`, `/proc` and `/sys`, inspect process device FDs, query `rpm`, `pkg-config`, `busctl --user`, `busctl --system`, `niri msg version`, `niri msg event-stream` and `niri msg --json outputs` | `raw/environment-snapshot.txt`, `raw/niri-outputs.json` |
| Inspect the original QML repository and its archive | `git status`, `git log`, `git remote -v`, `git diff --stat`, `git diff --check`, read archived `RESULT` and `PASS` records, GitHub compare API for `master` during Phase 0 | `raw/peer-codex-qml-audit.md`, original repository `docs/phase4-task6-evidence/`. Git inspection used the existing clone without a fetch. |
| Establish upstream reference provenance | Phase 0 GitHub API queries for Noctalia, niri, Waybar and swaylock, download pinned Noctalia tarball to scratch, record SHA-256 and inspect source. This consultation repeated `sha256sum` and checked the tar root with `tar -tzf`. | `raw/noctalia-16e4fbe.tar.gz.sha256`, `raw/peer-codex-noctalia-analysis.md`, scratch `ext/noctalia.tar.gz` |
| Query Wayland registry and dma-buf feedback | `python3 wl_globals.py` using the raw wire protocol without creating a surface | `probes/wl_globals.py`, `raw/wayland-globals.txt` |
| Probe EGL/GLES on the default vendor path and software renderer | `gcc -O1 -o egl_probe egl_probe.c -lEGL -lGLESv2 -l:libwayland-client.so.0`, then `./egl_probe`. Software pass used `LIBGL_ALWAYS_SOFTWARE=1` with the Mesa-only vendor selection. | `probes/egl_probe.c`, `raw/egl-gles-probe.txt` |
| Measure native process footprint | `gcc -O1 -o mem_floor mem_floor.c -lEGL -lGLESv2 -l:libwayland-client.so.0 -ldl`, then `./mem_floor` for three default runs and a software comparison | `probes/mem_floor.c`, `raw/memory-floor.txt` |
| Sample live QML shell | `bash baseline.sh 4203 60` reads the existing process and child from `/proc`, including memory and DRM fdinfo | `probes/baseline.sh`, `raw/qml-shell-baseline-60s.txt` |
| Inventory package availability | Fedora `rpm` and `dnf --cacheonly`; Arch package JSON API via the Phase 0 probe | `probes/archpkg.py`, `raw/fedora45-dev-packages.txt`, `raw/arch-packages.txt` |
| Measure the effect of pinning the glvnd vendor to Mesa | `mem_floor` rerun with `__EGL_VENDOR_LIBRARY_FILENAMES` set to the Mesa vendor file, 3 runs, dGPU runtime status read before and after | `probes/mem_floor.c`, `raw/glvnd-pinning-floor.txt` |
| Measure CPU-raster and GLES render-path floors with Pango text | `gcc` build of `render_path_floor.c`: cairo/pixman into memfd buffers, or GLES3 pinned to Mesa with the text uploaded as a texture; 3 runs per path; RSS, PSS and USS from `/proc/self/smaps_rollup` | `probes/render_path_floor.c`, `raw/render-path-floor.txt` |
| Check unprivileged PSI triggers and brightness control | Register and close memory-pressure triggers with 1, 2 and 4 s windows; introspect logind `SetBrightness`; read the backlight class in sysfs | `raw/psi-unprivileged-triggers.txt`, `raw/backlight-logind.txt` |
| Collect provenance, read-only | `bash collect_provenance.sh <dir>`: GPU runtime power and device holders, CPU, memory and storage, original-repository inventory with `git --no-optional-locks`, RPM licences, Noctalia size, the swaylock man page (swaylock is never run). Output replaces the home path with `~`. | `probes/collect_provenance.sh`, `raw/gpu-power-and-processes.txt`, `raw/cpu-memory-storage.txt`, `raw/original-repo-inventory.txt`, `raw/rpm-licences.txt`, `raw/noctalia-size.txt`, `raw/swaylock-options.txt` |
| Group the QML shell's memory mappings | `python3 smaps_groups.py` on the shell's `/proc/<pid>/smaps` | `probes/smaps_groups.py`, `raw/qml-shell-mappings.txt` |
| Query public repository metadata | `python3 gh_meta.py`, unauthenticated GitHub API | `probes/gh_meta.py`, `raw/public-repo-metadata.txt` |
| Draft, review and revise | Ten parallel Codex drafting jobs from the lead architect's brief; a red-team review (J0) of all drafts; arbitration into `DECISIONS.md` version 2 (33 items: 29 accepted, 4 partially accepted, 0 rejected, after the v2.1 spec check); revision of every document against version 2.1 | `DECISIONS.md` §7, this report |

The C probes used short-lived surfaceless contexts and mapped nothing on screen. With the default vendor order, glvnd loaded the NVIDIA EGL library while Intel rendered; the probes kept no `/dev/nvidia*` descriptors. During the Phase 0 probes the dGPU was already active. The Task 1 pinned and CPU-raster probes left it suspended, with `runtime_active_time` unchanged at 111,006 ms. No probe used `nvidia-smi`, NVML or `/proc/driver/nvidia`, and none targeted the dGPU.

## Local environment audit

### Hardware, graphics, outputs and repository

| Item | Observed configuration |
|---|---|
| Machine and firmware | Lenovo LOQ 15IRX10, model `83JE`, BIOS `R3CN44WW` |
| CPU topology | Intel Core i7-13650HX, 1 socket, 6 P-cores and 8 E-cores, 14 cores and 20 logical CPUs. Reported maximum-frequency groups are 4 logical CPUs at 4.9 GHz, 8 at 4.7 GHz and 8 at 3.6 GHz. |
| CPU ISA | `x86-64-v3` supported, including AVX2, with no AVX-512 reported. Public JGT releases are proposed to use baseline x86-64. |
| RAM, swap and storage | 15.3 GiB RAM, 15.3 GiB zram, WD PC SN5000S 1 TB NVMe, 544 GiB free |
| OS | Fedora 45 Workstation, kernel `7.3.6-300.fc45.x86_64` |
| Intel GPU | Raptor Lake-S UHD `[8086:a78b]`, PCI `0000:00:02.0`, `i915` bound and `xe` loaded but unbound. `/dev/dri/card1`, `/dev/dri/renderD128`. `eDP-1` connected. `DP-1/2/3` and `HDMI-A-1/2` disconnected. |
| NVIDIA GPU | RTX 5060 Max-Q/Mobile GB206M `[10de:2d59]`, PCI `0000:01:00.0`, NVIDIA akmod driver `620.73.04`, `nvidia_drm` modeset and fbdev enabled. `/dev/dri/card0`, `/dev/dri/renderD129`. `eDP-2` and `HDMI-A-3` disconnected. |
| GPU ownership and power | RTD3 "Enabled (fine-grained)" after the 21:28 reboot. At 21:45 the dGPU was active (D0) while niri held `card0`, `renderD129`, `nvidia0`, `nvidiactl` and `nvidia-modeset`. At 22:23 and 22:29 it was `suspended` while niri still held those nodes; since boot it had been active 111 s and suspended 3,532 s. Holding the nodes does not prevent runtime suspend; the cause of the 21:45 state was not determined (`gpu-power-and-processes.txt`). niri also holds `card1`. `qs`, Xwayland, Firefox and VS Code held Intel `renderD128`. |
| Active output | `eDP-1`, AU Optronics `0x7EAD`, serial `0x00007EAD`, 340 × 190 mm. 1920 × 1080 at 144.001 Hz, with 60.001 Hz available. Origin `(0,0)`, normal transform, scale 1.0, VRR supported and disabled. |
| Power | AC online, battery 99% |
| Active shell | `qs -c niri-monochrome` from `~/.config/niri/startup.kdl`, Quickshell `0.2.1^git20260209.dacfa9d` |
| Original repository | `~/.config/quickshell/niri-monochrome`, `master` at `09596f3` (2026-11-23). Five tracked modifications, +24/−6. Phase 0 API compare places upstream `master` four commits ahead at `fa3fde0`, changing `README.md` and `docs/media/demo-live.mp4`. The old `~/niri-monochrome` copy is absent. The local project and GitHub metadata declare no licence. |
| Dirty paths | `components/AutoHideDock.qml`, `components/BottomBar.qml`, `selftest-niri.qml`, `services/NiriService.qml`, `tests/fake-niri-server.py` |

### Compositor, protocols and EGL/GLES

| Area | Observed configuration |
|---|---|
| niri | Compositor and CLI `26.04`, Fedora RPM `26.04-3.fc45`; recorded upstream release `v26.04`. Active layers include `nm-wallpaper` background, `nm-bar` top and `nm-dock-trigger` overlay. |
| niri IPC | Requests include version, outputs, workspaces, windows, layers, keyboard layouts, focus queries, picks, actions, output operations, event stream, error request, overview state and casts. Initial stream burst has `CastsChanged`, `ConfigLoaded`, `KeyboardLayoutsChanged`, `OverviewOpenedOrClosed`, `WindowsChanged` and `WorkspacesChanged`. Output snapshots require a separate source. |
| Core registry | 45 globals, 44 interfaces. `wl_compositor` v6, `wl_shm` v2, `wl_seat` v9, `wl_output` v4, `wl_data_device_manager` v3, `wl_subcompositor` v1 |
| Shell, sizing and activation | `xdg_wm_base` v7, `zwlr_layer_shell_v1` v5, `ext_session_lock_manager_v1` v1, `wp_fractional_scale_manager_v1` v1, `wp_viewporter` v1, `zxdg_output_manager_v1` v3, `xdg_activation_v1` v1, `zxdg_decoration_manager_v1` v1 |
| Buffers, timing and appearance | `zwp_linux_dmabuf_v1` v5, `wp_presentation` v2 (`CLOCK_MONOTONIC`), `wp_cursor_shape_manager_v1` v2, `ext_background_effect_manager_v1` v1, `wp_drm_lease_device_v1` v1 ×2 |
| Clipboard, idle and management | `ext_data_control_manager_v1` v1, `zwlr_data_control_manager_v1` v2, `zwp_primary_selection_device_manager_v1` v1, `ext_idle_notifier_v1` v2, `zwp_idle_inhibit_manager_v1` v1, `ext_foreign_toplevel_list_v1` v1, `zwlr_foreign_toplevel_manager_v1` v3, `ext_workspace_manager_v1` v1, `zwlr_gamma_control_manager_v1` v1, `zwlr_output_manager_v1` v4, `zwlr_screencopy_manager_v1` v3 |
| Input | `zwp_text_input_manager_v3` v1, `zwp_input_method_manager_v2` v1, `zwp_pointer_constraints_v1` v1, `zwp_relative_pointer_manager_v1` v1, `zwp_pointer_gestures_v1` v3, `zwp_tablet_manager_v2` v1, `zwp_keyboard_shortcuts_inhibit_manager_v1` v1, `zwp_virtual_keyboard_manager_v1` v1, `zwlr_virtual_pointer_manager_v1` v2 |
| Remaining advertised interfaces | `wp_security_context_manager_v1`, `mutter_x11_interop`, `org_kde_kwin_server_decoration_manager`, `zxdg_exporter_v2`, `zxdg_importer_v2`, all v1 |
| Absent capabilities | Single-pixel buffer, alpha modifier, colour management, FIFO/commit timing, tearing control, xdg-toplevel icon and wlr output-power management were absent from this registry. Fractional scaling was advertised. Fractional-scale rendering and hotplug remain untested. |
| dma-buf feedback | Main device `226:128` (`renderD128`), one tranche targeting the same device, flags 0, 236 format-table indices. |
| EGL and drivers | EGL 1.5 Mesa, `card1`/`renderD128`, platform Wayland, device query/enumeration and one RGBA8888 ES3 window config. Mesa 26.2.8, libglvnd 1.7.0, egl-wayland 1.1.24, egl-wayland2 1.0.2. |
| EGL features | Surfaceless and no-config contexts, `EXT_buffer_age`, `KHR_partial_update`, `EXT` and `KHR_swap_buffers_with_damage`, present-opaque, dma-buf import/modifiers, fence/wait/native-fence sync, context priority, robustness, no-error and GL colorspace. `WL_bind_wayland_display` was absent. |
| GLES limits | Intel Mesa RPL-S, GLES 3.2 and GLSL ES 3.20, maximum texture 16384, 16 samples, 2048 array layers, 4096 fragment uniform vectors, 168 extensions and one program binary format. BGRA, EGL image/external, buffer storage, debug, disjoint timer queries, parallel shader compile, framebuffer fetch, half-float colour buffers and robustness are present. |
| Software test path | llvmpipe with LLVM 23.1.5, GLES 3.2, 8 samples and 162 extensions. No DRM device, `KHR_partial_update` or `IMG_context_priority` reported. |
| Timings | Not a controlled benchmark. Connect + `eglInitialize` with the default vendor order: 30.9 and 34.2 ms. Pinned to Mesa: 17.0–33.5 ms over 7 runs; the slow values were first runs after a rebuild. Context creation: 1.5–2.4 ms. llvmpipe: 18.4 ms and 12.4 ms. Evidence: `egl-gles-probe.txt`, `glvnd-pinning-floor.txt`, `render-path-floor.txt`. |

### Toolchain and dependencies

| Group | Installed or present | Missing or candidate |
|---|---|---|
| Build and analysis | GCC 16.2.1, Clang/LLVM 23.1.6, CMake 4.3.0, Ninja 1.13.2, Meson 1.12.1, clang-tidy and clang-format 23.1.6, cppcheck, gdb, Valgrind, compiler-rt | GCC `libasan`, `libubsan`, `liblsan`, `libtsan`; `perf`, heaptrack, ccache, mold, lld |
| Wayland and graphics development | `libglvnd-devel` 1.7.0 (`egl` 1.5, `glesv2` 3.2), `libdrm-devel` 2.4.134 and XCB development support | Wayland 1.26.0, protocols 1.50, xkbcommon 1.13.1 and GBM 26.2.8 development packages available. `mesa-libEGL-devel` available and absent. GLES headers already come from `libglvnd-devel`; no `mesa-libGLES-devel` package was listed. |
| Text development | Runtime font/shaping libraries were usable by the probe | Fontconfig 2.18.3, FreeType 2.14.3, HarfBuzz 15.0.0, Pango 1.58.2, Cairo 1.18.6 and FriBidi 1.0.18 development packages available and absent |
| Services development | PipeWire 1.6.12, WirePlumber 0.5.19, systemd 262.2 at runtime | `systemd-devel`, `pipewire-devel`, `wireplumber-devel`, `pam-devel`, `sdbus-cpp-devel`, `glib2-devel`, `polkit-devel` available and absent |
| Tests and serialization | CTest via CMake | Fedora `catch-devel` 3.16.0 is Catch2 v3 and `json-devel` 3.12.0 is nlohmann/json. Both are absent. `catch2-devel` is Catch2 v2 and does not satisfy WP-1.1. `gtest-devel` and `tomlplusplus-devel` are optional alternatives and absent. |
| Images and optional integrations | `mesa-demos` and bubblewrap 0.13.1 present | Fedora candidates include libpng, libjpeg-turbo, libwebp, libspng, librsvg2, lunasvg, plutosvg, plutovg, nanosvg, libjxl, libavif, stb_image, libarchive and libqalculate development packages. `wuffs-devel`, `resvg-devel`, `include-what-you-use` and Tracy were absent from cached package results. LunaSVG 3.5.0, PlutoVG 1.3.3 and utf8proc 2.11.3 are packaged. The SVG library is chosen in a Phase 2 spike ([ADR-0006](../adr/0006-images-and-svg.md)). |
| Test compositors and tooling | Local llvmpipe probe passed | Fedora package audit includes Weston 15.0.1, Cage 0.3.1, Xvfb and Wayland utilities, all absent. Headless sway 1.12 is a later candidate pending installation approval and verification. |
| Arch build candidates | Official package metadata only | Wayland 1.26.0, protocols 1.50, xkbcommon 1.13.2, Mesa 26.3.1, PipeWire 1.6.12, WirePlumber 0.5.19, nlohmann-json 3.12.0 and Catch2 3.16.1 recorded. `lunasvg`, `plutosvg` and `utf8proc` were absent from the queried official repositories. Arch builds remain untested. |

Runtime licence choices affect packaging. The proposed MIT project would dynamically link LGPL dependencies and keep the optional GPL `qalc` integration in a separate process. The proposed niri adapter implements the JSON contract independently of the GPL-3.0-or-later `niri-ipc` crate. Any bundled dependency or asset needs provenance and redistribution review. The cached package versions and optional-tool inventory are recorded in `fedora45-dev-packages.txt` and `arch-packages.txt`.

### D-Bus and session

| Scope | Ownership and processes |
|---|---|
| Session conflicts | `org.freedesktop.Notifications` → mako. `org.kde.StatusNotifierWatcher` and the observed SNI host → `qs`. `org.freedesktop.ScreenSaver` → niri. These names inform JGT's opt-in or coexistence policies. |
| Other session names | GNOME Keyring owns secrets. Desktop, Documents, PermissionStore and GNOME/GTK portal backends are present. niri owns interfaces for Mutter display configuration, screencast and service channel, Shell introspection and screenshot, and accessibility management. Also present are AT-SPI, GVfs, GeoClue agent, KDE Connect, Blueman/OBEX, WirePlumber reservations and telephony, PipeWire-Pulse, nm-applet and user systemd. The broker package is dbus-broker 37. |
| System names | NetworkManager 1.58.1, BlueZ 5.88, UPower 1.91.5, logind, polkit, AccountsService and switcheroo-control. tuned-ppd 2.29.0 owns `net.hadess.PowerProfiles` and `org.freedesktop.UPower.PowerProfiles`. The audit also records thermald and rtkit. |
| Session processes | `niri.service --session` (193.6 MiB RSS in the Phase 0 snapshot; 193.5 MiB RSS and 106.9 MiB PSS at 22:29), active `qs` with `nmcli monitor`, mako, swayidle, `wl-paste --watch cliphist store`, nm-applet, blueman-applet and mate-polkit agent |

## Existing QML shell

The functional reference has 428 tracked files and 8,798 QML/JS lines, including 44 component files, 23 service files, 15 `selftest-*.qml` files and eight files under `tests/`. The `docs/` tree has 287 files, mainly evidence, including 9.6 MiB MP4 and 3.3 MiB WebP demos.

`shell.qml` composes per-output layer surfaces and exposes `qs … ipc call` handlers. `Theme.qml` owns visual tokens, `UserConfig.qml` normalizes and watches versioned JSON, and `ShellState` and service models drive shell interaction. Config, state, and generated niri shortcut and appearance includes are written atomically. Monitor profiles use EDID identity with connector qualification for ambiguous displays. The niri service consumes one newline-delimited EventStream, waits for workspace and window snapshots, invalidates state and retries with backoff, and uses `niri msg` for separate requests and actions. Its pending game-focus changes lower the bar layer while preserving its exclusive zone and suppress the dock hover trigger while retaining keyboard access. The two added checks have no runtime result. The current missing-output-metadata behavior can match all outputs.

| Existing behavior | Proposed native parity and acceptance |
|---|---|
| Per-output bar, workspaces, active title, clock/calendar, battery and tray | Typed niri/output snapshots and SNI host. Test reconnect, dual-snapshot readiness, monitor-before-workspace focus, inactive output title and coexistence with an existing watcher. |
| Auto-hide dock, launcher, overlays and Settings | Native input/focus dispatch, XDG application provider and validated configuration. Test padding clicks, Escape, focus restoration, keyboard dock access during game focus and preserved reservation. |
| Wallpaper, OSD and monitor profiles | Per-output background layer, click-through timed OSD and stable monitor keys. Test corrupt/empty wallpaper collections and duplicate-EDID hotplug. |
| Control Center and power | Typed audio, network, Bluetooth, battery, brightness and power adapters. Test visible-only subscriptions, stale state, denied actions and explicit confirmations against fakes. |
| Notifications | Existing mako integration, history and toast rules. Test owner contention, DND with critical bypass and persistent timeout behavior. |
| Media and real audio levels | MPRIS and target-bound passive PipeWire capture. Test capture sharing, stale PCM expiry and no relink to physical devices on virtual sink loss. |
| Shortcut reference and screenshots | Informational KDL registry, niri actions and optional Swappy through explicit argv. Test malformed includes, keyboard navigation and unavailable helper behavior. |
| Lock and idle | Retain swaylock, the existing helper and swayidle. Any future lock replacement needs separately approved, user-run authentication and recovery validation. |

The archive contains **191** QML/helper/fixture assertions and **16** niri IPC assertions, all passing, plus **24** separate PipeWire passes. The reviewed entry points are `bash tests/validate.sh`, `bash tests/niri-ipc-test.sh` and `python3 tests/visualizer-integration.py --evidence <dir>`. The first includes shell load/reload smoke. Task 1 did not rerun them on the live dirty session.

| Performance evidence | Result and conditions |
|---|---|
| Historical QML reports | Phase 3 idle before/after 217.30/219.14 MiB RSS at 0.050%/0.017% of one core. Phase 4 baseline 221.34 MiB / 0.067%. Final unlocked checkpoint 188.86 → 182.66 MiB over 272.366 s at 0.066%. Five-minute locked sample 224.42 MiB / 0.706%. A separate short locked repeat reached 227.20 MiB. The reports use different workloads and checkpoints. |
| Current QML sample | Uncontrolled live idle, about 17 minutes after boot according to the action and decision records. `qs` RSS 254.1 MiB, anon 90.2 MiB, file 163.9 MiB, PSS 142.5 MiB, 25 threads, 67 FDs. The `nmcli monitor` child adds 12.3 MiB RSS and 3.1 MiB PSS. Tree PSS 145.6 MiB. |
| Current CPU and GPU | 0.033% of one core over 60.2 s, two ticks, estimated single-tick resolution 0.017 percentage points. Voluntary/involuntary switches 0.95/0.10 per second. i915 fdinfo reports 76.1 MiB total and 31.9 MiB resident. |
| QML sample at 22:34 | One sample: `qs` RSS 196.3 MiB, PSS 95.9 MiB, anon 57.0 MiB. PSS moved by about 47 MiB within an hour, so Phase 3 needs repeated, controlled samples. Mappings (RSS / PSS, MiB): NVIDIA EGL vendor libraries 33.1 / 6.6, libLLVM 22.6 / 3.8, libgallium 12.6 / 2.9, Qt6 19.2 / 11.5, fonts 4.5 / 1.3 (`qml-shell-mappings.txt`). |
| Native probe on Intel, default vendor order | Three runs, MiB RSS / anon / PSS. EGL initialized 79.0–79.2 / 11.9 / 22.1. GLES context current 82.9–83.1 / 13.9 / 24.4. Two FBOs and a shader 92.9–93.2 / 19.9 / 31.1. After Fontconfig, FreeType and HarfBuzz 100.4–100.6 / 21.1 / 32.5. llvmpipe final stage 75.5 / 24.8 / 36.6 (`memory-floor.txt`). |
| Native probe pinned to Mesa | Same stages: 39.2 / 5.0 / 9.7; 43.0 / 7.1 / 12.0; 53.1–53.2 / 13.0 / 18.6–18.7; 60.2–60.6 / 14.2 / 20.1. The pin saves 40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS (`glvnd-pinning-floor.txt`). |
| Render-path floor with Pango text | MiB RSS / PSS / USS. CPU raster (cairo/pixman, memfd buffers) 29.7–30.0 / 12.1–12.2 / 10.1–10.2. GLES3 pinned to Mesa 75.3–75.7 / 26.1 / 18.7 (`render-path-floor.txt`). |

The original reports leave physical pointer and keyboard behavior, mixed-DPI/multi-output layouts, 144 Hz pacing, actual blur and contrast, active-capture physical hotplug, audio policy denial and daemon recovery open. The visualizer is an RMS/dB amplitude history. Advanced KDL include and alias/layout handling is outside the shortcut registry's stated coverage. The historical ~8% CPU transient was unattributed and did not recur as sustained load in the later sample. Basic real-password unlocking was historically user-verified. Lock failure, crash and recovery cases remain manual.

The QML lock uses compositor-confirmed `WlSessionLock` and `PamContext` via `/etc/pam.d/login`. The external helper waits and falls back to `swaylock -f`; direct opted-in calls lack that fallback. Process-name detection does not establish session lock ownership, and one password submission leaves multi-prompt PAM behavior open. The notification ownership probe can confuse probe failure with an unowned name. Notification bodies can persist, and notification images, MPRIS art, clipboard PNG and symlink-following wallpaper enumeration cross input trust boundaries. Desktop `Exec` and configured lock/power argv run with session-user privileges. The reviewed installer provides `--check`, `--dry-run`, timestamped backups and copies examples without rewriting the shell's `config.json`.

## Noctalia architecture assessment

The Phase 0 snapshot of `noctalia-dev/noctalia` is **`16e4fbe501dfc93813905a981a6b9e8724870577`**, retrieved 2026-12-04, `VERSION` **5.6.0**, project licence **MIT**. The archive root identifies that revision and the local archive hashes to `5baa9e037e8b79198f9c8f5ae47eb48fa61ad215482350a0a83f76e09992031f`. The export has no Git metadata. The archive identity and recorded retrieval establish provenance at that level. Size (`noctalia-size.txt`): `src` has 1,228 C/C++ files with 315,826 lines; `lib` (vendored libraries) has 264 files with 137,434 lines; 199 files are named `*_test.cpp` or `*Test.cpp`, and 216 files sit under test directories. The latest release is v5.6.0, published 2026-11-20 (`public-repo-metadata.txt`). Its build uses C++23 and Meson ≥1.1. Separate asset redistribution terms were incompletely verified. The source was inspected and spot-checked without building or running it.

| Area | Noctalia reference | Proposed JGT choice |
|---|---|---|
| Lifecycle and event loop | Daemon fork/exec before service initialization. Main thread owns Wayland, scene and GL. `poll()` integrates bus descriptors, timers and inotify, with worker wake pipes/eventfds and Wayland read/cancel symmetry. | Adopt main-thread ownership and read/cancel symmetry. Integrate `epoll`, `eventfd`, `timerfd` and `signalfd` with bounded workers and explicit ownership. |
| Renderer and frame scheduling | GLES2, retained dirty scene, per-primitive shaders, full clear and swap at interval 0, Wayland callback pacing, quiescent surfaces stop drawing. EGL driver selects the device. | Adopt demand-driven pacing. Use GLES 3.0 baseline, batched primitives and damage history with full redraw fallback. Check EGL device against compositor feedback and retain bounded context recovery. |
| Scene, layout and input | Rect, text, image, glyph, spinner and custom/proxy nodes. Measure/arrange flex, explicit prepare/update/layout/render, topmost hit tests, pointer capture, tab focus, IME, variable-height virtual lists and pooled grids. | Adopt explicit phases, retained controls and lifecycle-safe input. Start with the widget and list cases needed for parity. |
| Surfaces and multi-monitor | Per-output layer surfaces, bufferless commit/configure/ack, close handling and idempotent hotplug reconciliation. Fractional scaling uses buffer scale 1 with a viewport; integer fallback is supported. Lock has output-specific surfaces and a bounded PAM helper. | Adopt configure ordering, logical geometry, per-output buffers and idempotent reconciliation. Keep the existing locker during migration. |
| Text | Pango layout with Fontconfig/HarfBuzz support, Cairo text-run textures and separate icon glyph textures. Text LRU targets 512 entries/32 MiB and retains one oversized newest entry. | Use Pango for layout with bounded glyph atlas pages. Gate Unicode, colour glyphs and fallback against corpus tests. |
| Images | Async workers, main-thread upload, Wuffs/ICO/WebP/JXL/librsvg and runtime HEIF support. One cache limits unused entries, allowing live references to exceed that entry limit. | Adopt async decode and ownership split. Limit input bytes, decoded pixels and live residency across outputs. Defer codec breadth and heavy effects. |
| Themes, widgets and extensions | Typed TOML, debounced inotify, prior valid values, named colour roles and generated palettes. Widget builders and trusted Luau plugins extend widgets, panels, layers, services and providers. The VM has a 128 MiB ceiling and CPU interruption, while native host calls can block. | Use versioned declarative JSON, semantic tokens, last-known-good state and separate Studio. Defer scripting, Git plugin distribution and template hooks. |
| Services and GPU ownership | sdbus-c++, polled PipeWire, dedicated audio playback loop and GLib context for WirePlumber. NetworkManager, BlueZ, UPower, MPRIS and SNI. Notification daemon defaults on and requests the name with no queue, with replacement on KDE. | Use typed sd-bus proxies and explicit audio integration. Acquire notification ownership only on opt-in and when unowned. Use SNI host mode when a watcher already exists. |
| niri integration and errors | One newline JSON EventStream, malformed messages skipped, reconnect on EOF/error/overflow with 2–30 s backoff. Separate blocking requests have 500 ms socket timeouts. Review found no visible total request deadline or byte cap. | Adopt one stream and typed snapshots. Use bounded nonblocking requests with total deadlines, resync after disconnect and explicit stale-state handling. |
| Launcher providers | Query/activate, prefix, loading/result callbacks and reset. Debounced/coalesced plugin queries discard stale generations. Apps use weighted fuzzy matching and partial sort. | Adopt typed provider contracts and stale-result rejection. Bound result counts and work, and defer external providers until isolation is established. |
| Diagnostics and validation | Four log levels, rotating logs, idle CPU/startup instrumentation and Arch/Fedora CI. No published shell RSS, idle CPU or startup benchmark was found in the inspected material. | Add stable error codes, health, renderer-independent Doctor, Safe Mode and fault injection. Define controlled benchmark gates before feature expansion. |

## Ranked findings and decisions

1. **No GLES path meets the Lite or Balanced idle RSS budget on this machine.** MEASURED floors before any shell code (MiB): GLES with fonts 100.4–100.6 RSS / 32.5 PSS with the default glvnd vendor order, and 60.2–60.6 / 20.1 pinned to Mesa; GLES pinned with Pango text 75.3–75.7 RSS / 26.1 PSS / 18.7 USS; CPU raster with Pango text 29.7–30.0 / 12.1–12.2 / 10.1–10.2. Ultra (80 MiB) leaves about 4 MiB, and only with the pin. Decision (proposed): keep the RSS budgets visible in every report, add PSS and USS targets ([ADR-0013](../adr/0013-memory-metrics.md)), let the user choose the gating metric (OPEN-5), keep GL types out of the scene and widgets, and hold a CPU raster backend for Lite as a deferred contingency ([ADR-0020](../adr/0020-cpu-raster-backend.md)).
2. **The default glvnd vendor order costs 40 MiB RSS.** glvnd loads the NVIDIA EGL vendor first even when Intel renders. Pinning to Mesa saved 40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS, and the dGPU stayed suspended. Decision (proposed): `graphics.eglVendor = mesa` as a guarded opt-in, refused on the `nvidia` driver (JGT-GPU-006) and stripped from child environments; default-on is decided in Phase 3 ([ADR-0016](../adr/0016-gpu-selection.md), V-3).
3. **The local path supports a native prototype.** Intel GLES 3.2, niri layer-shell, presentation timing, fractional scale and dma-buf feedback are available. Mixed-output configurations, dGPU-only operation and other hardware families need validation.
4. **The dGPU runtime-suspends while niri holds its device nodes.** Since boot it had been active 111 s and suspended 3,532 s. The Phase 0 inference that niri kept it in D0 is withdrawn (`gpu-power-and-processes.txt`).
5. **niri behaviour needs a real niri to test.** The event stream has no end-of-snapshot marker and carries no outputs. Decision (proposed): a snapshot barrier with a 2 s deadline (JGT-NIRI-005), outputs taken from Wayland, time-bounded reconnect with event re-arm, and a Tier 2 real-niri release gate ([ADR-0009](../adr/0009-compositor-adapter.md), [ADR-0019](../adr/0019-build-and-test.md)).
6. **Idle CPU offers little headroom on this sample.** Use idle-frame count, wakeups, frame timing, startup, power and resource growth as additional gates. Treat the current QML CPU sample as context.
7. **Parity and operational recovery dominate the workload.** Keep an independent C++23/CMake/Ninja implementation with explicit module boundaries. JGT Engine depends on Core and Platform contracts. JGT Desktop composes Engine and Services. The niri adapter stays behind Platform, and Doctor stays usable without the renderer. Keep development isolated through the Phase 3 benchmark gate.
8. **Session ownership and lock behaviour are migration constraints.** Preserve mako, the `qs` tray watcher, swayidle, cliphist, the active Polkit agent and swaylock throughout isolated validation. JGT's own lock action spawns swaylock as a child with `--ready-fd` (swaylock 1.8.6), so readiness never depends on process-name checks. Test service handoff only under explicit deployment approval.

| Classification | Evidence or decision | Required validation or action |
|---|---|---|
| Verified | Original revision and dirty paths, historical counts, active bus owners, archive hash/root, advertised protocols, Intel default EGL path | Preserve original evidence and rerun only in an authorized isolated environment. |
| Measured | Local QML snapshot and native surfaceless footprint | Compare equivalent native/QML workloads under controlled output, power, warm/cold state and sampling conditions. |
| Proposed | C++23 modular monolith, retained GLES3 backend with full repaint first and partial redraw behind a flag, bounded text/image caches, sd-bus, versioned JSON, isolated Doctor and Studio | Phase 1 foundation, Phase 2 correctness and Phase 3 performance gates. GCC ≥14, Clang ≥18 and CMake ≥3.28 are provisional build floors. |
| Assumption | Releasing a wallpaper buffer after `wl_buffer.release` preserves the displayed image on the tested path | Phase 3 output and repaint test. Retain the buffer if needed, about 7.9 MiB per 1080p output. |
| Measured | Pinning the glvnd vendor to Mesa saves 40.0 MiB RSS and 12.4 MiB PSS; the dGPU stayed suspended | Default-on needs outputs on both GPUs, runtime power states, child-environment stripping, and NVIDIA-only and AMD machines (V-3). |
| Open | OPEN-1 to OPEN-9 (see **Open decisions**) | User decisions. |
| Untested | 4 GB reference performance, real AMD/NVIDIA-only/other hybrid, mixed refresh, fractional scale, hotplug, cold QML startup and long-duration behavior | Isolated matched benchmarks, then authorized physical checks. |

Phase 3 proposes an equal-workload bar/dock/wallpaper comparison at matching mode, scale, renderer and energy policy, with repeatable cold and warm runs. Collect per-process and tree memory, DRM fdinfo, CPU and wakeups, presentation/frame intervals, startup-to-ready, energy and long-running resource growth. The proposed go/no-go requires native subset idle PSS ≤50% of its equivalent QML subset, zero idle frames, startup under 500 ms on the reference machine and no correctness regression on ported checks. Every run also reports RSS against the spec budgets, with misses shown. The gating memory metric is OPEN-5; if RSS gating is kept, ADR-0020 is reopened. Report failed gates and stop for review before full migration.

## Risk register

Likelihood and impact are engineering estimates. Owners are proposed roles.

| ID | Risk | Likelihood | Impact | Trigger | Mitigation | Owner | Status |
|---|---|---|---|---|---|---|---|
| R01 | Work starts outside an authorized workspace | Medium | High | Target or write scope unapproved | Draft-only handoff, explicit destination approval | Lead | Blocking WP-1.1 |
| R02 | Dirty original work is lost | Medium | High | Commands target QML clone | Read-only reference, verify target root and preserve dirty paths | Lead | Observed exposure |
| R03 | RSS budgets cannot be met with GLES | High (measured) | High | Floors exceed the Lite and Balanced budgets before any shell code | RSS always reported; PSS/USS targets (ADR-0013); gating metric OPEN-5; CPU raster contingency (ADR-0020); GL types confined to the renderer | Performance | Observed constraint |
| R04 | Hybrid deployment wakes or selects NVIDIA unexpectedly | Medium | High | EGL device mismatch or runtime-state change | Device check against dmabuf feedback (JGT-GPU-004); no vendor polling; Mesa pin only as an opt-in on Mesa drivers (JGT-GPU-006), stripped from child environments | Platform | Open |
| R05 | Advertised EGL damage is wrong on a surface path | Medium | High | Artifacts after resize, expose or stale buffer | Phase 2 full repaint with precise `damage_buffer`; buffer-age repair only behind `render.partialRedraw` after Phase 3 pixel tests | Engine | Open |
| R06 | Idle rendering persists | Medium | High | Frames continue after animations settle | Per-surface dirty state and frame counters, gate at Phase 3 | Engine | Open |
| R07 | Text shows shaping, bidi or emoji regressions | High | Medium | Corpus or atlas eviction breaks output | Pango layout, bounded atlas and multilingual corpus tests | Engine | Open |
| R08 | Image memory or decode work grows without bound | High | High | Oversized input, burst or live-cache pressure | Bound pixels, bytes, queue and live textures; reject malformed inputs | Engine | Open |
| R09 | Wallpaper invalidates after buffer release | Medium | Medium | Repaint, hotplug or import behavior changes | Keep buffers on affected paths and measure residency | Platform | Assumption |
| R10 | niri IPC drift or disconnect leaves stale models | Medium | High | Unknown schema, EOF or incomplete burst | Typed parsing, caps and deadlines, snapshot barrier with a 2 s deadline (JGT-NIRI-005), time-bounded reconnect with event re-arm, fake server (Tier 1) and real niri (Tier 2) | Platform | Open |
| R11 | Optional protocols differ by compositor or version | High | Medium | Absent globals or lower versions | Capability negotiation, degrade optional features, gate required layer-shell | Platform | Open |
| R12 | Mixed scale, refresh or hotplug breaks input or placement | High | High | Secondary output changes or duplicate EDIDs | Per-output geometry, idempotent reconciliation and hardware checks | Platform | Untested |
| R13 | Notification or SNI daemon ownership is displaced | Medium | High | Existing owner competes or bus restarts | No replacement or queueing, verify ownership, prefer host/client mode | Services | Observed owners |
| R14 | Audio capture relinks to a physical device | Medium | High | Target disappears | Passive target-bound capture, no reconnect/fallback, private PipeWire tests | Audio | Historical defect |
| R15 | Clipboard or diagnostic data exposes secrets | Medium | High | Secret hint, private title or sensitive body enters logs or history | Memory-only clipboard default and byte caps; titles, clipboard, notification text and credentials never logged at any level; seeded-marker tests | Security | Open |
| R16 | Untrusted IPC, desktop entries or extensions cross execution boundaries | Medium | High | Invalid peer, oversized frame or command injection | Peer credentials, bounded allowlisted IPC, explicit argv and staged extensions | Security | Open |
| R17 | Settings migration corrupts configuration | Medium | High | Invalid config, interruption, disk full or a concurrent writer | Atomic writes with `flock` and base-hash (JGT-CONFIG-004), backup and last-known-good, tested migrations, import dry run by default with explicit `--apply` | Core | Open |
| R18 | Native lock fails closed without usable recovery | Medium | Critical | Auth failure, compositor error or crash | Keep swaylock, spawned with `--ready-fd`; approve lock tests separately; establish TTY recovery first | Security | Deferred |
| R19 | Database, bus or driver faults disable diagnostics | Medium | High | Service, graphics init or context fails | Renderer-independent Doctor, isolated probe and bounded recovery | Diagnostics | Open |
| R20 | Licence or asset provenance blocks redistribution | Medium | High | Unlicensed QML assets or incompatible bundled dependency | Independent implementation, licence decision, notice review and asset provenance | Lead | Open |
| R21 | Fedora/Arch dependency drift breaks reproducibility | High | Medium | Catch2 v2 selected, package moves or SVG unavailable | Version checks, locked provenance for vendored code, clean distro builds | Build | Open |
| R22 | Parity work expands before proof of benefit | High | High | New features precede Phase 3 gate | Freeze benchmark subset and stop on failed or inconclusive criteria | Lead | Open |
| R23 | Hardware compatibility claims exceed evidence | High | High | Single laptop generalized to 4 GB or other GPUs | Publish explicit tested matrix and require representative real machines for driver claims | QA | Untested |
| R24 | Peer consultation exceeds time or token budget | High (observed) | Medium | Step caps ignored, the hourly call cap, killed calls still counted | Bound evidence and output, one task ID per package, report actual cost, verify key claims independently | Lead | Observed (see **Peer usage and cost**) |
| R25 | Task 1 drafts are lost before a workspace exists | Medium | High | Reboot or cleanup of the temporary drafting directory | Authorize the workspace (OPEN-3) and move drafts and evidence in; until then the user may ask for a durable copy | Lead | Open |
| R26 | Sway-based tests miss niri-specific behaviour | Medium | High | Exclusive zones, focus restoration, mixed scale or action replies differ | Tier 2 real-niri release gate (nested or VM) and the `niri-real` test label | QA | Open |
| R27 | The SVG library choice costs memory or correctness | Medium | Medium | librsvg footprint, or LunaSVG/PlutoVG gaps on the icon corpus | Phase 2 spike with measured RSS/PSS, corpus rendering and fuzzing ([ADR-0006](../adr/0006-images-and-svg.md)) | Engine | Open |

## Rollback by phase

Use phase checkpoints in the approved JGT repository, isolated XDG state for tests and a record of changed files, active providers, packages and restoration commands before each deployment. Preserve user changes and validate rollback against the prior phase's gate.

| Task or phase | Rollback procedure |
|---|---|
| Task 1 / Phase 0 research | Discard or supersede the drafts in the temporary directory. `~/Documents/jgt-shell-phase0/` stays until the user decides OPEN-9. No desktop or package rollback is needed: Task 1 changed neither. |
| Phase 1 native foundation | Stop the isolated test process. Revert the foundation change within the approved repo or restore its checkpoint. Retire only JGT-owned build/test state. Package changes require a separate reviewed transaction reversal if needed. |
| Phase 2 engine | Restore the previous renderer/scene checkpoint and matching shaders and schemas. Clear only test JGT caches. Recheck minimal-client startup and clean exit. |
| Phase 3 proof | Stop the isolated native and QML subset harnesses, reset `graphics.eglVendor` to `system` and `render.partialRedraw` to false, preserve failed measurements and restore the Phase 2 checkpoint. Stop phase advancement on a failed gate. |
| Phase 4 services | Disable staged adapters, close test buses/sockets and release JGT-acquired names. Verify the prior owners and restore the previous service checkpoint. |
| Phase 5 parity | Disable JGT-only activation, restore backed-up bindings and JGT config, and verify QML surfaces, focus and provider ownership before ending the rollback. |
| Phase 6 theming | Revert live preview automatically on timeout/failure and restore the last-known-good theme/layout pair. Restore a matching schema version if a migration was involved. |
| Phase 7 extensions | Disable added providers, stop owned processes/scopes, restore the provider registry and clear only opted-in JGT test history. |
| Phase 8 diagnostics | Restore earlier user-unit and recovery settings. Remove fault-injection overrides, stop restart loops and start the previous checkpoint in Safe Mode if needed. |
| Phase 9 security | Revert the affected hardening change in an isolated build. For an approved locker trial, restore the known-good swaylock binding and verify the pre-tested recovery path before any further trial. |
| Phase 10 optimization | Disable experimental GPU and energy paths, restore baseline builds and profiles, and rerun the previous compatibility matrix. |
| Phase 11 release | Stop and disable the JGT user unit, restore prior session bindings and providers, install the previous package/checkpoint under the authorized package procedure, and restore matching config backups. Verify upgrade rollback and clean uninstallation before release. |

## Peer usage and cost

<!-- PEER-STATS:BEGIN -->
All peer calls went to Codex through the `ai-peer` wrapper, read-only. The wrapper reports input tokens including cached tokens; the orchestrator's own token use is not measured by the wrapper.

**Phase 0** (one L4 task, budget 2 calls and 800,000 input tokens):

| Call | Result | Time (s) | Input tokens | Cached | Uncached | Output | Steps |
|---|---|---:|---:|---:|---:|---:|---:|
| QML audit | exit 0 | 144.2 | 549,857 | 466,304 | 83,553 | 6,363 | 25 |
| Noctalia analysis | exit 0 | 206.6 | 824,601 | 722,560 | 102,041 | 9,262 | 27 |

The two parallel calls used **1,374,458 input tokens against the 800,000-token budget**. The requested step caps (12 and 14) were ignored by the CLI.

**Task 1.** The user directed mandatory Codex use without limits. The wrapper has no budget override, so each work package got its own L5 task ID (6 calls and 1.2M input tokens each). The global cap of 12 calls per hour stayed in force and was reached twice.

| Job | Purpose | Exit | Time (s) | Effort | Input tokens | Cached | Uncached | Output | Steps |
|---|---|---|---|---|---|---|---|---|---|
| J0 | Red-team review of the decisions brief | 0 | 213.9 | high | 795,931 | 707,072 | 88,859 | 9,544 | 29 |
| J1 | MASTER_SPEC.md | 0 | 386.2 | medium | 195,263 | 150,144 | 45,119 | 18,817 | 9 |
| J2 | AGENTS.md, ROADMAP.md | 0 | 147.6 | medium | 224,726 | 181,504 | 43,222 | 6,903 | 10 |
| J3 | ARCHITECTURE.md | 0 | 343.1 | high | 420,062 | 364,928 | 55,134 | 16,278 | 18 |
| J4 | ADR index and ADR-0001..0019 | 0 | 279.5 | medium | 245,856 | 193,792 | 52,064 | 13,236 | 7 |
| J5 | FEATURE_PARITY.md, CONFIG_SCHEMA.md | 0 | 546.5 | medium | 499,912 | 418,432 | 81,480 | 26,570 | 19 |
| J6 | DESIGN_SYSTEM.md, PERFORMANCE.md | 0 | 215.1 | medium | 143,336 | 104,448 | 38,888 | 10,255 | 9 |
| J7 | SECURITY.md, TROUBLESHOOTING.md | 0 | 236.4 | high | 198,410 | 148,608 | 49,802 | 11,262 | 13 |
| J8 | TESTING.md, COMPATIBILITY.md, DEPENDENCIES.md | 0 | 280.2 | medium | 459,429 | 404,224 | 55,205 | 13,092 | 16 |
| J9 | docs/reports/TASK-01.md | 0 | 256.7 | medium | 384,700 | 324,608 | 60,092 | 12,155 | 26 |
| J10a | Audit of group A (killed when the session ended) | 130 | 58.1 | high | — | — | — | — | — |
| J10b | Audit of group B (killed when the session ended) | 130 | 44.6 | high | — | — | — | — | — |
| **Total** | | | | | **3,567,625** | 2,997,760 | 569,865 | 138,112 | 156 |

- J0 found real errors, all fixed in version 2: EGL timings without evidence, wrong memory-table values, a wrong Noctalia size, the Fedora availability wording, and claims that were not archived.
- J10a and J10b were killed (exit 130) when the session ended. They produced no output but still count against the hourly cap.
- The v2 revision of every document was done by the orchestrator, not by Codex: first because the hourly cap was in force, then because the user reported that little Codex usage remained. The planned revision jobs (R1–R9) and the final Codex consistency review were therefore not run. The orchestrator ran the consistency checks itself: relative links, the 43 catalogue codes, ADR and OPEN identifiers, private data, stale v1 values, J0 GAPS coverage, and validation of the config example against its JSON Schema.
- That final check against the spec sources found two v2 decisions that contradicted `source-00.md` (unbounded niri retries; the start limit) and corrected them in version 2.1.
- Every peer output was checked by grep and spot reads against `DECISIONS.md` version 2 and the raw evidence before integration.
<!-- PEER-STATS:END -->

## Limitations and remaining work

The current QML sample was short and uncontrolled. Historical and current RSS differ in scope and method. The native probes establish an approximate footprint for this stack and workload. They do not measure shell startup, interactive performance, energy or long-term stability. Only one internal output at scale 1.0 and the Intel rendering path were observed. The cause of the transient dGPU D0 state at 21:45 was not determined. Public metadata for niri, Noctalia, swaylock, Waybar and the theme palettes is in `public-repo-metadata.txt`; only Noctalia's source revision is pinned. Noctalia findings are static. Implementation, controlled parity benchmarks, distribution builds and hardware validation remain subject to workspace and phase approval. No test of JGT code exists yet.

## Architecture decisions

The twenty proposed ADRs are indexed in [docs/adr/README.md](../adr/README.md) and summarized in [MASTER_SPEC.md](../../MASTER_SPEC.md), **Architecture decisions**. In short: one modular C++23 shell process on an epoll loop with a lazy, budgeted worker pool; GLES 3.0 with full repaint first and buffer-age repair behind a flag; Pango with bounded glyph atlases; decode-to-size images within one memory ledger; versioned JSON with conflict-checked atomic writes; an independent niri JSON client; sd-bus that never displaces existing name owners; a same-UID IPC socket with one action policy; template logging that never records private content; Safe Mode and TTY recovery; declarative extensions first.

## Red-team review and arbitration

After the first drafts, a Codex red-team review (J0) challenged the decisions and fact-checked the numbers. Each item was arbitrated in `DECISIONS.md` §7: **33 items: 29 accepted, 4 partially accepted, 0 rejected.** Version 2.1 came from a final check of every decision against the spec sources.

- Partially accepted:
  - Bounding niri reconnect attempts. Version 2 rejected it, because one attempt every 30 s costs nothing measurable. A later check against `source-00.md` §14 ("Never retry indefinitely") reversed that in version 2.1: timer retries stop after 10 minutes, and later attempts are re-armed by events (the niri socket reappearing, a Wayland output change, `jgtctl reload`).
  - The systemd start limit. Version 2 raised it to 5 starts in 120 s so that Safe Mode always fits. Version 2.1 returns to the spec's initial 3 failures in 60 s (`source-00.md` §15) and turns J0's late-crash case into a Phase 8 test that decides whether to raise it.
  - Software rendering defaults to `notify`, not `refuse`: the spec forbids only *silent* enabling.
  - glvnd pinning stays, as a guarded opt-in, because its benefit is now measured.
- The fact-check corrected the memory table, the EGL timings, the Noctalia size and the Fedora availability wording, and downgraded unarchived claims. Every changed ADR carries a "Review (v2)" section.

## Open decisions

The user decides OPEN-1 to OPEN-9; recommendations are in [MASTER_SPEC.md](../../MASTER_SPEC.md), **Open decisions and validation questions**.

| ID | Decision | Recommendation |
|---|---|---|
| OPEN-1 | Build from scratch or fork Noctalia | From scratch, as specified |
| OPEN-2 | Licence | MIT |
| OPEN-3 | Workspace | `~/Projects/jgt-shell` |
| OPEN-4 | Package installation | Authorize the minimal WP-1.1 list |
| OPEN-5 | Memory metric that gates Phase 3 | PSS + USS gate, RSS always reported, ADR-0020 as contingency |
| OPEN-6 | Hardware beyond this laptop | A 4 GB VM now; other hardware Untested |
| OPEN-7 | Headless sway for Tier 1 tests | Yes |
| OPEN-8 | Update the local QML clone | Not needed; the user's choice |
| OPEN-9 | Fate of `~/Documents/jgt-shell-phase0/` | Move its evidence into the repository, then delete the folder |
## Task 2 — Phase 1 WP-1.1

**Prerequisites.** Task 2 starts only after the user has:

1. reviewed the Task 1 drafts;
2. authorized the workspace (OPEN-3; proposed `~/Projects/jgt-shell`, branch `main`);
3. chosen the licence (OPEN-2; proposed MIT);
4. authorized the package request (OPEN-4): `catch-devel json-devel libasan libubsan liblsan libtsan`. If fewer packages are authorized, record which acceptance runs remain possible with the installed Clang and compiler-rt.

Wayland development packages belong to WP-1.2. OPEN-5 to OPEN-9 do not block WP-1.1.

**Deliverables.**

- The repository: CMake with Ninja presets (debug, release, relwithdebinfo, asan-ubsan, tsan, coverage, benchmark), the approved `LICENSE`, `AGENTS.md`, clang-format and clang-tidy configuration, `.gitignore` with `build/` and `.dev/`, and a CI workflow that is not pushed.
- The Task 1 documents and evidence, moved in from the drafting directory unchanged, as the first commit.
- `jgt_core`: typed `Result`/`Error`, with error codes generated from one machine-readable catalogue (`DECISIONS.md` §5).
- `jgt_diagnostics`: a template logger with allowlisted fields, a bounded ring (512 KiB), per-`(module, code)` rate limits and health states. Private content is never logged at any level.
- `jgt_platform_os`: RAII descriptors, the `epoll`/`eventfd`/`timerfd`/`signalfd` loop, XDG paths, and atomic writes with `flock` and a base-hash check (JGT-CONFIG-004 on conflict).
- `jgtctl doctor --json`: environment checks only, versioned JSON, exit codes from `DECISIONS.md` §5 (0–6 and 64). It links no EGL or GL library.
- Catch2 v3 and CTest tests for all of the above.
- The report `docs/reports/TASK-02.md`.

**Instructions, in order.**

1. Read `MASTER_SPEC.md` (Status and authorization), `AGENTS.md`, `ROADMAP.md` (WP-1.1), ADRs 0002, 0003, 0007, 0011, 0012 and 0019, and `DECISIONS.md` §5.
2. Verify the target: `~/Projects/jgt-shell` must not exist, or must be empty. Otherwise stop and report.
3. Check the packages with `rpm -q`. Install only what the user authorized, through `pkexec dnf`.
4. Create the repository and copy in the Task 1 drafts and evidence. Commit locally. Never push.
5. Write the catalogue and the build system first, then the three libraries, then `jgtctl doctor`. Split the work so that each file has one writer. Codex implements whole modules with `--write` limited to the repository; Claude reviews each diff, runs the tests and integrates.
6. Run the commands below and record their actual output in `docs/reports/TASK-02.md`.
7. Stop after WP-1.1 and report. Do not start WP-1.2.

```sh
rpm -q catch-devel json-devel libasan libubsan liblsan libtsan
dnf --cacheonly info catch-devel json-devel libasan libubsan liblsan libtsan
# Only with explicit package authorization:
pkexec dnf install catch-devel json-devel libasan libubsan liblsan libtsan

# Only for the approved new workspace after checking its contents:
test ! -e "$HOME/Projects/jgt-shell" || ls -A "$HOME/Projects/jgt-shell"
git init -b main "$HOME/Projects/jgt-shell"
cd "$HOME/Projects/jgt-shell"
git status --short --branch
cmake --list-presets
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
cmake --preset release
cmake --build --preset release
cmake --preset asan-ubsan
cmake --build --preset asan-ubsan
ASAN_OPTIONS=detect_leaks=1 ctest --preset asan-ubsan --output-on-failure
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan --output-on-failure
./build/debug/jgtctl doctor --json; echo "exit $?"
env -u WAYLAND_DISPLAY -u DISPLAY ./build/debug/jgtctl doctor --json; echo "exit $?"
ldd ./build/debug/jgtctl | grep -E 'EGL|GLES|libGL' && echo "FAIL: GL linked" || echo "ok: no GL"
git diff --check
git status --short
```

**Acceptance.**

- A fresh configure and the debug and release builds succeed with the Catch2 v3 and nlohmann/json packages. No dependency is downloaded at configure time.
- CTest covers: error propagation; catalogue generation (every code unique, every entry complete); ring bounds and rate limiting; health transitions; descriptor ownership and cleanup; loop wakeup, timer and signal behaviour; XDG defaults; atomic writes, including failure and a base-hash conflict.
- A privacy test seeds marker strings and asserts that none reaches a log line, the ring or Doctor output.
- ASan/UBSan with leak detection and TSan run where supported, with the actual results recorded.
- Doctor prints parseable, versioned JSON with documented exit codes, also when display variables are absent. `jgtctl` links no EGL or GL library.
- The report lists commands, changed files, results, limitations and rollback.

**Stop conditions.**

- Stop before any write or install if the destination, licence or a required permission is unresolved, or if the target has unexpected content.
- Stop WP-1.1 if dependency resolution, clean builds, tests, security boundaries or renderer independence still fail after diagnosis within scope.
- Record any tooling or sanitizer limitation and its effect on acceptance.
- Keep Wayland surfaces, desktop replacement, service activation, PAM changes and publication out of WP-1.1.
