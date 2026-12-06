# JGT Shell dependencies

**Status:** draft for review. Nothing listed here has been installed for JGT; every installation needs explicit authorization (OPEN-4).

Versions are December 2026 evidence snapshots. They describe the available or observed builds and do not establish minimum versions or permanent package pins. `Unknown` identifies a gap in the captured evidence. Fedora licence values below follow the recorded RPM metadata assessment. Review component notices before distribution, especially for composite packages.

## Foundation, graphics and engine

| Dependency and purpose | Use | Fedora 45 | Arch | Fedora RPM licence | Linkage, footprint and alternatives |
|---|---|---|---|---|---|
| CMake, Ninja, GCC/Clang, native build | Required, P1 | `cmake` 4.3.0-7.fc45, `ninja-build` 1.13.2-6.fc45, `gcc` 16.2.1-3.fc45, `clang` 23.1.6-1.fc45 | Versions unknown | Unknown | Build tools only. Meson and C++20 evaluated. |
| nlohmann/json, config, themes and IPC | Required, P1 | `json-devel` 3.12.0-3.fc45 | `nlohmann-json` 3.12.0-3 | MIT | Header-only. Bound parse size and depth. TOML and YAML considered. |
| Catch2 v3 and CTest, test harness | Required for tests, P1 | `catch-devel` 3.16.0-3.fc45 | `catch2` 3.16.1-1 | BSL-1.0 for Catch2 | Test binaries only. Fedora `catch2-devel` 2.13.10-10.fc45 is v2. GoogleTest was considered. |
| Wayland client, EGL integration and protocol XML | Required, P1 | `wayland-devel` 1.26.0-3.fc45, `wayland-protocols-devel` 1.50-1.fc45 | `wayland` 1.26.0-1, `wayland-protocols` 1.50-1 | Wayland MIT. XML package metadata unknown | Dynamic client and Wayland EGL libraries. Generate bindings at build time from reviewed XML, including pinned protocol definitions absent from the system package. X11 is outside the initial target. |
| libxkbcommon, keymaps and keyboard state | Required, P1 | `libxkbcommon-devel` 1.13.1-4.fc45 | `libxkbcommon` 1.13.2-1 | MIT/X11 | Dynamic. Keymap-dependent footprint. Reuse its keyboard model. |
| glvnd EGL/GLES, API headers and dispatch | Required, P1 | `libglvnd-devel` 1:1.7.0-10.fc45 | `libglvnd` 1.7.0-3 | Unknown | Dynamic. Vendor discovery can map multiple drivers. Fedora has no `mesa-libGLES-devel`. `mesa-libEGL-devel` 26.2.8-1.fc45 is available. The selected header source is glvnd. |
| EGL vendor and GLES driver, including test software rendering | Required compatible runtime, P1 | `mesa-dri-drivers` 26.2.8-1.fc45 observed. NVIDIA `xorg-x11-drv-nvidia` 620.73.04-1.fc45 and `egl-wayland` 1.1.24-1.fc45 observed | `mesa` 26.3.1-3. NVIDIA package versions unknown | Unknown | System driver loaded through EGL. Mesa adds substantial graphics mappings on the laptop. NVIDIA is a system vendor path. llvmpipe is the isolated software path. |
| libdrm and GBM, device or buffer tools | Optional candidates, P1/P3 | `libdrm-devel` 2.4.134-2.fc45, `mesa-libgbm-devel` 26.2.8-1.fc45 | `libdrm` version unknown, `mesa` 26.3.1-3 | Unknown | Dynamic if adopted. Prefer Wayland feedback and ordinary EGL surfaces while they meet requirements. No default direct GBM dependency. |
| Fontconfig, font discovery | Required, P2 | `fontconfig-devel` 2.18.3-2.fc45 | `fontconfig` 2.18.4-1 | HPND | Dynamic. Match system fonts and account for font caches in memory and startup. |
| FreeType, glyph rasterization | Required, P2 | `freetype-devel` 2.14.3-3.fc45 | `freetype2` 2.15.0-1 | FTL or GPL-2.0+ | Dynamic under the FTL option. Bound raster and atlas memory. |
| Pango, HarfBuzz and FriBidi, text layout and shaping | Pango required, HarfBuzz and FriBidi via text stack, P2 | `pango-devel` 1.58.2-1.fc45, `harfbuzz-devel` 15.0.0-2.fc45, `fribidi-devel` 1.0.18-1.fc45 | `pango` 1.58.2-1, `harfbuzz` 15.2.0-1, `fribidi` 1.0.18-1 | LGPL-2.0+, MIT-Modern, LGPL-2.1+ respectively | Dynamic. Add direct development dependencies only for direct calls. Pango provides Unicode layout and fallback. Handwritten layout and full text-run textures were evaluated. |
| Cairo, cairo-ft glyph path | Required for chosen text path, P2 | `cairo-devel` 1.18.6-1.fc45 | `cairo` 1.18.6-1 | LGPL-2.1 or MPL-1.1 | Dynamic. Measure cairo-ft raster cost and keep atlases bounded. |
| PNG, JPEG and WebP | Required for chosen formats, P2 | `libpng-devel` 2:1.6.59-1.fc45, `libjpeg-turbo-devel` 3.1.4.1-2.fc45, `libwebp-devel` 1.6.0-4.fc45 | `libpng` 1.6.59-1, `libjpeg-turbo` 3.2.1-1, `libwebp` 1.6.0-2 | zlib, Zlib/BSD-3/IJG, Apache-2.0/BSD-3 respectively | Dynamic. Worker decode with output-size and byte limits, including JPEG scaled IDCT. libspng is the PNG alternative. |
| SVG rasterization behind `SvgRasterizer`: candidate A librsvg, candidate B LunaSVG + PlutoVG | Required, one of the two, P2 | A: `librsvg2` 2.63.4 installed. B: `lunasvg-devel` 3.5.0 and `plutovg-devel` 1.3.3 in the repository | A: `librsvg` 2.63.4-1. B: LunaSVG absent from the official capture; would be vendored and pinned | A: LGPL-2.1-or-later plus permissive Rust crates. B: MIT, and MIT AND FTL | A Phase 2 spike chooses by measured peak PSS, raster fidelity on a fixed icon corpus, and cancellation under a mixed import workload; on a tie, librsvg, for parser safety and packaging ([ADR-0006](docs/adr/0006-images-and-svg.md)). librsvg links dynamically; its cairo, Pango and GLib dependencies are already in the text stack. Fuzz both. NanoSVG evaluated. |

If candidate B is chosen, apply the recorded MIT AND FTL terms to PlutoVG and its bundled material. The Arch snapshot checks `plutosvg`, a separate package, so PlutoVG availability on Arch is unverified.

## Services, optional features and validation tools

| Dependency and purpose | Use | Fedora 45 | Arch | Fedora RPM licence | Linkage, footprint and alternatives |
|---|---|---|---|---|---|
| libsystemd, sd-bus, journal and notification APIs | Required for sd-bus integrations, P4. Journal optional for P1 | `systemd-devel` 262.2-1.fc45 | `systemd-libs` 262.2-1 | LGPL-2.1+ | Dynamic. File diagnostics are available independently. sdbus-c++ and GDBus were evaluated. |
| PipeWire, audio graph and PCM | Required for native audio features, P4 | `pipewire-devel` 1.6.12-1.fc45 | `pipewire` 1.6.12-1 | MIT plus GPL/LGPL parts | Dynamic. Review the exact libraries and distributed modules. Subscribe to graph events and capture only on demand. |
| WirePlumber integration | Evaluated optional client library, P4 | `wireplumber-devel` 0.5.19-1.fc45 | `wireplumber` 0.5.19-1 | MIT | System session manager may run independently. Adopt the dynamic library and GLib loop integration only if required by the audio contract. |
| niri, compositor and JSON IPC | Required for full desktop, P1/P4 | `niri` 26.04-3.fc45 | `niri` 26.04-1 | GPL-3.0-or-later plus permissive crates (`rpm-licences.txt`). The `niri-ipc` crate is GPL-3.0-or-later | External compositor. Implement JSON IPC independently; use no `niri-ipc` code. Fake server for Tier 1 tests, real niri for the Tier 2 release gate. |
| Existing desktop service providers | Feature-dependent, P4–P7 | Observed NetworkManager 1.58.1, BlueZ 5.88, UPower 1.91.5, tuned-ppd 2.29.0 and dbus-broker 37. RPM releases for these services unknown | Versions unknown | Unknown | External services reached through D-Bus. Retain coexistence with mako, tray, clipboard, idle and Polkit providers. Avoid competing service owners. |
| `qalc`, optional calculator provider | Optional, P7 | `libqalculate-devel` 5.11.0-3.fc45 is evidence for the library. The `qalc` executable is absent on the development machine. | `libqalculate` 5.13.2-1 | GPL-2.0+ for the library | Execute `qalc` out of process through explicit argv and bounded I/O. Built-in bounded arithmetic is the default. No development package needed for the provider. |
| Unicode emoji annotations and properties | Vendored build data, P7 | `cldr-emoji-annotation` 49 and `unicode-ucd` 18.0.0 for regeneration | Checked-in table for ordinary builds | Unicode License v3 | Embed English and Romanian annotations and emoji sequences. [Sources and hashes](third_party/unicode-emoji/README.md) |
| libarchive, packaged theme import | Optional candidate, P6 | `libarchive-devel` 3.8.9-2.fc45 | `libarchive` 3.8.11-2 | BSD-2 | Dynamic if adopted. Bound expansion and paths. Plain JSON is the base import path. |
| PAM and existing locker | Required to build the separate native locker, R10. Keep external swaylock during migration | `pam-devel` 1.7.2-4.fc45. `swaylock` 1.8.6 installed, with `--ready-fd` (`swaylock-options.txt`) | `pam` 1.7.3-1, `swaylock` 1.8.6-1 | PAM BSD-3/GPL-2.0+. swaylock MIT | PAM is confined to the separately approved locker, subject to component licence review. Native lock needs Wayland session-lock and manual acceptance. |
| Bubblewrap and libseccomp, provider isolation candidates | Optional, P7/P9 | `bubblewrap` 0.13.1-1.fc45, `libseccomp-devel` 2.6.1-3.fc45 | Versions unknown | Unknown | Bubblewrap runs externally. Dynamic libseccomp if selected. Compare with Landlock and validate actual isolation. |
| Headless Sway, D-Bus launcher and private audio daemon | Required for their CI lanes, P1/P4 | Sway 1.12 identified, RPM release unknown. `dbus-run-session` owner/version unknown. `pipewire` 1.6.12-1.fc45 observed | Sway and D-Bus launcher versions unknown. `pipewire` 1.6.12-1 | Unknown for Sway and D-Bus launcher. PipeWire composite terms above | Test processes only. Sway is the Tier 1 host only; niri behaviour is established by the Tier 2 gate (real niri, nested or in a VM). Weston and Cage were evaluated as test-host alternatives. |
| Sanitizer runtimes, coverage and profiling | Test/tooling only, P1/P3/P9 | `libasan`, `libubsan`, `liblsan`, `libtsan` each 16.2.1-3.fc45. `gcovr` 8.6-3.fc45, `lcov` 2.0-8.fc45, `perf` 7.3.6-300.fc45, `heaptrack` 1.5.0-13.fc45 | `perf` 7.3.7-1, `heaptrack` 1.5.0-11. Other versions unknown | Unknown | Instrumented test builds and external profilers only. Clang compiler-rt is present on the reference machine. Keep profiler overhead out of release comparisons. |
| libFuzzer, llvm-cov and Pillow, parser fuzzing and seed regeneration | Test/tooling only, P9 | `compiler-rt` 23.1.6-1.fc45 (libFuzzer), `llvm` 23.1.6-1.fc45 (`llvm-profdata`, `llvm-cov`), `python3-pillow` 12.3.0-8.fc45 | Versions unknown | Unknown | Only the `fuzz` preset and `scripts/fuzz/` use them. Ordinary builds replay the committed corpus without libFuzzer. Pillow only regenerates the image seeds, which are committed. |

T7a adds no package dependencies. The application scanner uses Linux 5.6+ `openat2` to resolve symlinks inside its filesystem root. It opens each verified regular file through procfs at `/proc/self/fd` so replacing the original path cannot change the opened object.

### Evaluated alternatives

| Candidate | Fedora 45 | Arch | Fedora RPM licence | Disposition |
|---|---|---|---|---|
| libspng | `libspng-devel` 0.7.4-11.fc45 | `libspng` 0.7.4-4 | BSD-2 | Alternative PNG decoder. Evaluate only against measured footprint and fuzz results. |
| librsvg | `librsvg2-devel` 2.63.4-1.fc45 | `librsvg` 2.63.4-1 | LGPL-2.1-or-later plus permissive Rust crates | SVG candidate A; see the SVG row above. |
| NanoSVG | `nanosvg-devel` 20221221-11.fc45 | Unknown | Zlib | Small source option with narrower SVG coverage. |
| PlutoSVG | `plutosvg-devel` 0.0.8-3.fc45 | Absent from official capture | Unknown | Separate SVG option. The selected LunaSVG backend is PlutoVG. |
| stb_image | `stb_image-devel` 2.30^20261009.a7d4c21-7.fc45 | Unknown | MIT/Unlicense | Alternative bundled decoder. Prefer the selected maintained format libraries. |
| sdbus-c++ and GLib | `sdbus-cpp-devel` 2.3.1-3.fc45, `glib2-devel` 2.90.1-1.fc45 | `sdbus-cpp` 2.4.0-1, GLib version unknown | LGPL-2.1-only and LGPL-2.1+ respectively | Dynamic if used. Direct sd-bus is the D-Bus choice. GLib may arrive through the text stack or a future WirePlumber integration. |
| toml++ | `tomlplusplus-devel` 3.4.0-8.fc45 | `tomlplusplus` 3.5.1-1 | MIT | Evaluated configuration alternative. Keep versioned JSON. |
| utf8proc | `utf8proc-devel` 2.11.3 (repository) | Absent from official capture | MIT AND Unicode-DFS-2015 | Candidate for Unicode normalization and case folding in launcher search, only if GLib's functions from the text stack prove insufficient. |

### Theme palette sources (data assets)

Palette redistribution follows the upstream licences. The pinned source inventory records each shipped palette's source file, revision, licence and hash. [Palette source inventory](third_party/theme-palettes/README.md), [ADR-0018](docs/adr/0018-theming.md)

| Theme | Source and licence |
|---|---|
| Catppuccin | `catppuccin/palette` MIT (Latte, Frappé, Macchiato, Mocha) |
| Tokyo Night | `folke/tokyonight.nvim` Apache-2.0 (Night, Storm, Moon, Day) |
| Nord | `nordtheme/nord` MIT (dark only; no official light) |
| Gruvbox | `gruvbox-community/gruvbox` MIT (Dark, Light) |
| Dracula | `dracula/dracula-theme` MIT (Dracula and the official light variant Alucard, **VERIFIED** at pinned revision `f7dd2bb6a8a35637a398e8a8a3a0bab5174aa18d`). |
| Rosé Pine | `rose-pine/palette` MIT (Main, Moon, Dawn) |
| Everforest | `sainnhe/everforest` MIT (dark/light, hard/medium/soft) |
| One Dark / One Light | `atom/one-dark-syntax` and `atom/one-light-syntax` MIT (archived) |
| Kanagawa | `rebelot/kanagawa.nvim` MIT (Wave, Dragon, Lotus) |
| Solarized | `altercation/solarized` MIT (dark/light) |
| Monochrome | Original, from niri-monochrome: bg `#080808`, surface `#141414`, card `#1a1a1a`, line `#292929`, dim `#999999`, fg `#ffffff`, accent `#f5f5f5` |

### Linkage, redistribution and reproducibility

- The project licence is proposed MIT, pending user approval. Link LGPL libraries dynamically and retain applicable notices and redistribution terms. Use GPL providers only as separate processes. Review optional binary redistribution separately. Record the exact licence choice for dual-licensed code.
- Vendor only reviewed components needed for availability or offline builds. Put them under `third_party/` with an exact upstream revision or release, source URL, verified SHA-256, full licence and notices, and a record of local patches. Apply the same provenance rules to protocol XML, CLDR data and shipped theme assets. Keep the undecided SVG hashes open until verified.
- Normal configure, build and test steps perform zero network downloads. Prepare packages and vendored material beforehand. Require offline builds in CI and use `SOURCE_DATE_EPOCH` where supported. Keep Fedora and Arch packaging inputs reproducible and evaluate bit-for-bit results separately.
- Produce a machine-readable SBOM for packaged releases, including shipped binaries, vendored code and data, protocol XML, resolved runtime dependencies, versions, licences and checksums where available. Record build-only and optional external dependencies with their scope. Compare the package manifest and linked objects against the SBOM and keep `THIRD_PARTY_NOTICES` with the release.
- The QML project supplies behavior evidence and has no verified licence. Any approved Noctalia adaptation requires upstream commit attribution in `THIRD_PARTY_NOTICES`.

### Fedora 45 commands for user authorization only

These commands target the Fedora 45 repositories. Package names resolve the authorized transaction at execution time. Review the resolved versions and dependency set against the relevant phase before accepting it.

**WP-1.1** on the audited developer machine, which already has the compilers, CMake, Ninja and Clang compiler-rt:

```sh
pkexec dnf install catch-devel json-devel libasan libubsan liblsan libtsan
```

Challenge: Keep the WP-1.1 transaction minimal. If its logging work requires `sd_journal_send` immediately, `systemd-devel` needs a separately approved transaction. The file/ring logger supports the initial work with the listed packages.

**WP-1.2** for Wayland and EGL, with `libglvnd-devel` already installed on the developer machine. The explicit package makes the command suitable for a clean Fedora 45 environment as well:

```sh
pkexec dnf install wayland-devel wayland-protocols-devel libxkbcommon-devel libglvnd-devel
```

**P1 onward** for isolated compositor integration:

```sh
pkexec dnf install sway mesa-dri-drivers /usr/bin/dbus-run-session
```

The executable path asks DNF to resolve the launcher provider.

**P2** for the selected text and image pipeline:

```sh
pkexec dnf install fontconfig-devel freetype-devel harfbuzz-devel pango-devel cairo-devel libpng-devel libjpeg-turbo-devel libwebp-devel
# Both SVG candidates, for the Phase 2 spike only:
pkexec dnf install librsvg2-devel lunasvg-devel plutovg-devel
```

**P3** for optional profiling, and **P4** for sd-bus and private audio integration:

```sh
pkexec dnf install perf heaptrack
pkexec dnf install systemd-devel pipewire-devel pipewire wireplumber
```

**Conditional later work**, each with its own approval and only if the corresponding feature is selected:

```sh
pkexec dnf install wireplumber-devel
pkexec dnf install libarchive-devel
pkexec dnf install /usr/bin/qalc
pkexec dnf install pam-devel
```

`/usr/bin/qalc` requests the executable provider. Its Fedora owner and version remain open in the captured evidence. The PAM development package transaction is separate from authentication configuration, session changes and locker deployment.

Evidence comes from `fedora45-dev-packages.txt`, `arch-packages.txt`, `environment-snapshot.txt`, `rpm-licences.txt`, `swaylock-options.txt` and `public-repo-metadata.txt`, summarized in `DECISIONS.md` §1.
