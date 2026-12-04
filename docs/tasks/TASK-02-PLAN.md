# Task 2 implementation plan (work packages)

Binding references: `ARCHITECTURE.md` (sections 1–6), `docs/adr/*.md`, `docs/schemas/CONFIG_SCHEMA.md`,
`TROUBLESHOOTING.md` (error catalogue, exit codes), `TESTING.md`, `PERFORMANCE.md`, `SECURITY.md`.
Machine-readable error catalogue: `libs/core/error_catalogue.json` (43 codes; generate the C++ enum from it in CMake).

## Task 2 requirements (summary of the user's brief)

- C++23, CMake + Ninja, GCC 16 and Clang 23. Presets: debug, release, relwithdebinfo, asan-ubsan, tsan
  (each with `-gcc` and `-clang` variants or a toolchain cache variable). Test (CTest + Catch2 v3) and benchmark infrastructure.
- Event-driven runtime: epoll, eventfd, timerfd, signalfd; correct Wayland prepare_read / read_events / cancel_read /
  dispatch_pending / flush; monotonic time; RAII for fds, sockets, Wayland, EGL, GL objects; one main UI/render thread;
  lazy bounded worker pool (ADR-0003 numbers); cancellation, timeouts, stale-result rejection, bounded queues, no busy loops.
- Wayland: registry with version negotiation, outputs and output removal, wlr-layer-shell (vendored XML in `protocols/`),
  xdg-shell (popups), EGL init, surface lifecycle and resize, fractional-scale-v1 + viewporter, pointer and keyboard with
  libxkbcommon, cursor-shape when available, frame callbacks, presentation-time when available, graceful degradation when
  optional globals are missing, clean shutdown. No vendor assumptions; never force the dGPU; never capture other surfaces.
- JGT Engine (retained mode, independent of Wayland/EGL/niri): scene graph with parent/child ownership, dirty propagation,
  measure/arrange layout, separate update/layout/render phases, rects, rounded rects, borders, gradients, images, SVG
  icons, Unicode text via Pango (shaping, fallback) with glyph atlas, texture cache, clipping, opacity, transforms,
  hit testing, keyboard focus, pointer, basic scrolling, Button/Label/Container widgets, animation timelines with easing
  and reduced motion, logical vs physical coordinates, demand-driven rendering (frame callbacks + damage).
- GLES 3.0 renderer behind `RenderBackend` (no GL types in Engine headers): shader compile/link with actionable logs,
  GPU RAII, VBO/IBO, batching, texture upload, glyph rendering, premultiplied alpha, scissor clipping, cleanup; bounded
  caches; async image decode on workers (no disk I/O on render thread); blur only via compositor.
- Config: versioned loader (nlohmann/json, SAX depth limit, size caps), typed validation with JSON-pointer issues,
  safe defaults, last-known-good, atomic writes (tmp + fsync + rename + dir fsync, flock + base hash), XDG dirs.
  Theme: `jgt.theme.v1` semantic tokens, built-in themes (at least one dark and one light, Monochrome optional, not
  mandatory), theme switching, contrast checks (ADR-0018).
- niri adapter (`backends/compositors/niri`): independent JSON IPC implementation (do NOT use or copy the GPL
  `niri-ipc` crate), EventStream with bounded partial-line buffer, typed workspace/window/focus/output state, actions,
  reconnect with backoff, resync, snapshot barrier (ADR-0009). Tested with a fake IPC server.
- Diagnostics: structured logging, stable error IDs, per-module verbosity, bounded ring, rate limiting, health states,
  never log titles/secrets/$HOME paths. `jgtctl doctor`, `jgtctl doctor --json`, `jgtctl config validate [path]`,
  `jgtctl version`; graphics report via the `jgt-gpu-probe` child with deadline. `jgtctl` must not link Engine, EGL,
  Wayland or niri.
- Prototype `jgt-shell`: bar (workspace indicator, clock, focused-app app_id), basic dock (running apps from niri state,
  click focuses), static wallpaper (wl_shm one-shot buffer, ADR-0014), one interactive popup (calendar via xdg_popup
  from the layer surface). Real rendering, input, layout and lifecycle. Clean exit on SIGINT/SIGTERM. Runs only in a
  nested or headless compositor during development.
- Tests: unit, integration, scene, layout, Unicode/input, Wayland lifecycle (headless sway), fake niri, config
  corruption, GPU-init failure, ASan/UBSan, TSan, resource cleanup. Isolated XDG dirs in tests. Never weaken tests.

## Conventions

- Namespace `jgt`, sub-namespaces per library (`jgt::core`, `jgt::os`, `jgt::wl`, `jgt::gles`, `jgt::engine`, `jgt::niri`, ...).
- Layout: `libs/<lib>/include/jgt/<lib>/*.hpp`, `libs/<lib>/src/*.cpp`, `libs/<lib>/CMakeLists.txt`.
  Platform: `libs/platform/{api,os,wayland}`. Renderer: `backends/rendering/opengles`. niri: `backends/compositors/niri`.
  Desktop: `modules/` (builds `jgt_desktop`). Apps: `apps/{shell,jgtctl,gpu-probe}`. Tests: `tests/unit/<lib>/`,
  `tests/integration/`. Benchmarks: `benchmarks/`. Shaders: `shaders/` (embedded at build time).
- CMake targets and direct dependencies exactly as in `ARCHITECTURE.md` §1 table (omit `jgt_services`, `jgt_extensions`,
  `jgt-studio`, `jgt-lock` in Task 2). `PRIVATE` for implementation edges.
- `jgt::Result<T> = std::expected<T, jgt::Error>`; `Error` holds an `ErrorCode` enum (generated), a fixed message and
  allowlisted context. No exceptions across module boundaries (nlohmann exceptions caught locally).
- Warnings: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion` (Werror off by default, option `JGT_WERROR`).
  No `-march=native`. `CMAKE_EXPORT_COMPILE_COMMANDS ON`.
- Never embed personal paths, user names or hardware IDs. No network access, no package installs, no `sudo`.
- Do not edit `docs/reports/evidence/task-01/`, Task 1 docs, or anything outside the repository. Do not commit; Claude commits.

## Work packages (sequential; one writer at a time)

| Id | Scope |
|---|---|
| P1 | Root CMake, presets, cmake helpers (warnings, sanitizers, error-code generation, embedded shaders, wayland-scanner), `.clang-format`, `.clang-tidy`; `jgt_core`, `jgt_diagnostics`, `jgt_platform_api` (values only), `jgt_platform_os` (UniqueFd, EventLoop, WorkerPool + memory ledger, XDG paths, atomic write + flock); unit tests. |
| P2 | `jgt_config`, `jgt_theme`, `jgt_ipc` (server + client, framing, peer creds, limits), `apps/jgtctl`, `apps/gpu-probe`; unit tests including config corruption and IPC framing. |
| P3 | `jgt_platform_wayland` and `jgt_render_gles` (+ `shaders/`); a GPU-init failure test. |
| P4 | `jgt_engine` (scene, layout, text, atlas, images, SVG spike, widgets, animation, input); unit tests. |
| P5 | `jgt_compositor_niri` + fake niri server tests. |
| P6 | `modules/` (`jgt_desktop`) + `apps/shell`; headless-sway integration test; benchmark scripts under `benchmarks/`. |
