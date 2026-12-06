# JGT Shell native architecture

**DECISION (proposed)** applies to the architecture and C++23 contracts in this document. **VERIFIED** identifies inspected evidence or facts carried forward from the decisions brief. **MEASURED** identifies probe results. **PEER** identifies findings from the Noctalia assessment. **ASSUMPTION** identifies a condition the design still needs to test. **OPEN** identifies an unresolved design or validation question.

The specification precedence is `source-03.md` → `source-02.md` → `source-01.md` → `source-00.md`. The Task 1 design and interface sketches remain proposals. The ADRs draw on the lead architect's brief `DECISIONS.md` (version 2.1, in `docs/reports/evidence/task-01/`). Niri is the first supported compositor. JGT Engine is a retained-mode C++23 UI library designed to be shared by the shell and Studio. The initial renderer uses EGL 1.5, or EGL 1.4 with `EXT_platform_wayland`, and a GLES 3.0 baseline. [ADR index](docs/adr/README.md)

- **VERIFIED** On the niri 26.04 development session, the compositor advertised 45 globals across 44 interfaces. Its dmabuf feedback named `226:128` (`renderD128`) as the main device. The EGL probe used that device and reported Mesa Intel GLES 3.2 and a maximum texture side of 16,384. These are development-machine findings. `wayland-globals.txt`, `egl-gles-probe.txt`
- **MEASURED** Memory floors before any shell code, 3 runs each (MiB): GLES3 with fonts 100.4–100.6 RSS / 32.5 PSS with the default glvnd vendor order and 60.2–60.6 / 20.1 pinned to Mesa; GLES3 pinned with Pango text 75.3–75.7 RSS / 26.1 PSS / 18.7 USS; CPU raster with Pango text 29.7–30.0 / 12.1–12.2 / 10.1–10.2. No GLES path meets the Lite (45) or Balanced (60) idle RSS budget on this machine. [ADR-0013](docs/adr/0013-memory-metrics.md) keeps the RSS budgets visible and adds PSS/USS targets; the gating metric is OPEN-5. The scene, widgets and `RenderBackend` interface stay free of GL types so that a CPU raster backend for Lite ([ADR-0020](docs/adr/0020-cpu-raster-backend.md), deferred) remains a contained addition. `memory-floor.txt`, `glvnd-pinning-floor.txt`, `render-path-floor.txt`, [PERFORMANCE.md](PERFORMANCE.md)
- **PEER** Noctalia 5.6.0 demonstrates main-thread Wayland ownership and compositor-paced rendering. The supplied snapshot uses `poll()`, GLES 2 with whole-surface swaps, and blocking sockets for individual niri requests. Local spot checks included the event loop, the GLES backend, and the request path. The archive root names commit `16e4fbe`; its SHA-256 is recorded in `noctalia-16e4fbe.tar.gz.sha256`. JGT’s interfaces and implementation are independent. `peer-codex-noctalia-analysis.md`, local `noctalia-src`, `DECISIONS.md`

## Implementation status (Task 2)

**VERIFIED** The build defines `jgt_core`, `jgt_diagnostics`, `jgt_platform_api`, `jgt_platform_os`, `jgt_platform_wayland`, `jgt_engine`, `jgt_render_gles`, `jgt_config`, `jgt_theme`, `jgt_ipc`, `jgt_compositor_niri` and `jgt_desktop`. The executables are `jgt-shell`, `jgtctl` and `jgt-gpu-probe`, plus the opt-in `jgt_svg_spike` measurement tool. Services, extensions, Studio and the native locker are future targets. [Build definition](CMakeLists.txt), [Task 2 report](docs/reports/TASK-02.md)

- The Engine links `jgt_platform_os` for asynchronous asset work and remains independent of GL, Wayland and niri. Desktop views link `jgt_platform_api` for compositor values and intents. `jgtctl` embeds the theme implementation's objects for offline validation. The GPU probe links Wayland and EGL directly through system packages. [Engine targets](libs/engine/CMakeLists.txt), [Desktop target](modules/CMakeLists.txt), [CLI target](apps/jgtctl/CMakeLists.txt), [Probe target](backends/rendering/gpu-probe/CMakeLists.txt)
- The loop-owned `CompositorAdapter` lives in `compositor_adapter.hpp` beside the value types in `compositor.hpp`. It publishes snapshot and link-status observables. `execute` returns `Result<void>` for admission and invokes a completion with `Result<void>`. `outputsChanged()` and `reconnectNow()` provide explicit recovery inputs. The niri factory takes an explicit socket path in its options. [Compositor port](libs/platform/api/include/jgt/platform/compositor_adapter.hpp), [Niri factory](backends/compositors/niri/include/jgt/niri/niri.hpp)
- The shell's local IPC registers `status` and `quit` in addition to version negotiation. `status` reports lifecycle, niri link and per-output data. `quit` is the allowlisted empty-parameter action. Subscriptions, preview leases and the broader action policy are still sketches. [Shell registration](apps/shell/shell.cpp), [IPC server API](libs/ipc/include/jgt/ipc/ipc.hpp)
- The Wayland bridge currently exposes no dmabuf main-device feedback or output transform mapping. The shell reports `JGT-GPU-006` for `graphics.eglVendor = mesa` and continues with the system EGL vendor order. The benchmark's Mesa pin is applied by its harness. The GLES renderer repaints whole surfaces. `render.partialRedraw` defaults off and can only supply a swap-damage hint today. The CPU raster backend is deferred. [Wayland notes](docs/tasks/P3-NOTES.md), [Shell graphics handling](apps/shell/shell.cpp), [ADR-0020](docs/adr/0020-cpu-raster-backend.md)

## Implementation status (Task 3, in progress)

Package T1, the module framework, is implemented and tested. [Task 3 plan](docs/tasks/TASK-03-PLAN.md)

- **`jgt_core` lifecycle.** `Module`, `ModuleDescriptor`, `HealthReport` and `ModuleRegistry` are in `module.hpp`.
  - The registry runs on the main thread. It sorts the graph topologically in a stable, ID-ordered sequence, deactivates in reverse, and rejects cycles (`JGT-CORE-004`), missing required dependencies (`JGT-CORE-005`) and invalid registrations (`JGT-CORE-006`) before any lifecycle call.
  - A missing required capability, or a required dependency that is not usable, makes a module Unavailable, not Failed. Optional capabilities are never errors.
  - A Failed module gets at most `RestartPolicy::maxAttempts` restarts. Each waits `min(backoff·2ⁿ, maxBackoff)` on the injected clock. After that the module stays Failed until a new activation campaign.
  - `nextDeadline()` and `setChangeHandler()` tell the host when to call `update()`.
  - `snapshot()` reports descriptor, health and resource ownership (bytes, fds, threads and subscriptions) for status and Doctor.
  - `diagnostics::toHealthState` maps the core lifecycle state, so core does not depend on diagnostics.
- **`SubscriptionHub<Topic, Value>`.** Shares one reference-counted upstream per topic. It starts the upstream on the first subscriber and stops it after the last, optionally after a linger timer on the core `EventLoop`.
- **`jgt_services_audio` (T4a).** A replaceable audio backend publishes PipeWire nodes and defaults from `pw-dump` and runs bounded `wpctl` actions. The monitor has a two-second deadline for its first document and for each subsequent document once bytes arrive. Each document is limited to 16 MiB, depth 64 and 262,144 JSON values. A timeout or limit violation invalidates the snapshot and triggers the monitor retry policy. The visualizer subscription starts `pw-cat` capture on demand using the serial of a uniquely named sink and uses an in-tree FFT with the ResourcePolicy frame-rate cap. The backend revalidates the binding on each complete update. Children use the main-loop OS process runner with explicit argv and environment.
- **`ResourcePolicy`.** Implements the profile table and Auto selection below.
  - Pressure hysteresis follows the spec. A PSI trigger enters Reduce at once; the policy leaves Reduce after 120 s of `avg10` below 2%. The MemAvailable fallback enters below 10% and exits above 15%.
  - Consumers registered per `ShedStage` are notified in shed order.
  - Facts arrive as a plain `PolicyFacts` value; the `CapabilityManager` aggregation is not built yet. Energy mode is an input, and Eco limits are not applied yet.
- **`jgt_platform_os` memory pressure.** `MemoryPressureMonitor` arms the PSI trigger `some 150000 2000000` through the loop's `Priority` (`EPOLLPRI`) interest. It samples `avg10` at 1 Hz only while in Reduce. On `EACCES`, `ENOENT` or `EINVAL` it falls back to 10 s MemAvailable sampling. The parsers take string views and are tested on fixtures.
- **`jgt_extensions` (new target, `extensions/`).** Provides `WidgetDescriptor` and `WidgetRegistry`. The registry refuses a widget with a typed reason (unknown widget, unavailable service or capability, or factory failure) before invoking its factory. The `LauncherProvider` interface carries bounded, cancellable, deadline-scoped queries.
- **`jgt_services`.** Connects session and system D-Bus to the core event loop with cancellable calls, typed properties, owner tracking and bounded reconnects. `PowerService` publishes UPower battery data and power-profiles-daemon state independently and changes profiles only through its explicit action.
- **`TrayService` (T3e).** Registers with the current StatusNotifierWatcher and can acquire the name with `DO_NOT_QUEUE` when the embedded watcher is enabled and the name is free. The core event loop tracks up to 64 items and up to eight per verified unique owner. The host examines up to 128 watcher list entries and reserves its item slots for verified owners. The embedded watcher rejects excess item registrations with `org.freedesktop.DBus.Error.LimitsExceeded`. Initial and subsequent property reads share an eight-request burst per owner with one credit replenished every 125 ms. The host coalesces updates and reports `RateLimited` for entries waiting for credit. The current model retains up to 16 MiB of decoded RGBA pixels in total and 2 MiB per owner, shared by item and tooltip pixmaps. If an item would exceed either budget, it keeps its icon names and tooltip text and omits both pixmap arrays. The next refresh can use reclaimed space. Icon theme paths remain text-only. dbusmenu layouts are capped at 500 nodes and depth 8. Gestures and menu clicks use the current item owner and layout token with a caller-provided deadline. [Tray API](services/include/jgt/services/tray.hpp) · [Private-bus fixture](tests/integration/dbus/mock_tray.py)
- **`MediaService` (T3c).** Discovers up to 32 MPRIS players by unique session-bus owner and excludes `playerctld`. It selects the player that most recently started playing, falling back to the most recently changed player when none are playing. Position subscribers share reads capped at 1 Hz per player. `Seeked` and monotonic extrapolation update positions between reads. Transport, seek and volume actions are deadline-bound and checked against current capabilities and track identity. Metadata is bounded and artwork URLs are exposed as text. [Media API](services/include/jgt/services/media.hpp)
- **`NotificationService` (T3d).** The default bridge uses the current notification owner’s Mako control interface for DND and dismiss-all when supported. The opt-in freedesktop 1.2 server requests the name with `DO_NOT_QUEUE` on a dedicated session-bus connection and retries when the incumbent leaves. Its immutable in-memory snapshot holds at most 256 active notifications, including plain-text bodies, bounded RGBA images, unread counts and toast eligibility. Replacement and close are scoped to the sending client, and model actions require a current target and deadline. Zero timeouts and default critical timeouts are sticky. [Notification parity](FEATURE_PARITY.md#existing-qml-behavior)
- **T3b network and Bluetooth.** `NetworkService` publishes NetworkManager radio and connectivity state, the primary connection, devices, and up to 128 access points. It retains raw SSID bytes and displays invalid UTF-8 or embedded NUL as hex. `BluetoothService` publishes up to 16 BlueZ adapters and 256 devices with optional battery levels. Both publish immutable snapshots on the core loop, clear provider data on owner loss, and rebind when the system-bus name returns. Actions validate the current snapshot and carry a deadline. Network actions cover Wi-Fi, saved connections, and scans. Bluetooth actions cover adapter power, paired-device connections, and discovery, with expiry requesting a stop for this client's discovery session. Network secrets agents, password entry, new connections, and Bluetooth pairing agents are outside this package. [Network API](services/include/jgt/services/network.hpp) · [Bluetooth API](services/include/jgt/services/bluetooth.hpp)
- **T6b Control Center, media and volume OSD.** Consumer subscriptions activate the registered power, audio, NetworkManager, BlueZ and MPRIS services. The effective widget order on each output controls audio and media bar demand. `jgtctl control-center toggle` sends `controlCenter.toggle` (the T8a shortcut schema method) with an empty object and returns `open` as a boolean. The panel opens beside the bar on the focused output and closes on Escape or output removal. Volume and mute changes for the current sink refresh a 1.5-second OSD with keyboard interactivity `None` and an empty input region. DND is disabled pending notification host wiring. [View-model tests](tests/unit/desktop/control_center.cpp) · [Private desktop E2E](tests/integration/shell_e2e.py)
- **`jgt_services_launcher` (T7a).** A bounded XDG desktop-entry scan follows symlinks inside an injected filesystem root using Linux `openat2`. The host publishes the completed worker scan with `rescan()`. Search folds ASCII case and binds result IDs to the current index generation. The launcher expands desktop metadata into bounded argv. The calculator filters ordinary launcher text, uses radians and copies results through the host clipboard port. Both providers deliver query and activation completions synchronously on the caller's thread. [Desktop Entry Specification](https://specifications.freedesktop.org/desktop-entry/1.5/exec-variables.html)
- **T7b emoji and window providers.** The emoji provider searches embedded English and Romanian annotations, exposes skin-tone variants, and copies a validated sequence through the clipboard port. The windows provider searches the current compositor snapshot and revalidates the generation and window ID before requesting focus. [Emoji provider](services/launcher/src/emoji.cpp) · [Window provider](services/launcher/src/windows.cpp)
- **T7d launcher, clipboard and emoji pickers.** `launcher.toggle`, `clipboard.toggle` and `emoji.toggle` take an empty object and return `open`. They open one keyboard-on-demand panel on the focused output in Universal, Clipboard or Emoji mode, and the same toggle closes it. The application index is scanned on a worker at first open (F5 rescans), never at startup. Each query asks the applications, calculator, windows and emoji providers with a 20 ms per-provider deadline and an 80 ms overall deadline, at most eight results per provider and 8 KiB of result text, and drops replies from an older query. `AppLauncher` resolves the executable against absolute `PATH` entries and starts it with `posix_spawn` in a new session. The child gets an empty signal mask, default signal dispositions, descriptors from 3 up closed, the entry's working directory and an allowlisted environment, and the shell only reaps it. Terminal entries prepend `launcher.terminal` (a path or an argv) or fail with JGT-LAUNCHUI-002. Clipboard capture runs only with `clipboard.enabled`, skips secret-hinted offers, and persists only with `clipboard.persist`; saves run on a worker and are charged to the image ledger. Status reports modes, index state and counts, never query text, titles, argv, clipboard contents or paths. [Panel](apps/shell/launcher_panel.inc) · [Spawn](apps/shell/app_launcher.cpp) · [View tests](tests/unit/desktop/launcher.cpp) · [E2E](tests/integration/shell_e2e.py) (`launcher_pickers`)
- **T8b theme runtime, Studio and Settings.** The shell subscribes to all `ThemeEngine` token groups and restyles its views on effective theme and accessibility changes. User themes live in `$XDG_DATA_HOME/jgt-shell/themes` and theme state in `$XDG_STATE_HOME/jgt-shell/theme`. Status reports the active theme ID, revision, switch count and live accessibility preferences. Studio previews, applies, cancels and rolls back themes on the main thread through bounded engine operations. The catalogue uses worker key `{0,10}`. Settings loads its model on a worker and transfers ownership to the main thread for staging. The model moves back to a worker for revision-checked commits. Studio opens and commits its own settings model on a worker to persist `general.theme`. Studio and Settings config jobs use keys `{0,11}` and `{0,12}` on the shared worker lane, never the uncancellable lane that SVG rasterization holds. Studio and Settings set a shared cutoff for the primary and backup locks three seconds from job submission. Studio retries its one-key `general.theme` write once after a revision conflict. Settings debounces commits by 400 ms and flushes on panel close. After a conflict it reloads the durable snapshot and replays edits queued during the commit. Studio accepts one file action at a time on worker key `{0,13}`, returns a request number immediately, and reports completion through `studio.file_action`. Import is a dry run unless `install: true` is supplied. Studio sets the install lock deadline three seconds from file-action submission. Through the verified themes directory descriptor, installation holds one lock for the quota scan, cancellation check and atomic publish. The quota is 256 regular JSON files with a scan limited to 512 directory entries. A post-rename sync failure reports `uncertain` with `installed: true` and retains the error code. Installation checks cancellation immediately before rename, and an install error at or after the job deadline reports `uncertain` with `installed: null` and retains the error code unless publication was confirmed. Exports keep the theme namespace in names such as `builtin-nord.json` and `user-custom.json`. Safe Mode starts with the built-in theme without user theme directories or persistence and rejects Studio and Settings IPC actions. [Theme runtime](apps/shell/theme_runtime.inc) · [Studio](apps/shell/studio_panel.inc) · [Settings](apps/shell/settings_panel.inc) · [Style tests](tests/unit/desktop/style.cpp)
- **T8a settings.** `jgt_config` exposes typed setting metadata and monitor-aware snapshot reads. It stages edits and publishes an immutable snapshot after a revision-checked atomic commit. `jgtctl` renders niri bindings as text and previews or explicitly applies bounded QML JSON migration. [Settings and migration contract](docs/schemas/CONFIG_SCHEMA.md#task-3-settings-and-migration)
- **T6a per-output desktop.** Wayland supplies connected outputs and niri supplies EDID fields to the monitor-key resolver. The shell merges sparse overrides before creating each output's bar, dock and wallpaper. The bar instantiates configured widgets through `WidgetRegistry` and reports typed refusals. The privacy widget derives active, hidden or unknown presentation from the cast snapshot. Status publishes connector and key kind. [Desktop implementation](modules/views.cpp) · [Shell implementation](apps/shell/shell.cpp)
- **T6c desktop surfaces.** The notification widget, center and enabled native toasts share a demand-driven service through `SubscriptionHub` and `ModuleRegistry`. The default bridge exposes supported provider controls. The opt-in server supplies unread counts and in-memory history. Each output owns its dock reveal timer, wallpaper selection and optional rotation timer. The dock uses an explicit fullscreen flag when present and stays on the compositor's Top layer. The gallery checks at most 2,048 directory entries, decodes thumbnails on workers under the profile memory ledger and caches them by SHA-256 in XDG cache. Wallpaper selections use the existing shm background path. [Configuration](docs/schemas/CONFIG_SCHEMA.md#defaults-limits-and-runtime-validation) · [Desktop tests](tests/unit/desktop/t6c.cpp) · [Private-bus E2E](tests/integration/shell_e2e.py)
- **`jgt_theme` (T5).** ThemeEngine embeds 32 built-in themes, resolves named component styles, and publishes immutable snapshots with token-group subscriptions. An injected state directory enables checksummed selection and last-known-good recovery. JSON import, deterministic export, preview and single-step rollback share the same validator. Shell state-directory wiring and desktop subscriptions are pending. [Theme API](libs/theme/include/jgt/theme/theme.hpp), [Design system](DESIGN_SYSTEM.md), [Unit tests](tests/unit/theme/theme.cpp)
- **T7c clipboard core.** `ClipboardPort` publishes MIME metadata for the active selection and transfers data through bounded nonblocking Wayland pipes. `ClipboardHistory` supplies an opt-in capture policy, bounded entries, pinning and search. Hosts can load and save private state on a worker when persistence is enabled. The shell and launcher bindings are pending. [Wayland port](libs/platform/wayland/src/clipboard.cpp) · [History model](services/clipboard/include/jgt/clipboard/history.hpp)

## 1. Layers and dependency rules

| Layer | Responsibility | Forbidden dependencies |
|---|---|---|
| Core | Lifecycle, typed state and actions, subscriptions, errors, loop and worker contracts, configuration and resource-policy rules | Engine, desktop components, concrete platform transports, diagnostics sinks |
| Engine | Scene, layout, drawing, shaping, texture and glyph resources, normalized input, focus, animation and controls | Wayland and EGL implementations, niri, service models or transports, Desktop and Extensions |
| Platform | Linux event loop, file descriptors, atomic file operations, XDG paths, hardware facts, Wayland surfaces and input, EGL/GLES and compositor adapter implementations | Desktop and service implementations. Only the GLES implementation depends on the Engine renderer contract |
| Services | Typed models and actions for compositor state, audio, NetworkManager, BlueZ, UPower/logind, MPRIS, SNI, notifications and clipboard | Engine, Desktop and concrete niri implementation. Services take compositor and clipboard ports through injection |
| Desktop | Bar, dock, launcher, Control Center, notifications, wallpaper, settings, OSD and widget composition | Direct access to D-Bus, PipeWire, niri sockets, Wayland objects or EGL |
| Diagnostics | Structured logs, health registry, Doctor data, instrumentation and recovery reporting | Engine and concrete desktop or service implementations. The executable composition root supplies health sources |
| Extensions | Widget and provider registries, declarative layouts and actions, later external provider contracts | Desktop implementations and raw transport handles. The host supplies registered factories and narrow provider ports |

The composition root owns concrete instances and binds implementations to ports. Public headers expose domain values, views, and interfaces. Wayland-generated declarations, EGL/GLES headers, niri JSON, D-Bus types and PipeWire types stay in their owning implementations. The EGL native-window bridge is a Platform header restricted to the renderer and executable composition roots.

### CMake dependency graph

Arrows point from a target to its direct JGT dependencies. Third-party dependencies and generated protocol sources are private implementation details and are omitted. `jgt-lock` is gated future work.

```mermaid
flowchart TD
    shell["jgt-shell"] --> jgt_core & jgt_diagnostics & jgt_platform_api & jgt_platform_os & jgt_engine & jgt_config & jgt_theme & jgt_ipc & jgt_platform_wayland & jgt_render_gles & jgt_compositor_niri & jgt_services & jgt_extensions & jgt_desktop
    ctl["jgtctl"] --> jgt_core & jgt_diagnostics & jgt_config & jgt_ipc & jgt_platform_os
    studio["jgt-studio"] --> jgt_core & jgt_diagnostics & jgt_engine & jgt_config & jgt_theme & jgt_ipc & jgt_platform_wayland & jgt_render_gles
    probe["jgt-gpu-probe"] --> jgt_platform_os & jgt_platform_wayland
    lock["jgt-lock (future)"] --> jgt_core & jgt_diagnostics & jgt_platform_wayland

    jgt_desktop --> jgt_core & jgt_engine & jgt_services & jgt_theme & jgt_extensions
    jgt_render_gles --> jgt_core & jgt_engine & jgt_platform_wayland
    jgt_compositor_niri --> jgt_core & jgt_platform_api & jgt_platform_os
    jgt_services --> jgt_core & jgt_platform_api & jgt_platform_os
    jgt_platform_wayland --> jgt_core & jgt_platform_api & jgt_platform_os
    jgt_config --> jgt_core & jgt_platform_os
    jgt_ipc --> jgt_core & jgt_platform_os
    jgt_diagnostics --> jgt_core
    jgt_platform_api --> jgt_core
    jgt_platform_os --> jgt_core
    jgt_engine --> jgt_core
    jgt_theme --> jgt_core & jgt_platform_os
    jgt_extensions --> jgt_core
```

The adjacency list runs in dependency-first order. Every dependency precedes its consumer, so the graph is acyclic. Engine’s complete JGT dependency closure is `jgt_core`. `jgtctl` has no link path to Engine, Wayland, EGL or niri. Use `PUBLIC` or `INTERFACE` only for dependencies required by exported headers and `PRIVATE` for implementation edges.

| CMake target | Direct dependencies | Narrow public interface |
|---|---|---|
| `jgt_core` | None | `Result`, `Error`, lifecycle, observables, loop and worker ports, resource policy |
| `jgt_diagnostics` | `jgt_core` | `Logger`, `HealthRegistry`, redacted Doctor records |
| `jgt_platform_api` | `jgt_core` | Compositor, output and clipboard ports and values |
| `jgt_platform_os` | `jgt_core` | Linux loop and worker factories, FD ownership, XDG, atomic files, capability aggregation |
| `jgt_engine` | `jgt_core` | Scene and input, layout, renderer, text, textures and timeline interfaces |
| `jgt_config` | `jgt_core`, `jgt_platform_os` | `ConfigStore`, typed snapshots, edits and validation issues |
| `jgt_theme` | `jgt_core`, `jgt_platform_os` | `ThemeEngine`, semantic tokens and change classification |
| `jgt_ipc` | `jgt_core`, `jgt_platform_os` | Versioned client, server and typed method registration |
| `jgt_platform_wayland` | `jgt_core`, `jgt_platform_api`, `jgt_platform_os` | Surface host, output and input publication, clipboard port factory, restricted EGL window bridge |
| `jgt_render_gles` | `jgt_core`, `jgt_engine`, `jgt_platform_wayland` | Backend factory and target attachment |
| `jgt_compositor_niri` | `jgt_core`, `jgt_platform_api`, `jgt_platform_os` | Factory returning a `CompositorAdapter` |
| `jgt_services` | `jgt_core`, `jgt_platform_api`, `jgt_platform_os` | Service model readers and typed action ports |
| `jgt_extensions` | `jgt_core` | Widget descriptors, registry keys, launcher provider interface |
| `jgt_desktop` | `jgt_core`, `jgt_engine`, `jgt_services`, `jgt_theme`, `jgt_extensions` | Desktop assembly and view intents for the shell host |
| `jgt-shell` | `jgt_core`, `jgt_diagnostics`, `jgt_platform_api`, `jgt_platform_os`, `jgt_engine`, `jgt_config`, `jgt_theme`, `jgt_ipc`, `jgt_platform_wayland`, `jgt_render_gles`, `jgt_compositor_niri`, `jgt_services`, `jgt_extensions`, `jgt_desktop` | Executable and IPC service |
| `jgtctl` | `jgt_core`, `jgt_diagnostics`, `jgt_config`, `jgt_ipc`, `jgt_platform_os` | CLI, including offline Doctor and config commands |
| `jgt-studio` | `jgt_core`, `jgt_diagnostics`, `jgt_engine`, `jgt_config`, `jgt_theme`, `jgt_ipc`, `jgt_platform_wayland`, `jgt_render_gles` | On-demand GUI and preview client |
| `jgt-gpu-probe` | `jgt_platform_os`, `jgt_platform_wayland` | Bounded diagnostic subprocess with private EGL/GLES linkage |
| `jgt-lock` | `jgt_core`, `jgt_diagnostics`, `jgt_platform_wayland` | Future standalone locker with private PAM linkage |

### Repository layout

| Paths | Ownership and contents |
|---|---|
| `apps/shell/`, `apps/jgtctl/`, `apps/studio/`, `apps/lock/` | Executable composition roots. Add Studio and the gated locker as their work packages land |
| `backends/rendering/gpu-probe/` | Standalone GPU diagnostics executable |
| `libs/core/`, `libs/engine/`, `libs/platform/` | Core contracts, UI engine, and Platform `api/`, `os/` and `wayland/` implementations |
| `libs/config/`, `libs/theme/`, `libs/diagnostics/`, `libs/ipc/` | Configuration, theme resolution, diagnostics and local IPC |
| `backends/rendering/opengles/`, `backends/compositors/niri/` | GLES renderer and independent niri adapter |
| `modules/`, `services/`, `widgets/`, `extensions/` | Desktop assembly, system integrations, built-in controls/widgets and registries. `modules/` and `widgets/` initially build into `jgt_desktop` |
| `themes/builtin/`, `themes/schemas/`, `config/schemas/`, `protocols/`, `shaders/`, `assets/` | Immutable built-ins, shipped schemas, pinned protocol inputs, shaders and assets. Generate protocol bindings in the build tree |
| `packaging/`, `benchmarks/`, `tests/`, `scripts/`, `docs/`, `third_party/` | Distribution, benchmarks, isolated tests, tooling, architecture and ADRs, and pinned vendor sources and licenses |

Create directories when they gain content. The proposed native workspace is `~/Projects/jgt-shell`, separate from `~/.config/quickshell/niri-monochrome`. The future `jgt-themes` collection is declarative data.

## 2. Process, ownership and data flow

### ADR-0001 · Process model

- `jgt-shell` is a modular monolith. It owns the session’s shell surfaces, services, IPC listener and renderer. Modules share a service connection where applicable.
- `jgtctl` works from a terminal or TTY. Offline Doctor, environment and configuration checks work when the shell is down. Full graphics diagnosis runs `jgt-gpu-probe` as a child with a deadline, bounded output and explicit exit-status reporting. A driver crash in the probe is confined to the child.
- `jgt-studio` is an on-demand app with its own Engine instance and xdg-shell window. The shell grants a bounded preview lease over IPC. It restores the prior committed theme on disconnect, expiry or rollback. Confirmation validates and persists before replacing the committed theme.
- The migration retains the existing lock helper and swaylock. Future `jgt-lock` uses compositor-confirmed session lock and PAM in a separate process, gated on manual validation and explicit deployment approval. Failure to confirm secure locking produces `JGT-SEC-002`. A layer-shell overlay is forbidden as a lock substitute.
- Stage 1 extensions are declarative themes, layouts, built-in widget configuration and explicit-argv actions. Stage 2 introduces separate providers through versioned IPC with user-scope CPU and memory limits. OS-enforced restrictions such as bubblewrap, Landlock or seccomp govern any isolation claim. Executable native plugins and a scripting VM are outside Stage 1.

### ADR-0003 · Thread model

The main thread owns Wayland and EGL objects, scene trees and focus, observable publication, module state, socket protocol state machines, upload and GPU destruction. Long-running parsing, file I/O, image decoding and pure computations run on bounded workers. Workers consume owned inputs and return CPU values. Backend-required PipeWire threads may exchange bounded preallocated data with the main loop. Real-time callbacks perform no blocking, allocation or ordinary logging.

The Linux loop uses close-on-exec `epoll`, `eventfd` for cross-thread posts, monotonic `timerfd` for deadlines, and `signalfd` for `INT`, `TERM`, `HUP` and `CHLD`. Block those signals before starting workers so signal handling stays centralized. A realtime timer armed with `TFD_TIMER_CANCEL_ON_SET` handles clock-display changes. Integrate `inotify`, sd-bus via fd/events/deadline, and PipeWire via `pw_loop_get_fd` and `iterate(0)`. Integrate a GLib context only if the WirePlumber library is adopted.

For Wayland, drain pending events, then repeat prepare-read and pending dispatch until preparation succeeds. Flush before `epoll_wait`. On `EAGAIN`, watch writability until flush succeeds. After a successful preparation, perform exactly one `read_events` or `cancel_read`, including on timeout, interruption, unrelated wakeup and teardown. Resolve the prepared read before running other callbacks that can call Wayland. Dispatch and process frames in bounded batches so a busy source cannot starve the loop.

Resources have one owner, normally represented by values or `std::unique_ptr`. Shared ownership is limited to immutable snapshots and cancellation state with a demonstrated cross-thread lifetime. Main-thread RAII handles unregister or cancel before their owner is destroyed. Registration and request generations reject callbacks queued for removed objects or reused FDs. Shutdown closes admission, invalidates owners and generations, cancels asynchronous work, stops audio producers, and quiesces workers. It then destroys surface GPU resources before their native windows, tears down protocol objects before their connection, and destroys the loop last.

### Typed state and actions

1. A service validates backend data and publishes an immutable revision of a typed model. A disconnect publishes an availability transition and invalidates affected object IDs.
2. Desktop components subscribe to the model they use and project relevant fields into retained scene state. Multiple updates may coalesce before layout.
3. UI events become explicit typed actions sent to the responsible service. It validates capability, current object identity and any required confirmation, then submits the backend request asynchronously.
4. Typed completion reports acceptance, failure or unknown outcome. The authoritative subscribed model reports observed state. For example, a workspace-switch reply completes the request, while the active-workspace indicator updates from the compositor snapshot.

There is no global event bus. Dependencies are constructor inputs. A subscription belongs to a specific observable and has a scoped lifetime.

## 3. C++23 interface contracts

These are header sketches. Domain records and implementation details are abbreviated. `Result<T>` covers operational errors with a stable code and diagnostic-safe context. Asynchronous operations return an immediate admission result and deliver an admitted operation’s terminal result on the main loop while its request handle remains live. Cancellation or owner destruction suppresses delivery. Stale results are discarded before touching consumer state. A timed-out submitted write or remote mutation can have an unknown outcome.

### Event loop, worker pool and typed observable

```cpp
template<class T>
using Result = std::expected<T, Error>;

using MonoTime = std::chrono::steady_clock::time_point;
using Task = std::move_only_function<void()>;
template<class T>
using Completion = std::move_only_function<void(Result<T>)>;

// Move-only RAII registrations. cancel() and destruction are main-thread only.
class WatchHandle;
class TimerHandle;
class RequestHandle;
class Subscription;

class EventLoop {
public:
    Result<WatchHandle> watch(BorrowedFd, ReadyMask,
                             std::move_only_function<void(ReadyMask)>);
    Result<void> modify(const WatchHandle&, ReadyMask);
    Result<TimerHandle> at(MonoTime, Task);
    Result<void> post(Task);                         // thread-safe, bounded
    void signal(ReservedControlChannel) noexcept;    // thread-safe, pre-admitted
    Result<void> run();
    void stop() noexcept;                           // main thread
};

class CancellationToken {
public:
    bool stopRequested() const noexcept;            // any thread
};

struct JobStamp {
    JobKey key;                                     // owner scope + operation
    std::uint64_t generation;
};

class WorkerPool {
public:
    template<class T>
    Result<RequestHandle> submit(
        JobStamp, MonoTime deadline,
        std::move_only_function<Result<T>(CancellationToken)> work,
        Completion<T> complete);

    void invalidate(JobKey) noexcept;                // main thread
    void stopAccepting() noexcept;
};

template<class T>
struct Revision {
    std::uint64_t number;
    Availability availability;
    std::shared_ptr<const T> value;                  // empty if unavailable
};

template<class T>
class Observable {
public:
    Revision<T> snapshot() const;
    Result<Subscription> subscribe(
        std::move_only_function<void(const Revision<T>&)>);
};
```

`watch` borrows the FD. Its owner unregisters before close. A timer can cancel itself. Readiness is an instruction to try non-blocking I/O. `post` exposes overload with a typed error. Critical controls use reserved, pre-admitted signals and authoritative pending state. Repeated wakeups may coalesce while the pending operation remains recorded. A new critical operation that needs a dedicated slot is admitted before its producer starts.

The worker pool is created lazily: no thread exists until the first job, and Lite, Balanced and Ultra cap it at two, three and four workers. The queue has 256 slots, 32 of them reserved for interactive jobs (icons for an open view, an output's wallpaper); background jobs (thumbnails, prefetch) use the rest. Jobs coalesce per key. Every job declares its peak byte cost and reserves it from the aggregate memory ledger before admission; a refused reservation returns a typed `OverBudget` error (JGT-RES-002), background work is dropped or deferred, and interactive work waits and is never silently lost. Each admitted job owns a completion slot reserved at admission, so the completion queue cannot overflow. Lifecycle and critical control work (hotplug, configure, shutdown, lock, session events) never enters the worker queue. Cancellation is cooperative. A replacement, invalidation, timeout or owner stop cancels the relevant token. At delivery the loop checks the owner, key, generation and deadline. It reports a timeout once for a still-current live request and ignores any later completion. Loop callbacks never wait for workers to respond to cancellation. Jobs that call native code without cancellation (SVG rendering) use the Uncancellable lane: at most one such job runs per pool, including one that is past its deadline, and the others wait in the queue while Shared jobs use the remaining workers.

`Observable` is a main-thread read port with an owner-only publisher. A consumer reads and subscribes in one loop turn. Publication delivers committed revisions in order, outside mutations and locks. Callback references are borrowed for the call. A consumer needing a longer lifetime retains the immutable snapshot.

### Lifecycle and health

```cpp
enum class HealthState {
    Starting, Ready, Degraded, Unavailable, Recovering, Disabled, Failed
};

class Module {
public:
    virtual ~Module() = default;
    virtual ModuleDescriptor descriptor() const = 0;
    virtual Result<void> initialize() = 0;
    virtual Result<void> activate() = 0;
    virtual void deactivate() noexcept = 0;
    virtual void shutdown() noexcept = 0;
    virtual const Observable<HealthReport>& health() const = 0;
};

class Logger {
public:
    void write(LogRecord) noexcept;                  // ordinary threads
};

class HealthRegistry {
public:
    Result<Subscription> track(ModuleId, const Observable<HealthReport>&);
    const Observable<HealthSnapshot>& changes() const;
};
```

`ModuleDescriptor` declares ID, configuration schema, dependencies, required and optional capabilities, and owned resource classes. Dependencies are injected. Lifecycle calls run on the main thread. Activation admits startup work, then health reports whether the module becomes Ready. Deactivation cancels requests and polling and releases feature resources. Deactivation and shutdown are idempotent after partial initialization. The registry tracks health through scoped subscriptions and includes operation, code, impact and recovery outcome.

ADR-0011 logs `ts_mono`, `ts_wall`, `level`, `module`, `code`, `op`, `msg`, allowlisted `fields`, and `recovery{attempt,result}`. Levels run from TRACE to FATAL. Apply per-module verbosity and per-`(module, code)` rate limiting. Use journald with `JGT_MODULE`, `JGT_CODE` and `PRIORITY`, or rotate four 5 MiB files. Bound the in-memory ring to 512 KiB. Log calls use fixed message templates with allowlisted fields (ids, codes, counts, durations, `app_id`). Never logged at any level: window titles, clipboard content, notification summaries and bodies, credentials, and full paths under `$HOME` (shown as `~`). `jgtctl inspect` may show titles live on the terminal only. Error codes come from one machine-readable catalogue that generates the C++ enum, Doctor output and documentation. Doctor and support bundles expose local, redacted reports. [Error catalogue](TROUBLESHOOTING.md#error-catalogue)

The developer inspector is opt-in at startup. The private same-UID IPC socket serves bounded, on-demand summaries of render and loop timing, scene geometry and focus, resource use, and recovery. The damage overlay runs on the shell's rendered views. Window titles require an explicit request and a terminal for CLI output. [Developer profiling](docs/DEVELOPMENT-PROFILING.md)

Under ADR-0012, the shell sends `READY=1` after Wayland globals are bound, the bar and wallpaper surfaces have committed their first frame, and the IPC socket listens. An abnormal exit before READY or in the first 30 seconds counts as a startup failure. The first failure selects validated last-known-good config and theme where available. The second selects Safe Mode. Safe Mode uses built-in defaults, a built-in theme, Lite, a solid wallpaper and disabled optional providers. Escalated Safe Mode persists until cleared, and its failure latches exit status 78. An explicit `--safe-mode` start lasts for that start only. A clean exit or 120 seconds of healthy running resets the failure counter. The shell writes private startup state and bounded recovery history under `$XDG_STATE_HOME/jgt-shell`. Fatal signal handlers write a crash marker and re-raise the signal.

The optional systemd user unit follows `graphical-session.target`, waits two seconds before restarting after a failure, and allows three starts in 60 seconds. Its 30-second watchdog receives heartbeats from the main event loop. Direct compositor launches retain recovery and TTY diagnostics through `jgtctl doctor`, `jgtctl recovery restore --last-known-good` and `jgtctl recovery safe-mode --clear`. Restarting the shell leaves the external idle provider and locker unaffected. The shell has no idle inhibitor or session-lock client and draws no lock substitute.

`--no-extensions` keeps the applications launcher and disables window search, calculator, emoji and clipboard history, as well as external providers such as the optional `qalc` subprocess. The extension API currently has no external plug-in loader. `--no-effects` forces reduced motion so scene animations settle immediately. Blur, shadows and the visualizer have no active shell implementation. Safe Mode enables both flags. IPC `status` exposes the effective flags, startup mode and module health.

### Compositor adapter and niri

```cpp
class CompositorAdapter {
public:
    using Completion = std::move_only_function<void(Result<void>)>;

    virtual ~CompositorAdapter() = default;
    virtual const core::Observable<CompositorCapabilities>& capabilities() const = 0;
    virtual const core::Observable<CompositorSnapshot>& state() const = 0;
    virtual const core::Observable<CompositorStatus>& status() const = 0;
    virtual Result<void> execute(CompositorAction, Completion) = 0;
    virtual void outputsChanged() = 0;
    virtual void reconnectNow() = 0;
};

Result<std::unique_ptr<platform::CompositorAdapter>> makeNiriAdapter(
    core::EventLoop&, NiriOptions);
```

The main-thread port exposes typed capabilities, output metadata, workspaces, windows, focus, overview and casts. The focused workspace supplies the focused output name. Actions use typed variants and generation-scoped IDs. Adapter JSON stays private. `NiriAdapter` independently implements the JSON protocol without linking or copying the GPL `niri-ipc` crate.

- Keep one persistent non-blocking `EventStream`. Retain incomplete lines in a bounded buffer. Check the subscription reply and parse complete lines within a per-turn budget. Caps are 1 MiB per event line and 4 MiB per request reply.
- **VERIFIED** The niri 26.04 initial burst contains `CastsChanged`, `ConfigLoaded`, `KeyboardLayoutsChanged`, `OverviewOpenedOrClosed`, `WindowsChanged` and `WorkspacesChanged`. Outputs are absent from this stream. See `DECISIONS.md` §1.
- Short-lived request sockets run non-blocking connect, send, receive and parse under a single one-second deadline. A successful `Version` handshake and observed event domains determine the advertised capabilities. `execute()` rejects unsupported actions locally with `JGT-NIRI-006` and checks generation-scoped IDs. The parser ignores unknown fields and events. Invalid framing, malformed events affecting consistency or oversized input trigger resync. Unknown version or incompatible schema is reported as `JGT-NIRI-003`.
- Each connection stages generation N+1 and publishes it atomically once `WorkspacesChanged`, `WindowsChanged` and `KeyboardLayoutsChanged` have arrived. If the barrier expires after 2 s, the adapter publishes what it has with per-domain stale flags and `JGT-NIRI-005` (Degraded). Overview and casts become fresh on their first valid event and can arrive after Ready. A malformed cast event clears and marks casts stale before the reconnect.
- The shell calls `outputsChanged()` when its Wayland output state changes. The adapter needs only the change signal to refresh niri's `Outputs` metadata and re-arm retries. This keeps Wayland authoritative for output membership, mode and scale and keeps the adapter independent of the Wayland output model. The adapter also requests `Outputs` on connect.
- On loss, mark compositor data Unavailable immediately, invalidate in-flight objects/actions and fail affected requests. Health enters Recovering. Reconnect from 0.5 seconds up to 30 seconds with ±20% jitter; report Degraded after five consecutive failures. Timer retries stop after 10 minutes (source-00 §14: never retry indefinitely); a new bounded schedule starts only when the `$NIRI_SOCKET` path reappears (inotify on its directory), a Wayland output changes, or `jgtctl reload` runs. Cancel timers when disabled or shutting down. Rebuild from the next complete snapshot. An action whose connection failed after submission reports unknown outcome, with no automatic replay.
- The shell can retain Wayland-driven surfaces and independent services during niri IPC loss. Niri-specific controls display their current availability.

Version 2.1 bounds the timer retries to 10 minutes and re-arms them on events, which satisfies `source-00.md` §14. Verify with compositor restart, socket replacement and suspend/resume tests, measuring idle wakeups and recovery latency.

### Wayland surface host

```cpp
struct LayerSurfaceSpec {
    OutputId output;
    Layer layer;
    AnchorSet anchors;
    LogicalSize requestedSize;
    Margins margins;
    ExclusiveZone exclusiveZone;
    std::optional<Edge> exclusiveEdge;
    KeyboardMode keyboard;
    std::string roleNamespace;
};

class LayerSurface {
public:
    virtual ~LayerSurface() = default;
    virtual const Observable<SurfaceState>& state() const = 0;
    virtual Result<void> stage(LayerSurfaceSpec, InputRegion) = 0;
    virtual Result<ConfiguredSurface> acceptConfigure(ConfigureSerial) = 0;
    virtual Result<void> armPresentation(
        SurfaceGeneration, FrameInterest) = 0;
    virtual Result<void> commitShm(ShmBufferLease) = 0;
};

class SurfaceHost {
public:
    virtual ~SurfaceHost() = default;
    virtual const Observable<OutputSnapshot>& outputs() const = 0;
    virtual Result<std::unique_ptr<LayerSurface>> createLayer(LayerSurfaceSpec) = 0;
    virtual Result<std::unique_ptr<ToplevelSurface>> createToplevel(ToplevelSpec) = 0;
};
```

The host owns the display and protocol globals. Surface instances own their protocol roles and leases on the main thread. Desktop emits abstract view intents, and the shell maps them to concrete outputs and roles. A bar typically reserves its edge, a wallpaper uses a background role, and popups and triggers get explicit input regions and keyboard modes.

The bar maps with keyboard interactivity set to `None`. Use `jgtctl bar focus [OUTPUT]` to request `Exclusive` keyboard navigation on one bar, defaulting to the first mapped bar. Use Tab or Shift+Tab to move between controls and Enter or Space to activate. A session expires 10 seconds after the original request or the latest non-repeat key event. Activation, Escape, keyboard leave, an outside press delivered to a shell surface, and output removal release the mode early. A same-bar request returns its output name. A same-bar request and an output switch preserve the session deadline and key history. Each new session or output switch consumes one token from a shell-wide bucket with capacity eight and a refill rate of one token per two seconds on the monotonic clock. If the bucket is empty, the shell returns `JGT-IPC-002` and preserves the current focus.

Through `bar.focus` alone, a same-UID client can hold `Exclusive` focus for at most 10 seconds and must wait 30 seconds after the unattended timeout. During the cooldown the shell rejects `bar.focus` with `JGT-IPC-002`. Niri IPC offers actions to focus windows and workspaces. Wayland layer shell controls layer-surface keyboard interactivity. The virtual-keyboard protocol can inject key events on compositors that expose it to the client.

Wayland delivers presses on other clients' surfaces to those clients. In that case the shell can react to keyboard leave if the compositor sends it. Only a keyboard leave or key that arrives after the current bar's keyboard enter counts. When a bar is focused again right after a release, the compositor's leave for the old session may arrive late, and the shell ignores it. The `status` response reports the mode in each output's `bar_keyboard` field and the remaining cooldown in `bar_focus_cooldown_ms`, with zero when requests can proceed without a cooldown.

The `bar.focus` IPC action accepts an empty object or a single `output` string of 1–255 UTF-8 bytes without NUL. It returns the selected output name or `JGT-IPC-006` when no mapped bar matches.

Create the role once per surface and issue the initial commit without a buffer. Apply size, anchors, margins, exclusive zone and keyboard mode as double-buffered state. Validate protocol support before staging a change. Consume the latest relevant configure, acknowledge its serial before the corresponding buffer commit, and resolve any unspecified dimensions using layout and protocol constraints. `ConfiguredSurface` carries logical size, buffer size, scale and generation. Closing or removing an output invalidates the generation and cancels outstanding callbacks. Reconcile output surfaces idempotently.

The private bridge creates a `wl_egl_window` for a configured GPU surface. Destroy the EGL target before releasing the window and role. Stage the Wayland viewport, regions and feedback before the same commit that presents the buffer. With EGL, the swap supplies that commit. With shm, the host owns attachment and commit and follows `wl_buffer.release` for reuse.

### Renderer, scene, text and textures

```cpp
class RenderBackend {
public:
    virtual ~RenderBackend() = default;
    virtual Result<FramePlan> begin(TargetId, const FrameInput&) = 0;
    virtual Result<void> draw(const FramePlan&, std::span<const DrawCommand>) = 0;
    virtual Result<PresentReceipt> present(FramePlan&&) = 0;
    virtual void abandon(FramePlan&&) noexcept = 0;
    virtual Result<void> rebuild() = 0;
};

class SceneNode {
public:
    virtual ~SceneNode() = default;
    virtual LogicalSize measure(const Constraints&) = 0;
    virtual void arrange(LogicalRect) = 0;
    virtual void emit(DrawList&) const = 0;
    virtual std::optional<Hit> hitTest(LogicalPoint) const = 0;
    void append(std::unique_ptr<SceneNode>);
    std::unique_ptr<SceneNode> detach(NodeId);
    void invalidate(DirtyFlags);
};

class TextShaper {
public:
    Result<ShapedText> shape(const TextRequest&);    // owned layout result
};

class GlyphAtlas {
public:
    Result<GlyphPin> acquire(const GlyphKey&);      // frame-scoped pin
    void setBudget(AtlasByteBudget);
    void invalidate(DeviceGeneration) noexcept;
};

class TextureCache {
public:
    Result<RequestHandle> request(ImageRequest, Completion<TextureId>);
    Result<TexturePin> pin(TextureId);
    Result<void> upload(DecodedImage&&, UploadAllowance&);
    void setBudget(TextureByteBudget);
    void invalidate(DeviceGeneration) noexcept;
};
```

`RenderBackend` and every type it exposes are free of GL and EGL types; only `jgt_render_gles` includes GL headers. A CI dependency check enforces this at the Phase 2 gate, so a CPU raster backend for Lite ([ADR-0020](docs/adr/0020-cpu-raster-backend.md)) stays a contained addition if the Phase 3 gate adopts it. `FrameInput` carries target generation, geometry, logical damage and timing. A `FramePlan` is valid for one target and one frame. Draw commands are borrowed for the call and render receipts describe submission, with actual presentation reported separately. A failed frame invalidates its buffer history. The GLES backend owns one `EGLDisplay`, one context and one EGL surface per GL-backed `wl_surface`; Platform owns their native Wayland windows.

Parents own scene children. Focus, capture, and animations use generation-scoped node IDs and release them on detach. Measure, arrange, hit testing and draw emission use logical geometry. Hit testing follows paint stacking in reverse and respects transforms and clipping. The input dispatcher owns keyboard traversal and pointer focus. Render lists retain required resource pins through submission. Eviction or a GPU reset invalidates resource handles safely.

Pango owns itemization, bidi, line breaking, ellipsis and fallback through Fontconfig and HarfBuzz. FreeType/cairo-ft rasterizes glyphs into R8 coverage or RGBA color pages. Keys include the resolved face, glyph, pixel size and rasterization parameters. Text uses layout metrics independent of atlas residency. Pages evict by LRU once no frame pins them. A cache miss or capacity failure has a bounded fallback and a targeted invalidation on later availability. **OPEN** Validate color glyph handling, including COLRv1 and CBDT, on the selected library versions and Unicode corpus.

Texture requests deduplicate source identity, target size and decode parameters. Workers return decoded CPU pixels, never GL handles. Admission accounts for queued and decoded bytes. GPU budgets include resident and pinned textures. When pinned pages or textures prevent immediate shrinkage, deny new admissions until residency falls below the limit. Cap uploads by bytes and work per frame. Untrusted images have a 16 MiB file limit, an 8,192 px side limit and a 64 MiB decoded limit. Check dimensions and multiplication before allocation. Decode toward target size via libpng or libspng, libjpeg-turbo with scaled IDCT, and libwebp. SVG sits behind an `SvgRasterizer` interface with complexity caps (file ≤ 2 MiB, ≤ 20,000 elements, nesting ≤ 64, no external references) and a time budget per icon. A Phase 2 spike chooses librsvg or LunaSVG + PlutoVG by measured peak PSS, raster fidelity on a fixed icon corpus and cancellation behaviour ([ADR-0006](docs/adr/0006-images-and-svg.md)).

### Theme and configuration

```cpp
class ConfigStore {
public:
    const Observable<ConfigSnapshot>& current() const;
    Result<RequestHandle> reload(Completion<ConfigOutcome>);
    Result<RequestHandle> commit(ConfigEdit, ConfigRevision expected,
                                 Completion<ConfigOutcome>);
};
```

ThemeEngine resolves `jgt.theme.v1` into semantic tokens and named component styles. Its public contract exposes `snapshot()`, `switchTheme()` and group-specific `subscribe()`. Built-ins are immutable. Both theme and style inheritance detect cycles and allow up to four parent edges. Contrast targets are 4.5:1 for text and 3:1 for UI, with tests against both black and white backdrops for translucent surfaces. The planned Glass, Solid, Flat, Minimal and Rounded overlays also depend on graphics capability and resource policy. Optional dynamic palette work is asynchronous and revision-scoped. [Theme API](libs/theme/include/jgt/theme/theme.hpp), [ADR-0018](docs/adr/0018-theming.md)

ADR-0007 uses versioned JSON with nlohmann/json 3.12, an integer `schemaVersion`, a SAX depth bound and size caps of 1 MiB for config and 256 KiB for themes. Diagnostics use JSON Pointer and a stable code. Parse and validate off the loop, serialize edits, and check expected revisions to prevent stale Studio writes. Every JGT writer (shell, Studio, `jgtctl`) holds an advisory `flock` on `<config dir>/.lock` for its read-modify-write and commits only if the on-disk hash still equals its base hash; otherwise it fails with `JGT-CONFIG-004`, re-applies key-level edits automatically and reports the rest. External editors take no lock; their changes arrive through inotify and are validated. Migrations are pure `vN → vN+1` transforms. Write a temporary file in the same directory, `fsync` it, rename and `fsync` the directory. Writers pin that directory with one `O_DIRECTORY|O_NOFOLLOW` descriptor and perform the lock, base read, backup and rename relative to it; archive and backup scans stop after 4,096 entries. Publish durable success only after the final step. If durability becomes uncertain after rename, re-read and reconcile. Keep five backups. A version becomes last-known-good only after it validated, applied and the shell stayed healthy for 10 s. Preserve invalid originals as `*.invalid-<UTC>`. `jgtctl config import --from niri-monochrome` is a dry run by default; only `--apply` writes JGT's config, and QML files are opened read-only.

### Launcher and service actions

```cpp
struct LauncherQuery {
    QueryId id;
    std::string text;
    std::size_t maxResults;
    std::size_t maxResultBytes;
    MonoTime deadline;
};

class LauncherProvider {
public:
    virtual ~LauncherProvider() = default;
    virtual ProviderId id() const noexcept = 0;
    virtual Result<RequestHandle> query(
        LauncherQuery, CancellationToken, Completion<LauncherResults>) = 0;
    virtual Result<RequestHandle> activate(
        LauncherResultId, ActionContext, Completion<ActionReceipt>) = 0;
};
```

The launcher supplies per-provider count and byte caps, an overall result cap and monotonic deadlines. It cancels old queries on text changes and dismiss, drops batches with stale `QueryId`s, and keeps timely results when a provider fails. Providers do non-blocking work or use workers. Activation goes to the originating provider and revalidates the action; destructive or privileged actions require explicit confirmation. External launches take explicit argument vectors. The optional GPL `qalc` integration runs as a subprocess.

Services publish typed data and share long-lived connections. ADR-0008 uses typed sd-bus proxies with `DO_NOT_QUEUE` and no name replacement. Opt-in notification serving requires an unowned name. The default uses the notification bridge and leaves ownership with the existing provider. SNI uses host-only mode when another watcher owns the name. Clipboard history is memory-only by default and coexists with cliphist. Skip offers with the password-manager secret hint before reading any data. Cap history at 100 entries, text at 1 MiB, images at 8 MiB and a total of 16/32/64 MiB (Lite/Balanced/Ultra); transfers time out after 2 s. Never re-offer a selection except on an explicit user pick. Start audio capture and `/proc` sampling only while a feature needs them. Preserve the existing idle, lock and Polkit providers during migration.

### Local IPC

```cpp
class IpcServer {
public:
    Result<void> listen(const RuntimePaths&, MethodTable allowlist);
    void close() noexcept;
};

class IpcMethod {
public:
    virtual ~IpcMethod() = default;
    virtual Result<RequestHandle> invoke(ValidatedParams, PeerContext,
                                         MonoTime deadline,
                                         Completion<IpcResult>) = 0;
};
```

ADR-0010 uses `$XDG_RUNTIME_DIR/jgt-shell/ipc.sock` with directory mode `0700` and socket mode `0600`. Check `SO_PEERCRED` against `getuid()` before accepting a request. Reject foreign peers with `JGT-SEC-001`. Use non-blocking sockets and frames of four little-endian length bytes followed by UTF-8 JSON. Requests are at most 64 KiB and responses at most 1 MiB. Validate the length before allocation, then validate object structure and typed method parameters. The first frame is `hello {min, max}`; the server answers with the chosen version or `JGT-IPC-003`. Limits: 16 connections, 8 in-flight requests per connection (`JGT-IPC-005`), a 2 s partial-frame deadline, a 30 s idle timeout, disconnection above 1 MiB of unread output, and 256-event subscription queues with drop-oldest and an `overflow` marker. Doctor queries stay responsive while another client stalls. Close slow or malformed sessions (`JGT-IPC-004`) and cancel their work and preview leases. Only allowlisted methods reach handlers. Methods are classified `query`, `action` or `sensitive` (session, power, lock, config apply, extension enable). One `ActionPolicy` checks every invocation path, whether UI, IPC or keybinding, against the same Safe Mode restrictions, confirmation rules and rate limits; a rejection is `JGT-IPC-002`. `jgtctl` maps failures to exit codes 0–6 and 64 ([TROUBLESHOOTING.md](TROUBLESHOOTING.md)).

The following `jgt.ipc.v1` JSON payloads illustrate a status call, its response, and an unavailable module call. Each line is a separate framed payload. Method names and response fields shown here are proposed wire contracts.

```json
{"id":7,"method":"status","params":{}}
{"id":7,"result":{"state":"Ready"}}
{"id":8,"method":"status","params":{"module":"niri"}}
{"id":8,"error":{"code":"JGT-NIRI-001","message":"Compositor IPC unavailable","retryable":true}}
```

### Capabilities and resource policy

```cpp
class CapabilityManager {
public:
    const Observable<CapabilitySnapshot>& current() const;
    void update(PlatformFacts);
    void update(GraphicsFacts);
    void update(ServiceFacts);
    void update(PowerFacts);
};

class ResourcePolicy {
public:
    Result<EffectivePolicy> evaluate(const CapabilitySnapshot&,
                                     const PolicySettings&, MonoTime);
    const Observable<EffectivePolicy>& current() const;
};
```

Platform collects capability facts and aggregates updates on the main thread. Record available, unavailable and unknown separately. Inputs cover RAM, pressure, renderer and maximum texture size, output topology, logical and buffer sizes, refresh rates, protocols, service availability and AC/battery status. Resource Policy owns hysteresis and publishes effective limits to modules. It never writes system power settings. An explicit Control Center action can request such a change through its service.

| Graphics profile | Texture budget | Glyph R8 + RGBA | In-flight decode | Workers (cap) | Selected behavior |
|---|---:|---:|---:|---:|---|
| Lite | 16 MiB | 1 + 2 MiB | 24 MiB | 2 | Simple shadows, no blur or wallpaper transitions, animations at most 150 ms, visualizer at most 30 fps |
| Balanced | 32 MiB | 2 + 4 MiB | 48 MiB | 3 | Supported compositor blur, SDF shadows and crossfades |
| Ultra | 64 MiB | 4 + 8 MiB | 96 MiB | 4 | Optional dynamic palettes and richer animation |
| Auto | Effective profile | Effective profile | Effective profile | Effective profile | Lite for total RAM below 6 GiB, a software renderer (`notify` mode) or a texture limit below 4,096. Balanced otherwise; never Ultra automatically |

One aggregate memory ledger tracks textures, atlases, in-flight decodes, staging uploads and per-output surface buffers, and reports the total. Under pressure it sheds in this order: optional effects, transitions, thumbnails, texture cache, atlas trim.
| Custom | Validated overrides | Validated overrides | Validated overrides | Remains subject to hardware and safety limits |

Energy is independent. Eco caps animation at 60 fps, reduces motion, disables clock seconds and the visualizer by default, and multiplies background refresh intervals by four. Balanced is normal behavior. Performance uses output refresh for animation. Default automatic selection is Balanced on AC and Eco on battery, with a configuration override.

For memory pressure, arm a PSI trigger `some 150000 2000000` on `/proc/pressure/memory` (unprivileged windows must be multiples of 2 s; a 1 s window is rejected, `psi-unprivileged-triggers.txt`). On a trigger event, enter Reduce at once (caches to 50%, thumbnails dropped, optional effects off, `JGT-RES-001`) and sample `some avg10` at 1 Hz; exit when `avg10` stays below 2% for 120 s, then stop sampling. Caches regrow on demand, never by prefetch. Without PSI, sample `MemAvailable` every 10 s: enter below 10% of MemTotal, exit above 15%.

## 4. Wayland protocol usage

**VERIFIED** The advertised versions below come from `wayland-globals.txt` for niri 26.04. **DECISION (proposed)** Bind to the minimum of the advertised version, client cap, and generated interface version. Gate requests and events that were introduced above the bound version. Required means required for the named feature. Optional absence is represented in capabilities.

| Interface | Advertised → client cap | Requirement and behavior without it |
|---|---|---|
| `wl_compositor` | 6 → 6 | Required for surfaces. Use surface-coordinate damage below v4 and gate buffer scale/transform requests |
| `wl_output` | 4 → 4 | Required for per-output surfaces. Wait for outputs and handle removal. Gate scale, batching and stable protocol names by version |
| `wl_seat` | 9 → 9 | Required for interactive UI. Honor per-seat keyboard and pointer capabilities. Passive surfaces can remain |
| `wl_shm` | 2 → 1 | Required for the initial shm wallpaper path and pixel cursor fallback. Version 1 suffices for buffer creation |
| `zwlr_layer_shell_v1` | 5 → 5 | Required for shell surfaces. Missing is `JGT-WAYLAND-002`. On-demand keyboard mode requires v4, and setting an explicit exclusive edge requires v5. Use supported anchors/modes |
| `xdg_wm_base` | 7 → 7 | Required for Studio toplevels. Shell layers can run without Studio |
| `wp_fractional_scale_manager_v1`, `wp_viewporter` | 1, 1 → 1, 1 | Optional pair for fractional buffers. Use supported integer buffer scale if either is absent. Without viewporter, solid shm wallpaper needs a target-sized buffer |
| `zxdg_output_manager_v1` | 3 → 3 | Optional output metadata. Use core output events and available surface scale hints |
| `wp_presentation` | 2 → 2 | Optional presentation timing. Keep frame callback pacing and report submission/callback timing when absent |
| `zwp_linux_dmabuf_v1` | 5 → 5 | Optional device feedback, available from v4. Without feedback, use compositor-associated Wayland EGL selection and report device verification unavailable |
| `wp_cursor_shape_manager_v1` | 2 → 2 | Optional cursor shapes. Fall back to the client cursor theme through `wl_shm` where supported |
| `xdg_activation_v1` | 1 → 1 | Optional activation token. Launch without an activation guarantee if unavailable |
| `ext_background_effect_manager_v1` | 1 → 1 | Optional compositor blur. Use readable opaque or translucent fills |
| `zwp_text_input_manager_v3` | 1 → 1 | Optional compositor-mediated IME for search fields. Use xkbcommon keyboard input and compose where available |
| `ext_data_control_manager_v1`, `zwlr_data_control_manager_v1` | 1, 2 → 1, 2 | Optional clipboard history. Prefer ext, fall back to wlr, then report history unavailable |
| `ext_session_lock_manager_v1` | 1 → 1 | Required for the gated native locker. Keep the existing locking provider during migration. Native lock fails closed without compositor confirmation |
| `zwlr_gamma_control_manager_v1` | 1 → 1 when implemented | Optional later native night light. Initial integration uses external `wlsunset` when available |
| `ext_foreign_toplevel_list_v1`, `zwlr_foreign_toplevel_manager_v1`, `ext_workspace_manager_v1` | 1, 3, 1 → unbound | Niri adapter supplies initial workspace, window and focus models |
| `ext_idle_notifier_v1`, `zwp_idle_inhibit_manager_v1` | 2, 1 → unbound initially | Keep the external idle provider |
| `zwlr_output_manager_v1`, `zwlr_screencopy_manager_v1` | 4, 3 → unbound initially | Output observation uses Wayland core, with niri metadata extras. Screenshots use supported niri actions |
| `wl_data_device_manager`, `wl_subcompositor`, decorations, primary selection, input-method, virtual input, pointer constraints/gestures/relative pointer, tablet, shortcut inhibition, foreign export/import, DRM lease, security context and compositor interop globals | Advertised → unbound by the initial JGT protocol layer | No initial feature depends on these bindings |

**VERIFIED** Single-pixel-buffer, alpha modifier, color management, FIFO/commit timing, tearing control, xdg-toplevel icon and wlr output power were absent. JGT uses shm with viewporter for solid wallpaper where possible, premultiplied rendering for opacity, and standard compositor scheduling. `wayland-globals.txt`

## 5. Rendering and presentation

### Frame pipeline

1. **Process external events.** Drain bounded loop work and collect surface configure, scale, input, worker completions and service revisions.
2. **Update models and animations.** Apply typed model changes. Evaluate visible timelines using the current monotonic time and the output’s energy policy.
3. **Invalidate affected nodes.** Track measure, arrange, paint, transform, clip and hit-test dirtiness. Paint damage includes old and new visual bounds and effect extents. Propagate layout dirtiness to the nearest affected layout owner.
4. **Recalculate affected layouts.** Measure and arrange in logical units. Reuse valid subtree results. Virtualized lists instantiate the visible range plus bounded overscan.
5. **Prepare render commands.** Traverse in paint order. Resolve resources and pins, transform clips and bounds, and queue bounded uploads for ready pixels.
6. **Batch compatible work.** Coalesce adjacent work with the same pipeline, blend state, atlas/texture and clip. Preserve ordering for overlap, opacity and compositing. A batched SDF quad pipeline draws rectangles, rounded corners, borders, gradients and local shadows. Intersect clip bounds in the scissor and test each active rounded or transformed mask in the fragment shader. The GLES backend accepts up to 64 nested clips per draw and rejects deeper stacks.
7. **Render and present.** Phase 2 repaints the whole surface and reports precise `damage_buffer` regions; buffer-age repair of only the damaged regions runs behind `render.partialRedraw` after the Phase 3 pixel tests. Submit with swap interval zero and arm compositor feedback when needed. Keep scene update, layout and rendering as distinct phases.

Blend premultiplied source colors using `ONE, ONE_MINUS_SRC_ALPHA`. Apply opacity to both RGB and alpha. Keep opaque regions accurate, include translucent layers when reconstructing damaged regions, and allocate intermediate framebuffers only for effects that require them. Delegate background blur to supported compositor protocols. Capturing other applications to simulate blur is forbidden.

Pre-link all initial GLES programs at startup and use `KHR_parallel_shader_compile` when supported. Separate initial readiness from on-screen animation. Failure of an optional shader disables its effect. Required program failures report a graphics initialization error with diagnostic context.

### Damage, scale and timing

Keep per-surface damage history in buffer coordinates. Convert logical rectangles with the committed scale and supported transform. Round damage outward, clip to buffer bounds, and translate to the destination API’s coordinate origin. EGL damage rectangles use the lower-left origin. The rest of this paragraph applies only when `render.partialRedraw` is on (default off until Phase 3 shows pixel equivalence and a measured benefit, [ADR-0004](docs/adr/0004-renderer.md)). With valid `EXT_buffer_age`, repaint the current damage plus damage from the previous `age − 1` successful frames. Use `KHR_partial_update` to declare the repaint area before drawing when available, and `EXT` or `KHR_swap_buffers_with_damage` to report the change from the previous presented buffer. A conservative superset of the change is valid. Clear and reconstruct the repaint region in normal painter’s order. Use full redraw on first frame, invalid or insufficient history, failed swaps, resize, scale or transform changes, GPU recovery, or when the negotiated path cannot guarantee preservation. The ordinary full swap path works without damage extensions.

Each surface uses its configured logical size and current output association or preferred per-surface scale. Fractional scale is expressed in 120ths. With viewporter, use `buffer_scale = 1`, rasterize at the chosen fractional pixel dimensions and set the viewport destination to the logical size. Use protocol-appropriate integer rounding and derive the actual coordinate mapping from committed dimensions. Integer fallback uses `wl_surface.set_buffer_scale` where available. Pointer input, layout, margins and exclusive zones stay logical. Texture resolution, atlas sizing, EGL windows and damage use buffer pixels. A scale, transform or output change increments the relevant sizing generation and invalidates stale image jobs and damage history. Outputs with different refresh rates have independent frame scheduling.

An unblocked, configured, dirty surface can submit its first frame. Request at most one outstanding Wayland frame callback per surface and use it to release the next pending submission. A callback alone does not make the surface dirty. Coalesce invalidations while waiting. Hidden, closed or removed surfaces produce no recurring frame work; a new mapping or configuration starts a new scheduling generation. `wp_presentation` reports actual presentation or discard for selected commits. Capture its advertised clock ID and keep that clock domain explicit in latency computations. **VERIFIED** The development session advertises `CLOCK_MONOTONIC` for this feedback. `wayland-globals.txt`

Animation timelines sample elapsed time, not frame counts. Easing and duration are policy inputs. Reduced motion immediately settles or simplifies nonessential transitions while preserving state feedback. After suspend, use the resume notification or a monotonic/boottime comparison on the next wake to detect the discontinuity. Rebase or settle visual timelines, reconcile outputs, expire overdue requests once, and rearm retries with backoff and jitter. Avoid replaying every missed frame or timer.

### Graphics recovery and wallpaper

Prefer the compositor’s dmabuf main device via Wayland EGL. Compare discovered EGL device identity with dmabuf feedback where both are available. A mismatch produces `JGT-GPU-004`. Dedicated GPU forcing, NVML and `nvidia-smi` are outside the runtime path. `graphics.eglVendor` is `system` (default) or `mesa`. `mesa` sets `__EGL_VENDOR_LIBRARY_FILENAMES` before the first EGL call; it is allowed only when the main device's kernel driver is Mesa-served and refused with `JGT-GPU-006` on `nvidia`; the variable is removed from every child environment. Measured on this laptop: −40.0 MiB RSS and −12.4 MiB PSS with the dGPU still suspended (`glvnd-pinning-floor.txt`). Default-on is decided in Phase 3 ([ADR-0016](docs/adr/0016-gpu-selection.md)).

Use reset notification where supported and detect `EGL_CONTEXT_LOST` and robustness failures. Quiesce rendering, invalidate the device generation, release GPU resources and recreate the context and targets once. Rebuild visible resources from bounded CPU data or new worker requests, then force a full redraw. Failed recreation or a further reset exits with `JGT-GPU-003` under bounded supervision. Software renderers (llvmpipe, softpipe, swrast) follow `graphics.softwareRendering`: `notify` (default) runs in forced Lite with `JGT-GPU-005` as a warning, health Degraded, a persistent bar indicator, one notification and a Doctor explanation; `refuse` exits with an actionable report; `allow` is for tests and CI, with no indicator. Software rendering is never silent by default. EGL initialization failure and missing GLES 3.0 use `JGT-GPU-001` and `JGT-GPU-002` respectively.

Static wallpaper is decoded to output size on workers and committed once as shm from a memfd on a background surface. It has no persistent EGL swapchain. Transitions are deferred: none in Lite, and a crossfade in Balanced and Ultra only after the base path passes its Phase 3 checks. The client can rebuild the wallpaper by re-decoding on every configure (size or scale change), output hotplug and compositor restart. The wallpaper benchmark measures the shell and niri together, because a released buffer moves memory into the compositor. A solid color can use a 1×1 shm buffer with viewporter. **ASSUMPTION A-1** Destroy the static-wallpaper buffer after `wl_buffer.release` only if Phase 3 confirms that niri retains and correctly redraws its imported texture across occlusion, output changes and relevant compositor transitions. Retain the buffer if the test fails. The proposed fallback is approximately 7.9 MiB at 1080p. [ADR-0014](docs/adr/0014-wallpaper-path.md)

## 6. XDG storage and configuration

Use an absolute XDG base directory when set. Apply the standard fallbacks below for config, state, cache and data. A missing or unsuitable runtime directory disables runtime IPC with a diagnostic. Do not substitute a public temporary directory.

| Area | Base and standard fallback | `jgt-shell/` contents |
|---|---|---|
| Config | `$XDG_CONFIG_HOME` or `~/.config` | `config.json`, invalid originals retained for diagnosis |
| State | `$XDG_STATE_HOME` or `~/.local/state` | `backups/`, last-known-good files, recovery journal, crash counter, `logs/`, explicitly enabled persistent history |
| Cache | `$XDG_CACHE_HOME` or `~/.cache` | Bounded, disposable thumbnails and derived assets |
| Data | `$XDG_DATA_HOME` or `~/.local/share` | `themes/`, explicitly imported assets, wallpaper collections and favorites |
| Runtime | `$XDG_RUNTIME_DIR`, no persistent fallback | `ipc.sock` and ephemeral process coordination files in a private directory |

The following config sections are proposed. Field names, defaults, constraints and migrations belong in [CONFIG_SCHEMA.md](docs/schemas/CONFIG_SCHEMA.md), with the shipped schema in `config/schemas/`.

| Section | Contents |
|---|---|
| `schemaVersion` | Integer version used for validation and migration |
| `appearance`, `accessibility` | Theme, typography, style, contrast, scalable text, focus cues and reduced motion |
| `layout`, `outputs` | Bar, dock and widget placement, per-monitor overrides, EDID identity with connector fallback and twin-EDID handling |
| `graphics`, `energy` | Profiles, bounded custom overrides and configurable AC/battery switching |
| `modules`, `services` | Enablement, notification/takeover preferences, clipboard retention and integration choices |
| `launcher`, `shortcuts`, `wallpaper` | Provider selection, key bindings, explicit-argv actions, collections, rotation and per-output choices |
| `extensions`, `diagnostics` | Declarative extension policy and local log verbosity per module |

Release acceptance requires isolated evidence for loop latency, renderer idle frames, partial-redraw pixel equivalence to full repaint (if enabled), hotplug and mixed scaling/refresh, worker and connection recovery, and equivalent-workload memory. Use Catch2 v3 and CTest with fake niri, private D-Bus and PipeWire, and headless sway (Tier 1), plus a real niri, nested or in a VM, as the Tier 2 release gate. Use llvmpipe for tolerance-based visual tests and real hardware for driver, timing and power claims.
