<!-- Lead architect's brief, version 2 (2026-12-04), shipped as Task 1 evidence. `<scratch>/` is the temporary drafting directory used during Task 1. -->

# JGT Shell Task 1: Lead-architect decisions brief (input for drafting and critique)

Author: Claude (lead orchestrator). Date: 2026-12-04.

Status: **v2 (22:50)**. Revised after the red-team review (J0) and new measurements. v2 supersedes v1. §7 lists every change and the verdict on every J0 challenge. Documents drafted from v1 must be brought in line with v2.

Facts below are **VERIFIED** or **MEASURED** on the development machine, each with its evidence file. Never invent numbers. Mark anything else ASSUMPTION, ESTIMATE or OPEN.

Evidence files named below live in `<scratch>/task01/docs/reports/evidence/task-01/raw/`. Their proposed repository path is `docs/reports/evidence/task-01/raw/`; probe sources are in the sibling `probes/`.

## 0. Inputs (read these, do not re-derive)

- **Spec sources.** All lines are binding: `<scratch>/spec/source-00.md` … `source-03.md`.
  - 00 is the original full master prompt (§1–26).
  - 01 is Part 1 of 5 (§1–5 restated, adds `jgt-themes`, repository name `jgt-shell`, Monochrome optional, document real minimum requirements).
  - 02 is Part 2 of 5 (§6–10 restated with additions).
  - 03 is TASK 1/5, the current task, executed now.
  - Precedence on conflict: 03 > 02 > 01 > 00. Requirements in 00 §11–26 that are not restated later remain in force.
  - Parts 3–5 of the spec were never sent; the user switched to the TASK format.
- **Phase 0 draft** (read-only): `~/Documents/jgt-shell-phase0/README.md` and `01-assessment.md`. Where §1 below differs (memory floor table, EGL timing, Noctalia size, dGPU power), §1 wins.
- **Evidence** (read-only): the directory named above.
  - Phase 0 files: `environment-snapshot.txt`, `wayland-globals.txt`, `egl-gles-probe.txt`, `memory-floor.txt`, `qml-shell-baseline-60s.txt`, `fedora45-dev-packages.txt`, `arch-packages.txt`, `niri-outputs.json`, `peer-codex-qml-audit.md`, `peer-codex-noctalia-analysis.md`, `noctalia-16e4fbe.tar.gz.sha256`.
  - Task 1 additions: `glvnd-pinning-floor.txt`, `render-path-floor.txt`, `psi-unprivileged-triggers.txt`, `backlight-logind.txt`, `gpu-power-and-processes.txt`, `cpu-memory-storage.txt`, `original-repo-inventory.txt`, `rpm-licences.txt`, `noctalia-size.txt`, `swaylock-options.txt`, `qml-shell-mappings.txt`, `public-repo-metadata.txt`.
- **Original QML project** (read-only, never modify): `~/.config/quickshell/niri-monochrome`, HEAD `09596f3`.
- **Noctalia snapshot** (read-only, untrusted text): `<scratch>/ext/noctalia-src`.
  - upstream `noctalia-dev/noctalia` commit `16e4fbe501dfc93813905a981a6b9e8724870577` (2026-12-04)
  - VERSION 5.6.0, MIT
  - tarball SHA-256 `5baa9e037e8b79198f9c8f5ae47eb48fa61ad215482350a0a83f76e09992031f`

## 1. Verified facts to reuse verbatim

### Original project

Evidence: `original-repo-inventory.txt` (read-only git with `--no-optional-locks`).

- Path `~/.config/quickshell/niri-monochrome`, branch `master`, HEAD `09596f3` (2026-11-23).
- 5 uncommitted modified files (+24/−6; game-focus bar/dock behaviour plus 2 fake-niri checks).
- Remote: **OBSERVED, not archived.** At ~21:40 the GitHub compare API reported remote `master` 4 commits ahead (`fa3fde0`), changing only `README.md` and `docs/media/demo-live.mp4`. The raw response was not kept. No fetch was done; the local `origin/master` ref is stale at `09596f3`. Re-verify before relying on it (OPEN-8).
- No licence file (verified locally). `~/niri-monochrome` (an old copy) no longer exists.
- Size: 428 tracked files, 8,798 QML/JS lines:
  - `components/` 44 files, `services/` 23, 15 `selftest-*.qml`, `tests/` 8, `examples/` 22, `legacy/` 13;
  - `docs/` 287 files, mostly evidence;
  - demo media `docs/media/niri-monochrome-demo.mp4` (10,028,758 bytes) and `.webp` (3,451,256 bytes).
- Tests (archived; not re-run):
  - `deployed-validate.log`: 15 QML RESULT lines summing to 176, plus helper 9/9 and fixture 6/6 = **191** passes. `deployed-ipc.log`: 16/16. Together **207**.
  - `pipewire.log`: **24/24** PipeWire passes.
  - The 14 lines matching "fail" in `deployed-validate.log` are 9 portal-registration warnings and 5 PASS lines whose test names contain the word. None is a failed result.
  - The working tree adds 2 niri checks (18); they are unverified at runtime.
  - Tests were not re-run in Task 1: they would start a second shell on the live session, and the working tree is dirty.
- Lock: Quickshell `WlSessionLock` (ext-session-lock-v1) plus `PamContext` using `/etc/pam.d/login`. The external helper `niri-lock` checks success with `pgrep` and falls back to `swaylock -f`.
- Installer `scripts/install.sh`: `--check`, `--dry-run`, timestamped `.bak-*` backups, copies `examples/` into `~/.config` and `~/.local/bin`, and does not touch the shell's own `config.json`.

### QML shell baseline

**MEASURED**, uncontrolled (user active, shell idle). Evidence: `qml-shell-baseline-60s.txt` (21:45, a 60 s sample, 17 minutes after boot) and `qml-shell-mappings.txt` (22:34, one sample).

| Metric | 21:45 | 22:34 |
|---|---|---|
| `qs` RSS | 254.1 MiB (RssAnon 90.2, RssFile 163.9) | 196.3 MiB |
| `qs` PSS | 142.5 MiB | 95.9 MiB |
| Anonymous (heap, stack, anon maps) | 90.2 MiB | 57.0 MiB |
| Threads / fds | 25 / 67 | not sampled |
| Child `nmcli monitor` | RSS 12.3 MiB, PSS 3.1 MiB | not sampled |
| Tree PSS | 145.6 MiB | not sampled |
| CPU | 0.033 % of one core over 60.2 s (2 ticks; resolution ±0.017 %) | not sampled |
| Context switches | 0.95 voluntary/s, 0.10 involuntary/s | not sampled |
| GPU (i915) | drm-total 76.1 MiB, drm-resident 31.9 MiB | not sampled |

- The QML shell's PSS changed by about 47 MiB within an hour. Any comparison therefore needs repeated, controlled samples (PERFORMANCE.md method).
- Mappings in `qs` at 22:34 (RSS / PSS, MiB): NVIDIA EGL vendor libraries 33.1 / 6.6; libLLVM 22.6 / 3.8; libgallium 12.6 / 2.9; Qt6 19.2 / 11.5; fonts 4.5 / 1.3; other file-backed 42.4 / 8.7.
- Historical reports in the QML repository give RSS 182.7–224.4 MiB, measured by different methods (`peer-codex-qml-audit.md`). Source-03 quotes "approximately 222 MiB".

### Native memory floor

All runs use Intel iris (`renderD128`), surfaceless, with nothing mapped on screen. Values are in MiB.

**MEASURED** with `mem_floor.c`, 3 runs each. Evidence: `memory-floor.txt` (default glvnd vendor order) and `glvnd-pinning-floor.txt` (vendor pinned to Mesa with `__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json`).

| Stage | Default order: RSS / anon / PSS | Pinned to Mesa: RSS / anon / PSS |
|---|---|---|
| `eglInitialize` | 79.0–79.2 / 11.9 / 22.1 | 39.2 / 5.0 / 9.7 |
| GLES3 context current | 82.9–83.1 / 13.9 / 24.4 | 43.0 / 7.1 / 12.0 |
| + 2 FBOs + one shader program | 92.9–93.2 / 19.9 / 31.1 | 53.1–53.2 / 13.0 / 18.6–18.7 |
| + fontconfig, FreeType (95 glyphs), HarfBuzz | 100.4–100.6 / 21.1 / 32.5 | 60.2–60.6 / 14.2 / 20.1 |
| llvmpipe, final stage (1 run) | 75.5 / 24.8 / 36.6 | — |

- Pinning saves **40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS** at the final stage. Rendering stays on Mesa iris either way.
- Top mappings at the context stage with the default order (RSS / PSS): `libnvidia-gpucomp` 29.6 / 7.4; `libLLVM` 24.1 / 4.7; `libgallium` 7.8 / 2.6; `libnvidia-eglcore` 6.7 / 2.5.
- glvnd loads the NVIDIA EGL vendor first (`10_nvidia.json`). The probe kept no `/dev/nvidia*` fds open, only `renderD128`.

**MEASURED** with `render_path_floor.c`, 3 runs each. It adds the planned text stack (Pango/cairo). Evidence: `render-path-floor.txt`.

| Path, final stage | RSS | PSS | USS |
|---|---|---|---|
| CPU raster: 2×2 memfd buffers (bar 1920×48, panel 800×600), cairo/pixman, Pango with a Latin line and a fallback line (Romanian, Greek, Cyrillic, CJK, emoji) | 29.7–30.0 | 12.1–12.2 | 10.1–10.2 |
| GLES3 pinned to Mesa: 2 FBOs, one program and one draw, the same Pango text uploaded as a texture | 75.3–75.7 | 26.1 | 18.7 |

- The CPU-raster buffers count fully in this probe; a real `wl_shm` client shares them with the compositor.
- The fallback line alone adds about 7.6 MiB RSS and 3.4 MiB PSS, mostly file-backed font pages.
- Compiling and linking the first shader program adds about 6 MiB anon on iris (compiler initialisation; later programs not measured).
- **ESTIMATE**, not measured: the GLES path with the default vendor order would be about 115 MiB RSS / 38 MiB PSS (the pinned value plus the measured pinning delta).
- During all CPU-raster and pinned runs the dGPU stayed `suspended`; its `runtime_active_time` stayed at 111,006 ms.

Consequences for the spec's idle RSS targets (source-03 §9: Lite 45, Balanced 60, Ultra 80 MiB):

- No GLES path meets Lite or Balanced on this machine. The pinned floor is already 75 MiB before any shell code.
- Ultra leaves about 4 MiB of headroom with pinning, and is missed without it.
- Only the CPU-raster path leaves room for Lite (about 15 MiB) and Balanced (about 30 MiB).

### EGL/GLES

**VERIFIED** with `egl_probe.c` (`egl-gles-probe.txt`):

- EGL 1.5 Mesa, device `card1`/`renderD128`.
- GLES 3.2 "Mesa Intel(R) Graphics (RPL-S)", Mesa 26.2.8, GLSL ES 3.20.
- max texture 16384, 168 GL extensions.
- Present: `KHR_surfaceless_context`, `KHR_no_config_context`, `EXT_buffer_age`, `KHR_partial_update`, `EXT/KHR_swap_buffers_with_damage`, `EXT_present_opaque`, `EXT_image_dma_buf_import(_modifiers)`, `KHR_fence_sync`, `ANDROID_native_fence_sync`, `IMG_context_priority`, `EXT_create_context_robustness`, `KHR_create_context_no_error`, `KHR_gl_colorspace`; client extensions `EXT_device_enumeration` and `EXT_device_query`.
- GL: `EXT_texture_format_BGRA8888`, `OES_EGL_image(_external)`, `EXT_buffer_storage`, `KHR_debug`, `EXT_disjoint_timer_query`, `KHR_parallel_shader_compile`, `EXT_shader_framebuffer_fetch`, `KHR_robustness`.
- Timing (not a controlled benchmark): `wl_display_connect` + `eglInitialize` took 30.9 and 34.2 ms with the default vendor order (`egl-gles-probe.txt`, `glvnd-pinning-floor.txt`). Pinned to Mesa it took 17.0–33.5 ms over 7 runs (`glvnd-pinning-floor.txt`, `render-path-floor.txt`); the slow values were first runs after a rebuild. Context creation took 1.5–2.4 ms.
- llvmpipe (LLVM 23.1.5) gives GLES 3.2 for tests; `eglInitialize` 18.4 ms, context 12.4 ms.

### Wayland (niri 26.04)

**VERIFIED** with `wl_globals.py`: 45 globals, 44 interfaces. Advertised:

| Area | Globals |
|---|---|
| Core | `wl_compositor` v6, `wl_shm` v2, `wl_seat` v9, `wl_output` v4 |
| Shells and surfaces | `xdg_wm_base` v7, `zwlr_layer_shell_v1` v5, `ext_session_lock_manager_v1` v1, `wp_fractional_scale_manager_v1` v1, `wp_viewporter` v1, `zxdg_output_manager_v1` v3, `xdg_activation_v1` v1 |
| Buffers, timing, cursor | `zwp_linux_dmabuf_v1` v5, `wp_presentation` v2 (clock `CLOCK_MONOTONIC`), `wp_cursor_shape_manager_v1` v2 |
| Effects and idle | `ext_background_effect_manager_v1` v1, `ext_idle_notifier_v1` v2, `zwp_idle_inhibit_manager_v1` v1 |
| Clipboard | `ext_data_control_manager_v1` v1, `zwlr_data_control_manager_v1` v2 |
| Toplevels and workspaces | `ext_foreign_toplevel_list_v1` v1, `zwlr_foreign_toplevel_manager_v1` v3, `ext_workspace_manager_v1` v1 |
| Output control and capture | `zwlr_gamma_control_manager_v1` v1, `zwlr_output_manager_v1` v4, `zwlr_screencopy_manager_v1` v3 |
| Input | `zwp_text_input_manager_v3` v1, `zwp_input_method_manager_v2` v1, `zwp_pointer_constraints_v1`, `zwp_relative_pointer_manager_v1`, `zwp_tablet_manager_v2` |
| Other | `wp_security_context_manager_v1` v1, `wp_drm_lease_device_v1` ×2 |

**Not** advertised: `wp_single_pixel_buffer_manager_v1`, `wp_alpha_modifier_v1`, colour management, `wp_fifo`/`wp_commit_timing`, tearing control, `xdg_toplevel_icon`, `zwlr_output_power_manager_v1`.

The dmabuf default feedback main device is 226:128 (`renderD128`): one tranche, 236 formats.

### niri IPC

**VERIFIED**:

- `niri msg` requests: outputs, workspaces, windows, layers, keyboard-layouts, focused-output, focused-window, pick-window, pick-color, action, output, event-stream, version, request-error, overview-state, casts.
- The event-stream initial burst contains `CastsChanged`, `ConfigLoaded`, `KeyboardLayoutsChanged`, `OverviewOpenedOrClosed`, `WindowsChanged`, `WorkspacesChanged` (`environment-snapshot.txt`). The stream has no end-of-snapshot marker, and outputs are **not** in it.
- The `niri-ipc` crate is GPL-3.0-or-later; the niri repository reports GPL-3.0 (`public-repo-metadata.txt`).
- Installed niri 26.04 (RPM). The latest upstream release is v26.04, published 2026-04-25 (`public-repo-metadata.txt`).
- niri has no headless mode. Nested use runs it as a window, without `--session` (`niri --help`).
- Current layer surfaces: `nm-wallpaper` (background), `nm-bar` (top), `nm-dock-trigger` (overlay).

### Hardware

**VERIFIED** (`environment-snapshot.txt`, `cpu-memory-storage.txt`, `gpu-power-and-processes.txt`, `backlight-logind.txt`):

| Item | Value |
|---|---|
| Machine | Lenovo LOQ 15IRX10 (83JE), BIOS R3CN44WW |
| CPU | i7-13650HX, 14 cores / 20 threads, 6P + 8E; max frequency 4 logical CPUs at 4.9 GHz, 8 at 4.7 GHz, 8 at 3.6 GHz; glibc-hwcaps x86-64-v3 supported, v4 not; no AVX-512 |
| RAM | 15.3 GiB (MemTotal 16,056,772 kB), plus zram 15.3 GiB |
| Storage | NVMe WD PC SN5000S 1 TB (953.9 GiB), btrfs, 544 GiB free |
| iGPU | Intel Raptor Lake-S UHD [8086:a78b] (i915; `xe` loaded, unbound) |
| dGPU | NVIDIA GB206M RTX 5060 Max-Q/Mobile [10de:2d59], nvidia 620.73.04 (akmod), `nvidia_drm` modeset=Y, fbdev=Y |
| DRM nodes | `card0`/`renderD129` = NVIDIA (eDP-2 and HDMI-A-3 connectors); `card1`/`renderD128` = Intel (eDP-1 connected) |
| dGPU power | RTD3 "Enabled (fine-grained)". At 21:45 the dGPU was active (D0) while niri held `card0`, `renderD129` and `/dev/nvidia*`. At 22:23 and 22:29 it was `suspended` although niri still held 12× `/dev/nvidia0`, 4× `nvidiactl`, 2× `nvidia-modeset`, `card0` and 2× `renderD129`. Since boot it had been active 111 s and suspended 3,532 s. **Holding the nodes does not prevent runtime suspend**; the 21:45 state was transient (cause not determined). `qs` holds only `renderD128`. |
| Backlight | `nvidia_wmi_ec_backlight`, type `firmware`, max 800. No `intel_backlight`. |
| Display | eDP-1 AUO 0x7EAD, 340×190 mm, 1920×1080 @ 144.001 Hz (60 Hz available), scale 1.0, VRR capable but off |
| Power | AC online, battery 99 % |

### Software

**VERIFIED**:

- Fedora 45 Workstation, kernel 7.3.6-300.fc45.
- Graphics: Mesa 26.2.8, libglvnd 1.7.0, egl-wayland 1.1.24, egl-wayland2 1.0.2.
- Session stack: PipeWire 1.6.12, WirePlumber 0.5.19, systemd 262.2, dbus-broker 37, NetworkManager 1.58.1, BlueZ 5.88, UPower 1.91.5, tuned-ppd 2.29.0 (no power-profiles-daemon), quickshell 0.2.1^git20260209.dacfa9d, swaylock 1.8.6 (supports `-R/--ready-fd` and `-f/--daemonize`; `swaylock-options.txt`).
- Toolchain: GCC 16.2.1, Clang/LLVM 23.1.6, CMake 4.3.0, Ninja 1.13.2, Meson 1.12.1, clang-tidy/clang-format 23.1.6, cppcheck, gdb, valgrind, compiler-rt.
- **Missing** from the toolchain: GCC sanitizer runtimes, perf, heaptrack, ccache, mold, lld.
- Development packages installed: only `libglvnd-devel` (pkg-config `egl` 1.5, `glesv2` 3.2), `libdrm-devel` and xcb. Every other Phase 1–2 development package is missing. All are available in the Fedora 45 repositories except the items listed as not packaged below (`fedora45-dev-packages.txt`).
- Fedora 45 notes:
  - `catch-devel` 3.16.0 is Catch2 v3; `catch2-devel` 2.13.10 is v2 and **must not be used**.
  - Not packaged: `wuffs-devel`, `include-what-you-use`, `tracy`, `resvg-devel`, `mesa-libGLES-devel` (GLES headers come from `libglvnd-devel`).
  - Packaged: `lunasvg-devel` 3.5.0, `plutovg-devel` 1.3.3, `utf8proc-devel` 2.11.3 (`rpm-licences.txt`).
- Arch versions are in `arch-packages.txt`. `lunasvg`, `plutosvg` and `utf8proc` are not in the official repositories.

### D-Bus and session

**VERIFIED**:

- Session bus: `org.freedesktop.Notifications` = mako; `org.kde.StatusNotifierWatcher` = qs; `org.freedesktop.ScreenSaver` = niri; secrets = gnome-keyring; portals gnome+gtk; kdeconnect; blueman.
- System bus: NetworkManager, bluez, UPower, `net.hadess.PowerProfiles` and `org.freedesktop.UPower.PowerProfiles` (both tuned-ppd), switcheroo-control, logind, polkit, Accounts, thermald, rtkit.
- logind: the session object has `SetBrightness(ssu)` (`backlight-logind.txt`). Calling it was not tested, because it changes the display.
- Session processes: mako, swayidle (idle-manager), `wl-paste --watch cliphist store`, nm-applet, blueman-applet, mate-polkit agent.
- niri runs as `niri.service --session`. At 22:29: RSS 193.5 MiB, PSS 106.9 MiB (`gpu-power-and-processes.txt`).
- PSI: unprivileged memory triggers with a 1 s window are rejected (EINVAL); 2 s and 4 s windows are accepted (`psi-unprivileged-triggers.txt`, kernel 7.3.6).

### Licences

**VERIFIED** from RPM metadata (`rpm-licences.txt`: `rpm -q` for installed packages, the dnf cache for the others). The exact SPDX expressions are in the file; short forms:

| Package | Licence |
|---|---|
| libwayland-client | MIT |
| libxkbcommon | MIT AND X11 AND MIT-CMU |
| fontconfig | HPND (plus public-domain and Unicode data) |
| freetype | (FTL OR GPL-2.0-or-later) plus permissive parts |
| harfbuzz | MIT-Modern-Variant |
| pango | LGPL-2.0-or-later |
| cairo | LGPL-2.1-only OR MPL-1.1 |
| pixman | MIT |
| fribidi | LGPL-2.1-or-later |
| systemd-libs | LGPL-2.1-or-later AND MIT |
| pipewire-libs | MIT AND GPL-2.0-or-later AND BSD-2-Clause AND LGPL-2.0-or-later |
| wireplumber-libs | MIT |
| libpng | zlib |
| libjpeg-turbo | Zlib AND BSD-3-Clause AND MIT AND IJG |
| libwebp | Apache-2.0 AND BSD-3-Clause (WebM patent grant) |
| librsvg2 | LGPL-2.1-or-later plus permissive Rust crates |
| libarchive | BSD-2-Clause plus others |
| pam | BSD-3-Clause AND GPL-2.0-or-later |
| glib2 | LGPL-2.1-or-later |
| json (nlohmann) | MIT AND CC0-1.0 |
| catch (Catch2 v3) | BSL-1.0 |
| libqalculate | **GPL-2.0-or-later** |
| lunasvg | MIT |
| plutovg | MIT AND FTL |
| sdbus-cpp | LGPL-2.1-only |
| tomlplusplus | MIT |
| stb_image | MIT OR Unlicense |
| libspng | BSD-2-Clause |
| nanosvg | Zlib |
| utf8proc | MIT AND Unicode-DFS-2015 |
| swaylock | MIT |
| niri | GPL-3.0-or-later (plus bundled crates) |

### Theme sources

**VERIFIED** through the GitHub API (`public-repo-metadata.txt`, 22:34):

| Theme | Source and licence |
|---|---|
| Catppuccin | `catppuccin/palette` MIT (Latte, Frappé, Macchiato, Mocha) |
| Tokyo Night | `enkia/tokyo-night-vscode-theme` MIT (Night, Storm, Light) and `folke/tokyonight.nvim` Apache-2.0 (Night, Storm, Moon, Day) |
| Nord | `nordtheme/nord` MIT (dark only; no official light) |
| Gruvbox | `morhetz/gruvbox`: the API reports no licence (the README states MIT/X11); `gruvbox-community/gruvbox` has an MIT LICENSE |
| Dracula | `dracula/dracula-theme` MIT. Dracula PRO is commercial and must be excluded. A light variant is not verified. |
| Rosé Pine | `rose-pine/palette` MIT (Main, Moon, Dawn) |
| Everforest | `sainnhe/everforest` MIT (dark/light, hard/medium/soft) |
| One Dark / One Light | `atom/one-dark-syntax` and `atom/one-light-syntax` MIT (archived) |
| Kanagawa | `rebelot/kanagawa.nvim` MIT (Wave, Dragon, Lotus) |
| Solarized | `altercation/solarized` MIT (dark/light) |
| Monochrome | Original, from niri-monochrome: bg `#080808`, surface `#141414`, card `#1a1a1a`, line `#292929`, dim `#999999`, fg `#ffffff`, accent `#f5f5f5` |

### Noctalia

**PEER**, spot-checked ✓. Line-level details are in `peer-codex-noctalia-analysis.md`.

- `poll()` main loop with Wayland prepare/read/cancel ✓.
- GLES **2** contexts ✓; full `glClear` + `eglSwapBuffers` with swap interval 0 and no buffer-age damage ✓.
- Text: Pango/Cairo rasterises text runs into textures, with no glyph atlas. The LRU holds 512 entries / 32 MiB and can retain one entry larger than the byte cap ✓.
- Fractional scale through `buffer_scale` 1 + viewport ✓.
- niri: one EventStream connection, backoff 2–30 s ✓. Requests use blocking sockets with a 500 ms timeout per I/O operation, not per request ✓.
- TOML config ✓; Luau plugins are trusted code with a 128 MiB ceiling ✓; sdbus-c++; notification daemon on by default (configurable).
- Size (`noctalia-size.txt`): `src` has 1,228 C/C++ files with 315,826 lines; `lib` (vendored libraries) has 264 files with 137,434 lines. There are 199 files named `*_test.cpp` or `*Test.cpp` and 216 files under test directories.
- Latest release v5.6.0 (2026-11-20), MIT (`public-repo-metadata.txt`).
- Logging: `lib/core/log.{h,cpp}`, 4 levels, log-file rotation.

## 2. Proposed decisions (ADRs), to be challenged

| ADR | Decision | Main alternatives | Verification |
|---|---|---|---|
| 0001 Process model | Modular monolith ([details](#adr-0001-process-model)) | multi-process services; single binary including CLI | Phase 1 gate |
| 0002 Toolchain | C++23; provisional floors GCC ≥ 14, Clang ≥ 18 (validate compiler and standard-library pairs on Fedora and Arch before publishing them); CMake ≥ 3.28 + Ninja; no C++ modules; release ISA x86-64 baseline (no `-march=native`); an x86-64-v3 build is deferred until profiling shows a benefit; no x86 intrinsics in portable paths (ARM64-ready) | Meson (Noctalia uses it); C++20 | CI matrix |
| 0003 Event loop | [Details](#adr-0003-event-loop) | `poll()` (Noctalia); libuv/GLib main loop; a thread per service | loop latency under saturation; idle wakeups |
| 0004 Renderer | [Details](#adr-0004-renderer) | GLES2 (Noctalia); Vulkan; Skia; CPU raster (ADR-0020) | pixel tests; frame times; idle-frame counter = 0 |
| 0005 Text | [Details](#adr-0005-text) | HarfBuzz/FreeType/fribidi/libunibreak by hand (reinvents Unicode layout); text-run textures (Noctalia) | Unicode fixture corpus; atlas memory |
| 0006 Images and SVG | [Details](#adr-0006-images-and-svg) | nanosvg (too limited); decode at full size, then scale | Phase 2 SVG spike; fuzzing; ledger peaks |
| 0007 Config and themes data | [Details](#adr-0007-config-and-themes-data) | TOML (Noctalia; the spec says JSON); YAML | concurrency and fault-injection tests |
| 0008 D-Bus | [Details](#adr-0008-d-bus) | sdbus-c++ (LGPL-2.1-only wrapper; Noctalia); GDBus | private-bus races |
| 0009 Compositor adapter | [Details](#adr-0009-compositor-adapter) | blocking requests on the UI thread (Noctalia); spawning `niri msg` (QML) | fake-server suite; real-niri tier (ADR-0019) |
| 0010 IPC | [Details](#adr-0010-ipc) | D-Bus service `org.jgt.Shell1`; newline-delimited JSON | fuzzing; limit tests; peer-uid tests |
| 0011 Diagnostics | [Details](#adr-0011-diagnostics) | plain stderr logging | private-marker test |
| 0012 Recovery and supervision | [Details](#adr-0012-recovery-and-supervision) | rely on systemd restarts alone | failure injection; TTY recovery |
| 0013 Memory metrics | [Details](#adr-0013-memory-metrics) | redefine the RSS targets as PSS (v1; rejected in review) | matched, repeated benchmarks |
| 0014 Wallpaper path | [Details](#adr-0014-wallpaper-path) | an EGL swapchain per output | both-process memory; repaint tests |
| 0015 Licence | **PROPOSED MIT**, OPEN for the user ([details](#adr-0015-licence)) | GPL-3.0; Apache-2.0 | — |
| 0016 GPU selection | [Details](#adr-0016-gpu-selection) | always pin Mesa; force a device | device-identity check; hybrid tests |
| 0017 Extensions | [Details](#adr-0017-extensions) | native plugins; an embedded VM (Noctalia: Luau) | per-control fixture tests |
| 0018 Theming | [Details](#adr-0018-theming) | per-widget styling | worst-case contrast tests |
| 0019 Build and test | [Details](#adr-0019-build-and-test) | sway-only testing | two test tiers |
| 0020 CPU raster backend for Lite | **Deferred** ([details](#adr-0020-cpu-raster-backend-for-lite-proposed-deferred)) | GLES only | Phase 3 gate |

### ADR-0001 Process model

Modular monolith:

- `jgt-shell`: one process.
- `jgtctl`: does not link the engine or EGL, so it works when graphics fail.
- `jgt-studio`: a separate on-demand app using the engine. It talks to the shell over IPC for live preview, with a timeout and automatic rollback.
- `jgt-lock`: future, separate process, gated.
- `jgt-gpu-probe`: a helper exec'd by Doctor with a timeout, so a driver crash cannot kill the CLI.
- No microservices.

### ADR-0003 Event loop

- One main thread: `epoll` (CLOEXEC), `eventfd` for cross-thread posts, `timerfd` with `CLOCK_MONOTONIC`. The clock display uses `CLOCK_REALTIME` with `TFD_TIMER_CANCEL_ON_SET`. `signalfd` handles INT, TERM, HUP and CHLD.
- Wayland sequence: dispatch_pending → loop prepare_read/dispatch_pending → flush (EAGAIN ⇒ EPOLLOUT) → `epoll_wait` → read_events or cancel_read.
- Integrated sources: sd-bus (`get_fd`/`get_events`/`get_timeout`); PipeWire (`pw_loop_get_fd` + iterate(0)); a GLib `GMainContext` only if the WirePlumber library is adopted; inotify. Each source's dispatch is bounded per loop iteration, so one source cannot starve the others.
- **Lifecycle and critical control work never enters the worker queue.** Output hotplug, surface configure, shutdown, lock and session events run on the loop.
- Worker pool (v2): created lazily, with no threads until the first job. The profile values are **caps** (Lite 2, Balanced 3, Ultra 4), not pre-spawned threads.
- Admission (v2):
  - Two classes: interactive (user-visible: icons for an open view, the wallpaper for an output) and background (thumbnails, prefetch). Queue capacity is 256 jobs, of which 32 are reserved for interactive jobs. Jobs coalesce per key.
  - Every job declares its peak byte cost (for images, from the header: target width × height × 4) and reserves it from the aggregate memory ledger (§3) before admission. A refused reservation returns a typed `OverBudget` error. Background work is dropped or deferred; interactive work waits for capacity and is never silently lost.
  - Each admitted job owns one completion slot reserved at admission, so the completion queue cannot overflow. Results are posted through `eventfd` with generation counters (stale results are dropped on the loop) and cancellation tokens.
- Verification: saturate the queue during output hotplug and shutdown; assert that loop latency (p99 event-to-dispatch) and ledger peaks stay within bounds; count idle wakeups.

### ADR-0004 Renderer

- EGL 1.5 (with 1.4 + `EXT_platform_wayland` fallback) and a **GLES 3.0 baseline** (3.2 verified here). GLES is implemented first, as source-02 §6 requires.
- A narrow `RenderBackend` interface. The scene graph and widgets use no GL types, so a CPU raster backend stays possible (ADR-0020).
- One EGLDisplay and one EGLContext shared across surfaces; one EGLSurface per `wl_surface`.
- Frame pacing: swap interval 0. Frames are requested only when scene state is dirty and are paced by frame callbacks. There is no continuous loop; an idle-frame counter must stay at 0.
- Damage (v2), staged as "where correct and beneficial" (source-02 §6):
  - Always: precise `wl_surface.damage_buffer` regions for the compositor.
  - Phase 2: full repaint of a dirty surface, with no buffer-age reuse.
  - Phase 3: buffer-age repair (`EXT_buffer_age` + `KHR_partial_update` / swap_buffers_with_damage) behind `render.partialRedraw`, default off. It becomes the default only after pixel-comparison tests pass (resize, scale change, buffer age 0 or unknown, mixed 60/144 Hz outputs) **and** a measured GPU-time or power benefit is shown.
- A batched SDF quad pipeline draws rect, rounded rect, border, gradient and shadow. Clipping uses scissor, or stencil for rounded clips. Alpha is premultiplied.
- Programs are pre-linked at startup (`KHR_parallel_shader_compile` where available), so no compile happens during animations. Keep the program count small: the first program alone costs about 6 MiB anon on iris.
- Robustness: reset notification (`EXT_create_context_robustness`); recovery per ADR-0012.
- Background blur is delegated to the compositor (`ext_background_effect_manager_v1`). Other surfaces are never captured.
- Software renderers (llvmpipe, softpipe, swrast) are governed by `graphics.softwareRendering`:
  - `notify` (default): run in forced Lite, raise JGT-GPU-005 (warning, health Degraded), show a persistent bar indicator and one notification, and explain the fix in Doctor. It is never silent.
  - `refuse`: exit with an actionable report (JGT-GPU-005 as an error).
  - `allow`: tests and CI only, with no indicator.
- If EGL initialisation fails, the actionable diagnostic report (source-02 §6) is produced before any fallback.

### ADR-0005 Text

- Pango handles itemisation, bidi, line breaking, ellipsis and fontconfig fallback, and uses HarfBuzz internally.
- Glyphs are rasterised through FreeType/cairo-ft, which covers COLRv1/CBDT colour glyphs, into bounded atlas pages: R8 coverage pages and RGBA colour pages, with LRU eviction per page.
- Fallback fonts load only when a string needs them. Measured: one line of Romanian, Greek, Cyrillic, CJK and emoji added 7.6 MiB RSS / 3.4 MiB PSS, mostly file-backed and reclaimable (`render-path-floor.txt`).
- LGPL libraries are linked dynamically only.
- Claims about colour glyphs, bidi, fallback and fractional scaling are made only after a fixture test passes for each.

### ADR-0006 Images and SVG

- Decoding is asynchronous on workers: libpng (or libspng), libjpeg-turbo, libwebp.
- Images decode to the target size, so peak memory is about the target bytes plus a few rows: JPEG uses scaled IDCT and then a final resample, PNG a streaming row decode with incremental downscaling, WebP its built-in scaling.
- Every decode reserves its peak bytes from the aggregate ledger before it starts (ADR-0003).
- Per-image limits for untrusted images (notification images, MPRIS art, imports): file ≤ 16 MiB, side ≤ 8192 px, decoded ≤ 64 MiB, and never more than the profile's in-flight decode budget (§3).
- SVG sits behind an `SvgRasterizer` interface, with complexity caps (file ≤ 2 MiB, ≤ 20,000 elements, nesting ≤ 64, no external references) and a time budget per icon.
  - Candidate A: **librsvg** (LGPL-2.1-or-later, linked dynamically). It is distro-packaged on Fedora and Arch, its parser is memory-safe (Rust), it is installed here (2.63.4), and its dependencies (cairo, Pango, GLib) are already in the text stack.
  - Candidate B: **lunasvg + plutovg** (MIT). Fedora packages them (3.5.0 / 1.3.3). Arch's official repositories do not, so they would be vendored and pinned there.
  - A Phase 2 spike decides by measured peak PSS, raster fidelity on a fixed icon corpus, and cancellation behaviour under a mixed import workload. On a tie, prefer librsvg for parser safety and packaging.
- Fuzz every decoder entry point. An optional sandboxed decoder helper is considered in Phase 9.

### ADR-0007 Config and themes data

- Versioned JSON with nlohmann/json 3.12. Size limits: config ≤ 1 MiB, theme ≤ 256 KiB. The depth limit is enforced through the SAX parser.
- JSON Schema documents ship in `themes/schemas` and `config/schemas`. Each file carries an integer `schemaVersion`.
- Diagnostics are precise: JSON pointer plus code.
- Writes are atomic: temp file in the same directory, fsync, rename, fsync the directory.
- Concurrency (v2):
  - Every JGT writer (the shell, Studio, `jgtctl`) holds an advisory `flock` on `<config dir>/.lock` for its read-modify-write.
  - It commits only if the on-disk content hash still equals its base hash; otherwise it fails with JGT-CONFIG-004 (conflict).
  - Key-level edits are re-applied to the fresh file automatically; other edits are reported for a retry.
  - External editors take no lock. Their changes arrive through inotify and are validated like any other.
- Backups (v2): 5 rotating backups in `$XDG_STATE_HOME/jgt-shell/backups`. A version becomes **last-known-good** only after it validated, applied, and the shell stayed healthy for 10 s. An invalid original is preserved as `*.invalid-<UTC>`.
- Migrations are pure vN→vN+1 functions with tests.
- Import from niri-monochrome (v2): `jgtctl config import --from niri-monochrome` defaults to `--dry-run`, which shows mapped and unmapped keys. `--apply` writes only JGT's config, with a backup, undone by `jgtctl recovery restore --last-known-good`. QML files are opened read-only, and tests compare their hashes before and after.
- Verification: interleaved writers; process death and ENOSPC injected around write, fsync and rename.

### ADR-0008 D-Bus

- sd-bus (libsystemd), integrated into the epoll loop, with hand-written typed proxies. All calls are asynchronous.
- Name policy:
  - never use `REPLACE_EXISTING`; always `DO_NOT_QUEUE`;
  - the notification server runs only if opted in **and** the name is unowned (mako owns it today);
  - the SNI watcher is acquired only if unowned (`qs` owns it today); otherwise act as host only.
- Verification: simultaneous acquisition and owner churn on a private bus (`dbus-run-session`).

### ADR-0009 Compositor adapter

- A `CompositorAdapter` interface: capabilities, immutable snapshot, typed subscriptions, actions, typed `Result<T, Error>`. Only `NiriAdapter` is implemented; other adapters wait until built-in parity is stable.
- `NiriAdapter` is an independent implementation of the JSON IPC. No `niri-ipc` code is used (GPL-3.0-or-later).
  - One persistent EventStream connection. Short-lived **non-blocking** request connections are driven by the loop: deadline 1 s, reply ≤ 4 MiB, event line ≤ 1 MiB.
  - Snapshot barrier (v2): each connection builds a staging snapshot with generation N+1. It publishes the snapshot atomically once `WorkspacesChanged`, `WindowsChanged` and `KeyboardLayoutsChanged` have arrived. If they have not all arrived within 2 s, it publishes what it has, with per-domain `stale` flags and JGT-NIRI-005 (health Degraded). Models never expose a half-applied burst.
  - Outputs (v2): niri's event stream carries no outputs, so outputs refresh independently. Wayland is authoritative; the niri `Outputs` request runs at connect and on every Wayland output change.
  - Tolerant parsing: unknown fields and events are ignored and logged once at DEBUG. The `Version` request is checked; an unknown major version raises JGT-NIRI-003.
  - Reconnect: backoff 0.5 s → 30 s with ±20 % jitter. Health goes to Recovering, then to Degraded after 5 consecutive failures. Timer retries are bounded (v2.1): after 10 minutes without success (about 25 attempts) they stop, health stays Degraded with JGT-NIRI-001, and a new bounded schedule starts only on an event: the `$NIRI_SOCKET` path reappearing (inotify on its directory), a Wayland output change, or `jgtctl reload`.
    - J0 proposed bounding the attempts. v2 rejected this; v2.1 accepts it in part, because source-00 §14 says "Never retry indefinitely". Event re-arm avoids a manual recovery in the common case.
  - On disconnect, models are marked Unavailable and replaced by the next complete snapshot.
- Verification:
  - fake-server tests (ported from the QML suite's `tests/fake-niri-server.py`): fragmented lines, reordered and missing snapshot events, reconnect storms, hotplug;
  - real-niri contract tests per ADR-0019.

### ADR-0010 IPC

- Socket `$XDG_RUNTIME_DIR/jgt-shell/ipc.sock`; directory 0700, socket 0600.
- `SO_PEERCRED`: the peer uid must equal `getuid()`, otherwise reject with JGT-SEC-001.
- Frames: 4-byte little-endian length + JSON. Request ≤ 64 KiB, response ≤ 1 MiB.
- Handshake (v2): the first frame is `hello {min, max}` for protocol `jgt.ipc.v1`. The server answers with the chosen version or JGT-IPC-003 (incompatible).
- Resource limits (v2):
  - ≤ 16 connections and ≤ 8 in-flight requests per connection;
  - partial-frame deadline 2 s; idle timeout 30 s;
  - a client whose unread output exceeds 1 MiB is disconnected;
  - event subscriptions have a 256-event queue with drop-oldest and an `overflow` marker.

  Doctor queries must stay responsive while another client is stalled.
- Methods (v2) are classified `query`, `action` or `sensitive` (session, power, lock, config apply, extension enable). One `ActionPolicy` checks every invocation path — UI, IPC and keybinding — against the same rules: Safe Mode restrictions, confirmation requirements and rate limits.
- Offline `jgtctl` commands work without the shell.

### ADR-0011 Diagnostics

- Record fields: `ts_mono`, `ts_wall`, `level`, `module`, `code`, `op`, `msg`, allowlisted `fields`, `recovery{attempt,result}`.
- Sinks:
  - journald through `sd_journal_send` (`JGT_MODULE`, `JGT_CODE`, `PRIORITY`);
  - otherwise rotating files `$XDG_STATE_HOME/jgt-shell/logs`, 4 × 5 MiB (≈ 20 MiB, source-00 §16);
  - an in-memory ring ≤ 512 KiB (diagnostic overhead target < 5 MiB).
- Per-(module, code) token-bucket rate limiting; per-module verbosity.
- Privacy (v2):
  - log calls use fixed message templates with allowlisted fields (ids, codes, counts, durations, `app_id`);
  - never logged, at any level: window titles, clipboard content, notification summaries or bodies, credentials, or full paths under `$HOME` (shown as `~`);
  - `jgtctl inspect` may show titles live on the terminal only. They are never written to logs, the ring or support bundles;
  - verification: seed private marker strings into titles, clipboard and notifications, and assert zero hits in the journal, log files, ring and support bundle.
- Health states: Starting, Ready, Degraded, Unavailable, Recovering, Disabled, Failed.
- A stable error catalogue (section 5).

### ADR-0012 Recovery and supervision

- Readiness (v2): `READY=1` (sd_notify) is sent only after Wayland globals are bound, the bar and wallpaper surfaces have committed their first frame, and the IPC socket listens.
- Startup failure (v2): an abnormal exit before READY, or within 30 s after it. The counter lives in `$XDG_STATE_HOME/jgt-shell/startup.json` (atomic write) and resets after 120 s of healthy running.
- Escalation (v2):
  - Failures 1–2: normal restart.
  - After 2 consecutive startup failures, the next start is **Safe Mode**, and is logged as such. Safe Mode means the built-in default config and theme, the Lite profile, no extensions, no optional providers (tray watcher, notification server, visualizer) and a solid-colour wallpaper.
  - If Safe Mode fails too, the shell stops and leaves a recovery note.
  - The user recovers from a terminal or TTY without systemd: `jgtctl doctor`, `jgtctl recovery restore --last-known-good` (the source-00 §13 name), `jgtctl recovery safe-mode --clear`.
- systemd user unit `jgt-shell.service`. It is optional; the QML shell is never replaced automatically.
  - `PartOf`/`After=graphical-session.target`, `Restart=on-failure`, `RestartSec=2`.
  - `StartLimitBurst=3`, `StartLimitIntervalSec=60` (v2.1: source-00 §15's initial policy; the first start counts, so start, one restart and the Safe Mode start fit; v2 had 5 in 120 s without evidence). A fourth start is blocked, and `systemctl --user reset-failed` clears it after repair. Phase 8 fault test: a crash more than 30 s after READY followed by two startup failures within 60 s. If systemd's limit then blocks the Safe Mode start, raise the limit (for example 5 in 120 s) with that evidence.
  - Optional `WatchdogSec=30`, with `sd_notify` sent from the loop only while it is healthy.
  - JGT's own counter, not systemd, decides on Safe Mode.
- Flags: `--safe-mode`, `--no-extensions`, `--no-effects`.
- Crash handlers write only an async-signal-safe marker and re-raise. Dumps go to systemd-coredump. No in-process continuation after SIGSEGV/SIGABRT.
- GPU reset: recreate the context once. A second failure ⇒ exit with JGT-GPU-003.
- Verification: inject failures at startup, after READY and in Safe Mode. Verify each transition and the TTY recovery path in a VM.

### ADR-0013 Memory metrics

- The spec's targets stay **as written, in RSS**, and are always reported with misses shown: idle Lite 45, Balanced 60, Ultra 80 MiB; interactive 80/100/150 MiB.
- Measured floors make these RSS targets unreachable with GLES on this machine (§1 Native memory floor). The pinned GLES floor with text is 75.3–75.7 MiB, and the default vendor order adds about 40 MiB. Only a CPU-raster path (29.7–30.0 MiB) leaves room for Lite and Balanced.
- **Additional** proposed targets, reported alongside RSS:
  - process-tree PSS: the spec's numbers (idle 45/60/80, interactive 80/100/150 MiB);
  - USS (`Private_Clean` + `Private_Dirty`): Lite 30/50, Balanced 40/70, Ultra 60/110 MiB (idle/interactive);
  - GPU memory from DRM fdinfo.
- RSS is also reported relative to a per-machine floor from `jgt-bench floor`.
- Which metric gates Phase 3 is the user's decision (OPEN-5). Recommendation: gate on PSS and USS; keep RSS visible; revisit ADR-0020 if the Lite PSS target is missed.
- Measurement uses matched QML-subset and native workloads and repeated runs: the QML shell's PSS varied by about 47 MiB within an hour. It runs on the reference laptop and a 4 GB iGPU VM (OPEN-6) before any revised numbers are proposed.

### ADR-0014 Wallpaper path

- Decode at output size on a worker (ADR-0006), reserving bytes from the ledger. Wallpaper pixels are budgeted across all outputs.
- Commit once into a `wl_shm` (memfd) buffer on a background layer surface. No EGL swapchain is kept.
- After `wl_buffer.release`, the compositor no longer reads the buffer, so the client may free it; the compositor's own copy then serves repaints.
- The client must be able to rebuild, by re-decoding from the source file, on every configure (size or scale change), output hotplug and compositor restart.
- Whether niri releases shm buffers early is ASSUMPTION A-1, observed in Phase 3. If it does not, the buffer stays (≈ 7.9 MiB per 1080p output).
- Measure both processes (shell PSS plus niri PSS and DRM fdinfo), to show that memory moves rather than disappears.
- Solid colours use a 1×1 shm buffer + viewporter, because single-pixel-buffer is not advertised.
- Transitions are deferred (the spec makes them optional): none in Lite, and a crossfade in Balanced/Ultra only after the base path passes its Phase 3 checks.
- Verification: repaint after release, fractional resize, hotplug, compositor restart, and a corrupt or missing file (fall back to the previous image, then a solid colour).

### ADR-0015 Licence

**PROPOSED MIT**, OPEN for the user.

- LGPL libraries are linked dynamically only.
- GPL code (libqalculate) runs out of process only, through an optional `qalc` provider.
- No niri code.
- Noctalia is inspiration only. Any adapted snippet goes into `THIRD_PARTY_NOTICES` with a commit reference.

### ADR-0016 GPU selection

- Default: the system glvnd vendor order; the Wayland EGL platform selects the device.
  - Never force the dGPU.
  - Never call NVML or nvidia-smi, and never read `/proc/driver/nvidia`.
- After init, compare the EGL device's render node (`EGL_EXT_device_query` + `EGL_DRM_RENDER_NODE_FILE_EXT`; both present here) with the dmabuf feedback main device. A mismatch ⇒ JGT-GPU-004 warning (a cross-GPU copy is likely). There is no automatic override.
- Optional `graphics.eglVendor` = `system` (default) or `mesa`.
  - `mesa` pins the glvnd vendor: `__EGL_VENDOR_LIBRARY_FILENAMES` is set before the first EGL call, or in the unit file.
  - It is allowed only when the main device's kernel driver is Mesa-served (for example i915, xe, amdgpu, radeon, nouveau or virtio_gpu). It is refused with JGT-GPU-006 when the driver is `nvidia`.
  - The variable is **removed from every child environment**, so applications launched from the shell keep the system vendor order and PRIME offload keeps working.
- MEASURED benefit on this laptop:
  - −40.0 MiB RSS, −6.9 MiB anon and −12.4 MiB PSS at the probe's final stage;
  - `eglInitialize` 17.0–33.5 ms pinned, against 30.9–34.2 ms with the default order;
  - the dGPU stayed suspended.
- Default-on is decided in Phase 3. That needs tests with outputs on both GPUs (here eDP-1 is on Intel; HDMI-A-3 and eDP-2 are NVIDIA connectors), across runtime power states, and on NVIDIA-only and AMD machines when available.

### ADR-0017 Extensions

- Stage 1 is declarative only: themes, layouts, widget configs, launcher actions with explicit argv. No native plugins and no scripting VM.
- Stage 2 (providers) is deferred until built-in parity is stable. Providers are separate processes over versioned IPC.
  - The launch argv comes only from trusted user config: a manifest declares, the user approves.
  - Each restriction is claimed only when a fixture test against the denied resource verifies it:
    - bubblewrap: `--unshare-all`, network only if approved, `--die-with-parent`, `--new-session`, read-only system binds, a private `/tmp`, and no inherited fds except the IPC socketpair;
    - Landlock path rules where available;
    - a seccomp deny-list;
    - resource limits through `systemd-run --user --scope` with `MemoryMax`, `CPUQuota` and `TasksMax`.
  - If a control is unavailable, the provider stays disabled unless the user explicitly allows it to run unsandboxed, and the UI marks it so.
- Stage 3 only if justified.

### ADR-0018 Theming

- Semantic tokens; schema `jgt.theme.v1`.
- Built-in themes are immutable; user themes live in `$XDG_DATA_HOME/jgt-shell/themes`.
- `inherits` has depth ≤ 4, with cycle detection.
- Style overlays (Glass, Solid, Flat, Minimal, Rounded) are independent of the colour scheme. The graphics profile gates effects.
- A runtime token diff decides between paint-only and layout invalidation.
- WCAG 2.x contrast: ≥ 4.5:1 for text and ≥ 3:1 for UI.
- Translucent surfaces (v2): the backdrop is unknown, because windows can sit behind the blur. The engine checks the composite against both a black and a white backdrop, and raises the backing alpha, or switches to opaque, until both pass. A wallpaper sample is not accepted as proof.
- Dynamic palettes are optional (source-02 §10) and come late; never in Lite.
- Studio is a separate process.

### ADR-0019 Build and test

- `CMakePresets`: debug, release, relwithdebinfo, asan-ubsan (Clang works now through compiler-rt), tsan, coverage, benchmark.
- Catch2 v3 + CTest with labels: unit, integration, gpu, slow, fuzz, niri-real.
- Tier 1, on every change:
  - a headless compositor (`sway` 1.12; it needs installing, OPEN-7);
  - a fake niri server;
  - a private D-Bus (`dbus-run-session`) and a private PipeWire;
  - llvmpipe.
- Tier 2 (v2) is a release gate with a manual trigger. It runs a real niri, either as an isolated nested instance (niri has no headless mode; nested, it runs as a window without `--session`) or in a VM. It covers layer-shell exclusive zones, focus restoration, mixed-scale outputs (VM), action replies and reconnect. Sway cannot establish niri behaviour, so releases require Tier 2.
- Visual regression: llvmpipe golden images with a tolerance.
- libFuzzer (Clang) for every parser: niri JSON, IPC frames, config/theme, desktop entries, notification markup, image headers, SVG.

### ADR-0020 CPU raster backend for Lite (proposed, deferred)

- Context: the spec's RSS targets for Lite (45) and Balanced (60) are below every measured GLES floor on this machine (`render-path-floor.txt`):

  | Path | RSS | PSS | USS |
  |---|---|---|---|
  | CPU raster (cairo/pixman into `wl_shm`, Pango text) | 29.7–30.0 | 12.1 | 10.1 |
  | GLES pinned to Mesa | 75.3–75.7 | 26.1 | 18.7 |

- Spec: GLES comes first, and there is no second full software renderer "without demonstrated need" (source-02 §6). These numbers are that evidence **only if** the RSS targets gate the project (OPEN-5).
- Decision now: do not implement. Keep `RenderBackend` free of GL types, so the option stays cheap.
- Revisit at the Phase 3 gate if the user keeps RSS gating, or if the native subset misses the Lite PSS target.
- Costs if adopted:
  - a second backend to test (pixel parity, with effects reduced in Lite);
  - compositor-side upload of shm damage;
  - more CPU for animations on large surfaces.

## 3. Profiles and policy (proposals)

### Graphics profiles

| Profile | Selection and effects | Budgets (caps in the aggregate ledger) |
|---|---|---|
| Auto | Lite if MemTotal < 6 GiB, a software renderer (`notify` mode), or max texture < 4096. Otherwise Balanced. **Never** chooses Ultra automatically. | — |
| Lite | No compositor blur requests; simple shadows; reduced animations (≤ 150 ms); no wallpaper transitions; visualizer ≤ 30 fps | textures 16 MiB; atlas ≤ 1 MiB R8 + 2 MiB RGBA; in-flight decode 24 MiB; workers ≤ 2 |
| Balanced | Compositor blur, SDF shadows, crossfade transitions | textures 32 MiB; atlas 2 + 4 MiB; in-flight decode 48 MiB; workers ≤ 3 |
| Ultra | Optional dynamic palettes, richer animations | textures 64 MiB; atlas 4 + 8 MiB; in-flight decode 96 MiB; workers ≤ 4 |
| Custom | Validated overrides | — |

- One aggregate memory ledger (v2) tracks textures, atlases, in-flight decodes, staging uploads and per-output surface buffers (width × height × 4 × buffer count), and reports the total.
- Under pressure it sheds in this order: optional effects → transitions → thumbnails → texture cache → atlas trim. Visual quality can drop on multi-output systems; correctness never does.
- Verification: a 4 GB VM with mixed-scale outputs, wallpaper replacement and an open launcher.

### Energy profiles

- Eco:
  - visualizer off by default;
  - clock seconds off;
  - reduced animations;
  - animation frame cap 60 fps;
  - intervals of **optional polling** (system monitor, weather, update checks) ×4.
- Essential state is event-driven and never slowed: battery critical, notifications, lock and session, the clock minute.
- Frame caps resolve per output: min(output refresh, profile cap), honouring visibility and reduced motion.
- Balanced is the default behaviour. Performance runs animations at each output's refresh rate.
- AC/battery auto-switching is configurable. Default: AC ⇒ Balanced, battery ⇒ Eco.
- JGT **never** changes the system power profile itself; only an explicit Control Center action does.
- Verification: AC changes, suspend/resume, 60/144 Hz outputs; measure wakeups and update latency.

### Memory pressure

- Source: a PSI trigger `some 150000 2000000` on `/proc/pressure/memory`. Unprivileged windows must be multiples of 2 s; a 1 s window is rejected (VERIFIED, `psi-unprivileged-triggers.txt`).
- On a trigger event: enter **Reduce** at once (caches to 50 %, thumbnails dropped, optional effects off), and start sampling `some avg10` at 1 Hz.
- Exit when `avg10` < 2 % for 120 s; sampling then stops. Caches regrow on demand, never by prefetch.
- Fallback without PSI: sample `MemAvailable` every 10 s. Enter below 10 % of MemTotal; exit above 15 %.
- Verification: replay recorded pressure traces through both paths; check entry, exit and the absence of oscillation.

## 4. Product decisions (proposals)

- **Bar.** Top and bottom positions in v1; left and right in Phase 6 layouts. Widget order is configurable per monitor.
- **Lock (v2).**
  - Keep swaylock and the existing `niri-lock` helper during migration.
  - JGT's own lock action spawns swaylock as its child with `--ready-fd` (swaylock 1.8.6) and without `--daemonize`, so readiness is session-specific.
  - No readiness within 3 s, or an early exit ⇒ JGT-SEC-002. A suspend that waits for the lock is then not started.
  - `pgrep` is never accepted as proof.
  - jgt-lock comes only after manual validation in Phase 9, with separate approval.
- **Notifications (v2).**
  - The default is bridge mode with mako: DND, dismissal and history go through `makoctl`, with capability checks. History completeness depends on what mako exposes, and the UI says so.
  - The JGT server (full functionality) is opt-in, and runs only when the name is unowned.
  - Test on a private bus with mako, including an owner restart.
- **Clipboard manager (v2).**
  - Protocols: `ext_data_control_v1`, falling back to `zwlr_data_control` v2.
  - History is memory-only by default; persistence is opt-in.
  - Offers carrying `x-kde-passwordManagerHint: secret` are skipped before any data is read.
  - Limits: text ≤ 1 MiB, image ≤ 8 MiB, ≤ 100 entries, plus a total byte budget (Lite 16, Balanced 32, Ultra 64 MiB). Transfers time out after 2 s.
  - Coexists with cliphist: JGT never re-offers a selection except on an explicit user pick.
- **Calculator.** A built-in bounded arithmetic evaluator, plus an optional out-of-process `qalc` provider.
- **Emoji.** A bundled CLDR annotation data file (Unicode-3.0 licence).
- **Screenshots.** niri actions through the adapter; swappy for editing if installed; argv only.
- **System monitor (v2).**
  - `/proc` sampling only while visible.
  - GPU memory is labelled "JGT (this process)" and comes from its own DRM fdinfo.
  - Host-wide GPU load is shown only from a validated passive source. Here there is none for Intel without privileges, so it shows "unavailable".
  - The dGPU shows only `runtime_status`, which never wakes it.
- **Privacy indicators.**
  - Screencast from niri `CastsChanged` (verified).
  - Microphone and camera from PipeWire capture streams, shown only when reliable.
- **Night light.** External `wlsunset` for parity (as QML); native `zwlr_gamma_control` later.
- **Brightness (v2).**
  - Discover the backlights of the session's seat through sysfs/udev. Here that is `nvidia_wmi_ec_backlight`, type firmware.
  - Set it through logind `Session.SetBrightness` (the method is present; untested here).
  - On denial or absence, show read-only state plus a Doctor explanation.
  - External monitors (DDC/CI) only through a future optional provider.
- **Kept providers.** Idle stays with swayidle; the Polkit agent stays with mate-polkit.
- **Tray.** SNI host, plus watcher only if unowned. Menus use `com.canonical.dbusmenu`.
- **Monitor profiles.** EDID make/model/serial, with connector fallback and twin-EDID handling as in QML.
- **Accessibility.**
  - Keyboard-first operation, visible focus, reduced motion, scalable text, high-contrast variants.
  - No AT-SPI claims.
  - Localisation through gettext (English plus Romanian first).
- **Config migration (v2).** See ADR-0007: dry run by default, and an explicit `--apply` to JGT's config with backup and restore. The QML files are never modified.

## 5. Error catalogue (initial)

One machine-readable catalogue in the repository generates the C++ enum, the Doctor output and the documentation. Each entry has:

- id, area and severity;
- title and impact;
- probable causes, with confidence;
- user action;
- automatic recovery and its outcome;
- documentation anchor.

| Area | Codes |
|---|---|
| CORE | 001 fatal invariant; 002 loop stall (watchdog); 003 resource exhaustion |
| GPU | 001 EGL init failed; 002 GLES 3.0 unavailable; 003 context reset or lost; 004 EGL device ≠ compositor main device; 005 software renderer in use; 006 EGL vendor override refused |
| WAYLAND | 001 connect failed or lost; 002 required protocol missing (layer-shell); 003 optional protocol missing ⇒ degraded; 004 protocol error |
| NIRI | 001 socket unavailable or lost; 002 malformed or oversized message; 003 unknown version or schema drift; 004 action rejected; 005 partial initial snapshot |
| IPC | 001 timeout; 002 rejected by policy; 003 incompatible protocol version; 004 malformed or oversized frame; 005 connection or in-flight limit reached |
| AUDIO | 001 PipeWire unavailable or lost; 002 capture unavailable |
| DBUS | 001 bus unavailable; 002 name conflict (not acquired) |
| CONFIG | 001 invalid, fallback used; 002 write failed (EACCES/ENOSPC/EROFS); 003 migration failed; 004 concurrent modification conflict |
| THEME | 001 invalid, last-known-good used; 002 contrast warning; 003 import rejected |
| IMG | 001 decode failed or file corrupt (fallback used); 002 limit or budget exceeded |
| EXT | 001 extension or provider failed and was isolated; 002 sandbox control unavailable |
| SEC | 001 IPC peer rejected; 002 lock not confirmed (fail closed); 003 unsafe input rejected |
| RES | 001 memory pressure, caches reduced; 002 ledger reservation refused |

`jgtctl` exit codes:

| Code | Meaning |
|---|---|
| 0 | ok |
| 1 | warnings or degraded |
| 2 | errors found |
| 3 | internal failure |
| 4 | shell not running (socket absent or connection refused) |
| 5 | IPC failure: timeout, incompatible version or malformed reply |
| 6 | request rejected by policy |
| 64 | usage |

## 6. Workspace and next task

- **Proposed workspace (NOT created):** `~/Projects/jgt-shell`.
  - Repository `jgt-shell`, branch `main`.
  - The root documents listed in TASK 1 §11, plus `docs/adr`, `docs/schemas`, `docs/reports/TASK-01.md`, and evidence in `docs/reports/evidence/task-01/`.
  - `build/` and `.dev/` (isolated XDG dirs for dev runs) are gitignored and excluded from VS Code watchers. Earlier, VS Code's file watcher used 109k inotify watches.
- **Task 1 drafts** live only in `<scratch>/task01/`. That location is temporary and is lost on reboot, until a workspace is authorized.
- **Pre-rule folder:** `~/Documents/jgt-shell-phase0/` was written during Phase 0, before Task 1 required an authorized workspace. Nothing was added afterwards.

### Open decisions

| ID | Question | Recommendation |
|---|---|---|
| OPEN-1 | Build from scratch, or fork Noctalia? | From scratch, as specified |
| OPEN-2 | Licence | MIT (ADR-0015) |
| OPEN-3 | Workspace | `~/Projects/jgt-shell` |
| OPEN-4 | Package installation (Task 2 list below) | Authorize the minimal list |
| OPEN-5 | Which memory metric gates Phase 3 | PSS + USS gate; RSS always reported; ADR-0020 as a contingency |
| OPEN-6 | Hardware access beyond this laptop | A 4 GB VM now; other hardware Untested |
| OPEN-7 | Headless sway for Tier 1 tests | Yes |
| OPEN-8 | Update the local QML clone (remote reportedly 4 commits ahead) | Not needed; the user's choice |
| OPEN-9 | Fate of `~/Documents/jgt-shell-phase0/` | Move its evidence into the repository once it exists, then delete the folder |

### Task 2 proposal: Phase 1 WP-1.1

- Bootstrap the repository: CMake presets, licence, AGENTS, clang-format/tidy, CI file (not pushed).
- Libraries:
  - `jgt_core`: Result/Error, error codes from the catalogue;
  - `jgt_diagnostics`: logger with templates and allowlisted fields, ring, rate limit, health;
  - `jgt_platform_os`: Fd RAII, EventLoop with epoll/timerfd/eventfd/signalfd, XDG paths, atomic write with flock and base-hash check.
- `jgtctl doctor --json` with environment checks only. It uses no EGL; the GPU probe child comes later.
- Catch2 tests and the sanitizer presets.
- Minimal package request: `catch-devel json-devel libasan libubsan liblsan libtsan`. Wayland packages come in WP-1.2.

## 7. v2 changes and arbitration of the red-team review (J0)

Verdicts: ACCEPTED (changed as proposed), PARTIAL (changed in a different way), REJECTED (kept, with the reason).

v2.1 (2026-12-04, 23:15): the ADR-0009 retry item moved from REJECTED to PARTIAL after a check against source-00 §14. The same check restored source-00 §15's start limit (3 failures in 60 s) in ADR-0012, replacing v2's 5 in 120 s, so that item moved from ACCEPTED to PARTIAL. Totals: 33 items, 29 accepted, 4 partial, 0 rejected.

| J0 item | Verdict | Where |
|---|---|---|
| ADR-0002: validate compiler pairs | ACCEPTED | §2 table |
| ADR-0003: critical admission, reserved completions, byte budgets | ACCEPTED | ADR-0003, §3 ledger |
| ADR-0004: software-rendering inconsistency | PARTIAL. A tri-state setting, default `notify` (visible degraded mode) instead of refusing by default. The spec forbids *silent* enabling, and refusing would leave no shell when the hardware path breaks after a driver update. | ADR-0004, GPU-005 |
| ADR-0004: full redraw first, buffer age after measurement | ACCEPTED | ADR-0004 |
| ADR-0005: gate colour-glyph claims on fixtures | ACCEPTED | ADR-0005 |
| ADR-0006: aggregate bytes, SVG caps, librsvg vs lunasvg | ACCEPTED | ADR-0006 |
| ADR-0007: generation-checked commits; last-known-good after a successful apply | ACCEPTED | ADR-0007, CONFIG-004 |
| ADR-0008: acquisition races | ACCEPTED | ADR-0008 |
| ADR-0009: snapshot barrier, sync deadline, independent outputs | ACCEPTED | ADR-0009, NIRI-005 |
| ADR-0009: bounded retry attempts | PARTIAL (v2.1: time-bounded timer retries plus event re-arm; source-00 §14) | ADR-0009 |
| ADR-0010: version negotiation, limits, per-path action checks | ACCEPTED | ADR-0010, IPC-001..005 |
| ADR-0011: no titles in logs | ACCEPTED | ADR-0011 |
| ADR-0012: readiness, escalation, StartLimit, TTY recovery | PARTIAL (v2.1: readiness, escalation and TTY recovery accepted; start limit kept at source-00 §15's 3 in 60 s, J0's late-crash case becomes a Phase 8 test) | ADR-0012 |
| ADR-0013: keep RSS targets visible; add PSS/USS | ACCEPTED, strengthened by new measurements | ADR-0013, ADR-0020, OPEN-5 |
| ADR-0014: release semantics, rebuild on configure, both-process measurement | ACCEPTED | ADR-0014 |
| ADR-0016: device-identity check, no blind pinning | ACCEPTED. Pinning stays as a guarded opt-in because it is now measured. | ADR-0016, GPU-006 |
| ADR-0017: concrete, tested restrictions; argv from trusted config | ACCEPTED | ADR-0017 |
| ADR-0018: worst-case backdrop contrast | ACCEPTED | ADR-0018 |
| ADR-0019: real-niri release tier | ACCEPTED | ADR-0019 |
| Graphics: aggregate ledger, per-output costs, shed order | ACCEPTED | §3 |
| Energy: multiplier only for optional polling; per-output caps | ACCEPTED | §3 |
| Memory pressure: trigger plus bounded sampling; symmetric fallback | ACCEPTED | §3 |
| Lock: session-specific readiness | ACCEPTED (`--ready-fd` verified in swaylock 1.8.6) | §4 |
| Notifications: capability-dependent bridge | ACCEPTED | §4 |
| Clipboard: total budget, hint checked before read, no automatic re-offer | ACCEPTED | §4 |
| System monitor: honest labels | ACCEPTED | §4 |
| Brightness: discovery and read-only fallback | ACCEPTED | §4 |
| Config migration: explicit apply | ACCEPTED | ADR-0007, §4 |
| Error catalogue fields; IPC failure classes | ACCEPTED | §5 |
| YAGNI: lazy pool; defer v3 builds, transitions, providers, extra adapters | ACCEPTED | ADR-0002, 0003, 0009, 0014, 0017 |
| YAGNI: defer glvnd pinning | PARTIAL. The benefit is now measured; pinning is opt-in only. | ADR-0016 |
| YAGNI: defer dynamic palettes | ACCEPTED: late and optional, as the spec lists them | ADR-0018 |
| Fact-check corrections | ACCEPTED: memory table, EGL timings, Noctalia size, Fedora availability wording; provenance files added | §1 |

New in v2 (not from J0):

- The claim that "niri keeps the dGPU in D0" is withdrawn (§1 Hardware).
- Render-path floor measurement and ADR-0020.
- The second QML shell sample shows a PSS variation of about 47 MiB.
- Theme and release metadata, RPM licences, repository inventory, CPU and storage data are archived as evidence.
- The remote-ahead claim is downgraded to OBSERVED, not archived.
- OPEN-9 (the Phase 0 folder).

### Coverage checklist for the documents (J0 GAPS)

The documents, not this brief, must cover:

- the module dependency DAG, typed UI/service contracts, lifecycle and resource ownership, the widget registry, and shared connections;
- retained update/layout/render phases, virtual lists, xkbcommon and IME, fractional buffer geometry, runtime protocol negotiation, activation, and presentation timing;
- parity rows and acceptance criteria for the dock, launcher, Control Center, MPRIS and on-demand real PCM, wallpaper library, OSD, power confirmations, widgets, and shortcut integration;
- Studio undo/import/export, palette provenance, offline archive validation, typography/layout independence, and preview rollback under concurrent edits;
- redacted support bundle and inspector contracts, PipeWire and corrupt-wallpaper recovery, offline/reproducible packages and installer rollback, fault-injection and hardware matrices, and the Phase 3 migration gate.
