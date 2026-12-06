# Testing JGT Shell

The main sections describe the Task 1 test plan and archived QML baseline. Task 2 added native unit and integration suites, with the commands below and results in the [Task 2 report](docs/reports/TASK-02.md). [ADR-0019](docs/adr/0019-build-and-test.md)

## Strategy

Use a broad base of deterministic Catch2 unit tests, a smaller set of integrations that exercise the real adapters, and focused end-to-end, visual, performance and hardware checks. Test behavior at the lowest level that can observe the full contract. Use production entry points for startup, reload, shutdown and adapter wiring. Each layer should report enough context to reproduce failures from its fixtures, seed and build configuration.

| Level | Coverage |
|---|---|
| Unit | Typed actions and snapshots, configuration validation and migrations, last-known-good state, theme inheritance and token diffs, resource limits, cancellation, stale worker results, timers and retry state. Use an injectable clock and seeded jitter. |
| Protocol parsing | Valid and invalid niri replies and events, fragmented and coalesced reads, unknown fields and events, size and depth limits, IPC length framing, peer-UID checks, unsupported methods and typed errors. Cover desktop entries, notification markup and image headers. |
| Adapter and mock-service integration | Exercise Unix sockets, D-Bus names, methods and signals, and PipeWire graph changes. Mock NetworkManager, BlueZ, UPower, power profiles, logind, MPRIS, notifications and SNI. Test provider absence, duplicate events, late replies and owner changes. Verify notification and tray code respect existing owners. |
| Reconnection | Drop niri, PipeWire and D-Bus connections independently. Check immediate stale-state invalidation, one retry schedule, bounded backoff, suspend/resume and complete resync. For niri, use virtual time to test the 0.5–30 s backoff with ±20% jitter, Recovering then Degraded health after 5 consecutive failures, timer retries stopping after 10 minutes, and a new bounded schedule only on an event (socket path reappearing, Wayland output change, `jgtctl reload`) ([ADR-0009](docs/adr/0009-compositor-adapter.md)). Test the snapshot barrier: reordered and missing `WorkspacesChanged`, `WindowsChanged` and `KeyboardLayoutsChanged`, publication with `stale` flags and JGT-NIRI-005 after 2 s, and no half-applied burst visible to models. |
| Engine and visual regression | Test scene ownership, measurement and arrangement, hit testing, focus, clipping, premultiplied alpha, `damage_buffer` regions on the full-repaint path, frame scheduling, animation and cache eviction. Use pinned fonts and llvmpipe for golden images with reviewed tolerances. Retain the expected, actual and diff images on failure. In Phase 3, buffer-age partial redraw (`render.partialRedraw`) must produce pixel-identical frames to full repaint across resize, expose, scale change and buffer reuse before the flag can default on ([ADR-0004](docs/adr/0004-renderer.md)). Check Latin and Romanian diacritics, CJK, Arabic bidi, emoji ZWJ and fallback fonts. |
| Multi-monitor | Test independent surfaces and profiles, output removal during pending work, connector fallback, duplicate EDID identities, fractional scales, mixed refresh, focus transfer and a single-output fallback. Validate external displays and mixed refresh on physical hardware. |
| Accessibility | Exercise keyboard-only navigation, visible focus, disabled controls, reduced motion, scaled text, high-contrast variants and small viewports. For translucent surfaces, check contrast against worst-case black and white backdrops, not a sampled wallpaper ([ADR-0018](docs/adr/0018-theming.md)); a failure raises JGT-THEME-002. Target at least 4.5:1 for text and 3:1 for UI. AT-SPI support remains open. |
| Performance regression | Run repeated release builds under matched feature, display, driver and power conditions. Record idle frames, CPU/wakeups, RSS against the spec budgets (misses shown) and against the measured floor, PSS, USS, process-tree totals, DRM fdinfo memory, threads, FDs, startup and frame p50/p95/p99. Include missed deadlines, input latency and energy where measurable. Keep sanitizer data separate. The method, sampling and statistics are defined in [PERFORMANCE.md](PERFORMANCE.md). |
| Sanitizers, fuzzing and soak | Run Clang ASan/UBSan with leak detection where supported, and TSan in a separate build. Run Clang libFuzzer against niri JSON, JGT IPC frames, config/theme, desktop entries, notification markup, image headers and SVG input. Feed minimized failures back into regression tests. Run overnight soaks with repeated popup, config, hotplug and service churn. Track retained FDs, threads, surfaces, buffers, caches, memory and recovery attempts after returning to idle. |

Memory ([ADR-0013](docs/adr/0013-memory-metrics.md)): every performance run reports RSS against the spec budgets (idle 45/60/80 MiB, interactive 80/100/150 MiB for Lite, Balanced and Ultra) with misses shown, plus PSS and USS against the proposed targets. The gating metric is OPEN-5. The controlled reference targets also include idle CPU ≤0.1% of one logical CPU, zero unnecessary idle frames and cold startup ≤500 ms. Establish baselines and variability before making performance checks release gates. Phase 3 compares equivalent native and QML workloads.

### Fault injection

The Task 4 fault matrix records coverage and execution evidence for each §13 failure. Support-bundle publication errors report JGT-REPORT-003. [Fault matrix](docs/reports/evidence/task-04/fault-matrix.md)

| Inject | Assert |
|---|---|
| Malformed IPC and connection loss | Bounded parsing and buffering, typed diagnostics, stale-state invalidation, deduplicated reconnect and complete resync. |
| Corrupt configuration, themes and images, and oversized images | Preserve the last valid configuration or theme. Skip bad images or use the fallback. Reject oversized input before unbounded allocation. |
| Memory pressure | Test PSI and `MemAvailable` paths, cache reduction, dropped thumbnails and optional effects, hysteresis, cooldown and recovery. |
| Disk full and permission failures | Inject `ENOSPC` and `EACCES` at atomic publication and exercise read-only storage separately. Verify previous bytes, cleanup and typed health. Config promotion logs JGT-CONFIG-002, IPC reports Degraded with cause Dependency, and a successful retry restores Ready. |
| Interrupted configuration writes | Verify a pending file remains unnamed until publication on filesystems supporting `O_TMPFILE`. Kill migration before rename and check that the original still validates. Age the remnant before retry and verify that stale temp files are pruned and fresh temp files survive. |
| Worker failures | Check queue backpressure, exceptions or typed failures, cancellation, stale-result rejection and continued handling of critical control work. |
| GPU initialization failure | Verify actionable diagnostics and that offline Doctor still runs. Separately test one context recreation attempt, then a controlled exit after a second failure. |
| Output removal | Clean up the surface, in-flight buffers, focus and callbacks. Leave remaining outputs interactive. |
| Extension failure | Isolate the failed provider, preserve shell responsiveness and report its health. |
| Repeated startup crashes | Inject abnormal exits before READY and within 30 s after it. After 2 consecutive startup failures the next start must be Safe Mode; a Safe Mode failure stops with a recovery note; the counter resets after 120 s of healthy running. Check `StartLimitBurst=3` in 60 s, including a crash more than 30 s after READY followed by two startup failures (if the Safe Mode start is blocked, the limit is raised with this evidence), and the TTY recovery commands in a VM ([ADR-0012](docs/adr/0012-recovery-and-supervision.md)). |
| Concurrent configuration writers | Two writers with the same base hash: one commits, the other gets JGT-CONFIG-004 and the file stays valid. Import without `--apply` changes nothing ([ADR-0007](docs/adr/0007-configuration-and-theme-data.md)). |
| Software renderer | With llvmpipe forced, `graphics.softwareRendering` `notify` runs and reports JGT-GPU-005, `refuse` exits with a diagnostic, `allow` runs silently. |
| EGL vendor pin | With `graphics.eglVendor = mesa`, spawned children have no `__EGL_VENDOR_LIBRARY_FILENAMES`; on the `nvidia` driver the setting is refused with JGT-GPU-006 ([ADR-0016](docs/adr/0016-gpu-selection.md)). |
| D-Bus name owned | With notification and SNI watcher names already owned, JGT acquires neither, never queues and never replaces (JGT-DBUS-002). |

#### Supervision fault hooks (Task 4)

Debug and sanitizer presets build the shell with `JGT_FAULT_INJECTION=ON`; release builds compile the hooks out, and `shell_no_fault_hook` fails if a release-style binary still contains them. Configuration refuses `JGT_FAULT_INJECTION` and the locker's `JGT_LOCK_TEST_AUTH` unless the build is a single-config Debug build. `lock_production_auth_only` proves the refusal for Release and for Ninja Multi-Config, and scans the release `jgt-lock`. The hooks are read from `JGT_FAULT` only:

| `JGT_FAULT` | Effect |
|---|---|
| `startup-abort` | `abort()` before the Wayland connection; in Safe Mode, a startup failure instead (exit 78 path). |
| `crash-after-ready=MS` | `abort()` MS milliseconds after READY. |
| `hang-main-loop=MS` | Blocks the main loop for MS milliseconds, 2 s after READY. |
| `audio-backoff-ms=MS` | Sets the initial audio reconnect delay for bounded private PipeWire tests. |
| `provider-failure` | Makes the calculator provider fail so the launcher can exercise provider isolation. |
| `runtime-memory-pressure` | Injects low and restored MemAvailable samples into the running shell. |

`supervision_e2e_*` (label `supervision`, private headless Sway, `RLIMIT_CORE=0`) checks:
- `escalation`: abort → Recovery → Safe Mode → exit 78 with `mode: refused`; a refused state persists and opens no IPC socket;
- `clean-reset`: one failure selects Recovery with built-in defaults, and a clean SIGTERM exit clears the counter;
- `last-known-good`: Recovery loads the configuration backup and leaves it unchanged;
- `safe-flags`: `--no-extensions` and `--no-effects` alone, and `--safe-mode` implying both;
- `watchdog`: `WATCHDOG=1` at half of `WATCHDOG_USEC`, a gap during the hang, one JGT-CORE-002 history entry, and pings resuming;
- `watchdog-disabled`: a foreign `WATCHDOG_PID` disables pings without failing startup.
- `partial-ipc`: a client sends half a frame and waits while a second client observes a bar redraw. The first client is disconnected at the frame deadline and JGT-IPC-004 is logged.
- `audio-disconnect`: the private PipeWire daemon exits and restarts. The audio service reports the disconnect and records successful recovery.
- `runtime-audio`, `runtime-provider`, `runtime-wallpaper` and `runtime-memory`: runtime recovery through the hooks above. Each test checks health and the recorded history.
- `storage-latch`: a refused state with an unreadable crash marker still refuses the start with exit 78, and reports JGT-SUP-007 and JGT-SUP-004. `storage_fault_enospc` and `storage_fault_eacces` cover the same refusal when `startup.json` cannot be rewritten.

The tests emulate the supervisor through a private `NOTIFY_SOCKET`.

The `fault` CTest label includes ENOSPC and EACCES at shell storage publication and support bundle creation, plus a SIGKILL during an offline configuration migration. `dbus_network` delays a mock scan reply beyond its deadline and verifies event-loop progress and a successful follow-up scan. The Studio integration rejects a ZIP containing traversal and overwrite entries. The IPC unit suite checks that an unread reply expires without blocking a second peer.

## Isolated environments

- Give each run temporary config, state, data, cache and mode-0700 runtime directories. Set the XDG paths and fixture search paths explicitly. Clear inherited `WAYLAND_DISPLAY`, `NIRI_SOCKET`, D-Bus and PipeWire endpoints before provisioning private replacements. Apply deadlines and reap all children on exit.
- Run `dbus-run-session` with controlled activation. Route system-service proxies to a separate private bus or a test transport. Use fake service owners and real bus traffic to test races and policy without changing host services.
- Start a private PipeWire daemon and, where needed, a private WirePlumber instance and PulseAudio compatibility server. Use virtual sinks and sources, deterministic PCM and independent graph inspection. Seed a default sink, source and playback route so the preservation checks have real state to protect.
- Reimplement the behavior of `tests/fake-niri-server.py` on a private Unix socket. Accept concurrent command and event-stream traffic. Acknowledge newline-delimited `"EventStream"` with `{"Ok":"Handled"}`. Send three workspaces over two outputs, two windows with an extra field, overview state and an unknown event. Then send activation, focus on `Game.EXE`, a window close, invalid JSON and malformed known payloads, and disconnect. On reconnect send a replacement workspace and an empty window snapshot. Answer `"Outputs"` on its own connection and reject unsupported commands. Drive transitions with fixture barriers. Add a separate native contract scenario for `Version`, the observed niri initial burst, partial reads, deadlines and oversize inputs. Wayland remains authoritative for output discovery.
- **Tier 1, on every change:** surface and focus integration under headless Sway 1.12 with llvmpipe, the fake niri server, a private D-Bus and a private PipeWire. Use a private socket, fixed output configuration and pinned Mesa and fonts for visual baselines. Sway is only a test host; its results never establish niri behaviour. Sway needs installing (OPEN-4, OPEN-7).
- **Tier 2, release gate with a manual trigger:** a real niri, either nested as a window without `--session` and with a disposable configuration, or in a VM (needed for mixed-scale outputs). It covers layer-shell exclusive zones, focus restoration, mixed-scale outputs, action replies and reconnect. Never run it against the live session. Tests that need it carry the label `niri-real`. The adapter's wire contract (overview, casts and the T2 action forms, with negative controls) runs as `tests/integration/niri_real/run.sh -- python3 -I tests/integration/niri_real/contract_checks.py`.
- Perform physical hotplug, power and lock checks only in separately approved sessions.

### Privacy tests

Seed unique marker strings into window titles, clipboard content, notification summaries and bodies, and a fake credential. Run the scenario, then assert zero hits in the journal output, log files, the diagnostic ring and a generated support bundle ([ADR-0011](docs/adr/0011-diagnostics.md)). `jgtctl inspect` may show titles on the terminal only.

## CMake presets, CTest and CI

Provide configure, build and test presets named `debug`, `release`, `relwithdebinfo`, `asan-ubsan`, `tsan`, `coverage` and `benchmark`. Use Ninja. Keep separate build trees for sanitizer and coverage instrumentation. Benchmark an optimized build with symbols available.

Use CTest labels `unit`, `integration`, `gpu`, `slow`, `fuzz` and `niri-real`. Labels may overlap. Mark software-rendered surface and golden tests `integration;gpu`, and long service or soak tests `integration;slow`. Give fuzz smoke runs bounded inputs and time. Use fixtures and resource locks for processes or sockets shared within a test group. A missing required backend fails the CI job that promises to exercise it.

- **Every change** runs Tier 1 in Fedora 45 and Arch containers, with GCC and Clang build coverage, unit and integration tests, private services and headless rendering once the corresponding feature lands. Run formatting, clang-tidy and static analysis on a designated lane. Record exact image, package, compiler and standard library versions.
- **Toolchain floors** use dedicated jobs for GCC 14, Clang 18 and CMake 3.28. Use pinned environments because rolling container jobs exercise newer versions. Compile feature probes and build the real targets.
- **Scheduled jobs** run sanitizer suites, longer fuzz campaigns, soak, package install/upgrade/uninstall checks in disposable images and dependency and licence checks. Gate hardware or energy claims on reproducible runs on the stated machine. Keep CI timing trends separate from physical benchmark results.
- Retain CTest logs, sanitizer reports, minimized fuzz inputs, protocol fixture logs, package manifests, render diffs and benchmark metadata. Use sanitized fixtures and logs. Prepare packages and dependencies before the offline build step.

## QML parity port

The reference is `niri-monochrome` at `09596f3`. The archived `deployed-validate.log` accounts for 191 QML, helper and fixture assertions. `deployed-ipc.log` adds 16, bringing the archived regression baseline to **207**. `pipewire.log` records **24** additional assertions. Native implementation and reruns are pending.

| Reference group | Count | Native target |
|---|---:|---|
| `selftest-core.qml` | 14 | Config/state recovery and migration consent, last valid state, monitor keys and twin EDID, wallpaper fallback, missing adapter and dock focus handoff. |
| `selftest-wallpaper.qml` | 2 | Decoder rejection advances to the next valid file. Exhaustion produces an empty or solid fallback. |
| `selftest-phase4.qml` | 10 | Appearance clamps and motion policy, shortcut precedence and filtering, unavailable and hidden visualizer, bad frames and bounded history. |
| `selftest-overlay.qml` | 6 | Hit regions, enabled child controls, row navigation, Escape and outside dismissal. |
| `selftest-interactions.qml` | 26 | Pointer, keyboard and focus sequence, exactly-once actions, disabled controls, slider boundaries, persisted reduced motion and surface release. |
| `selftest-glass.qml` | 19 | Panel composition and contrast over real fixture backgrounds, opacity and geometry bounds, blur scope and fallback, persisted settings, restart and stable generated output where supported. |
| `selftest-visualizer.qml` | 14 | Target selection, subscription lifecycle and deduplication, smoothing, invalid data, silence, bounded rendering and teardown. |
| `selftest-shortcut-data.qml` | 23 | KDL structure and parsing, modifier normalization, include precedence, duplicates, filtering, bounded search and informational rows. |
| `selftest-shortcut-ui.qml` and `selftest-shortcut-restore.qml` | 31 | Live search and focus, safe informational rows, scrolling and viewport bounds, atomic source updates and removal, overlay transitions and fresh-process restoration. |
| `selftest-shortcut-layout.qml` | 6 | Keycaps, content and footer bounds at normal, small and narrow sizes. |
| `selftest-shortcut-focus.qml` | 1 | Compositor-driven activation gives the search field actual keyboard focus. |
| `selftest-settings-search.qml` | 24 | Private desktop entries, memoization and invalidation, latest-query behavior, unique IDs, favorites and relaunch persistence. Observe zero application launches during search and selection. |
| `tests/audio-helper-test.py` | 9 | PCM assembly, truncated frames, known sine and energy levels, full scale, silence, failure with no fake signal, missing target and capture teardown. |
| `tests/shortcut-native-test.py` | 6 | Supported KDL subset and native semantics for aliases, comments, duplicates, include order and hidden labels. Pair automated fixtures with a manual niri contract check. |
| `selftest-niri.qml` | 16 | Initial sync, workspace ordering and focus, windows and overview, unknown and malformed events, disconnect cleanup, duplicate-close suppression and replacement snapshots. |

Port `selftest-qml.qml` component construction, static setup checks and the real entry-point smoke with three isolated reloads as separate acceptance checks. The working tree adds two unverified niri assertions for non-game focus and output-scoped `.exe` game focus. Track both separately and exercise their bar and dock behavior through native integration.

### PipeWire integration port

Use the real private graph and deterministic PCM. Count streams, nodes, links and any subprocesses. Retain the safety outcomes when native capture replaces the legacy Python and `pw-cat` process chain.

| Group | Count | Native acceptance |
|---|---:|---|
| Capture and visibility | 6 | Closed starts zero captures, open starts one, two views share it, disable stops it, hidden re-enable stays stopped, close stops it. |
| Graph and signal | 5 | Capture links only the selected sink monitor, real PCM produces amplitude, suspension clears stale signal, appearance changes preserve the stream, and silent PCM returns to calm. |
| Target and backend recovery | 5 | Selection replaces the old link, backend loss stops capture, reconnect restores one stream, missing target never falls back to hardware, and same-name return restores the selected monitor. |
| Failure and cleanup | 6 | Capture failure releases dependent resources, retries stop at the three-retry limit in the parity scenario, close cleans exhausted state, rapid cycles leave no duplicates or orphans, shell exit tears down capture, and all test capture resources are gone. |
| Session preservation | 2 | Defaults and preexisting playback routes remain unchanged. Assert fixture routes still exist and retain their targets. |

Keep a ledger with a stable ID for each archived assertion, the native test and observable, and its status. Preserve negative checks, boundary values, timing contracts and failure behavior. Never weaken a predicate, broaden a tolerance, remove a failure path, suppress errors or allow context-dependent skips to turn a regression green. An intentional contract change requires an explicit decision, documented rationale and a replacement assertion that covers the new behavior.

## Hardware validation

The hardware validation matrix, the status definitions and the recording rules are in [COMPATIBILITY.md](COMPATIBILITY.md). Hardware acceptance runs the native suites of the phase under test on the recorded configuration; simulations (VMs, llvmpipe, headless compositors) establish behaviour only in their own environment.

## Task 2 shell E2E commands

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -R '^shell_e2e_' --output-on-failure

cmake --preset asan-ubsan -DJGT_ENABLE_ASAN_UBSAN_E2E=ON
cmake --build --preset asan-ubsan
ctest --preset asan-ubsan -R '^shell_e2e_asan_ubsan$' --output-on-failure
```

The tests use the `integration` and `wayland` labels. They require Python 3,
Sway 1.12 with `swaymsg`, and private Unix sockets. Software-rendering cases
use the Mesa glvnd vendor file. CTest reports exit 77 as skipped.

Evidence comes from [ADR-0009](docs/adr/0009-compositor-adapter.md), [ADR-0013](docs/adr/0013-memory-metrics.md) and [ADR-0019](docs/adr/0019-build-and-test.md), `DECISIONS.md` §§1, 5, `source-00.md` §20, the QML test sources and the three archived logs under `docs/phase4-task6-evidence/` in the QML repository.

### Task 2 full suites

```sh
cmake --preset debug && cmake --build --preset debug
ctest --preset debug --output-on-failure
cmake --preset debug-clang && cmake --build --preset debug-clang
ctest --preset debug-clang --output-on-failure
cmake --preset asan-ubsan -DJGT_ENABLE_ASAN_UBSAN_E2E=ON
cmake --build --preset asan-ubsan
ASAN_OPTIONS=detect_leaks=1 ctest --preset asan-ubsan --output-on-failure
cmake --preset tsan && cmake --build --preset tsan
ctest --preset tsan --output-on-failure
```

The final runs used private Unix sockets for IPC, fake niri and headless Sway. TSan suppressions cover calls from uninstrumented GLib, Pango, fontconfig and librsvg libraries, plus data-race reports with a frame in Mesa's uninstrumented `libgallium`; lock-order and JGT-only races are still reported. Because TSan cannot see the driver's own copy loops, TSan builds read every texture-upload byte in instrumented code before the GL call. Its presets exclude the decoder test that exercises the libpng/libjpeg `longjmp` path. Sanitizer builds do not build `jgt_gles_allocation_tests`. It replaces the global `operator new` to count heap allocations per frame, which conflicts with the sanitizer runtime's allocator: TSan's static runtime defines `operator new` itself. Debug, release and Clang builds run it. Automated compositor evidence is Tier 1. [TSan suppressions](tests/sanitizers/tsan.supp), [Recorded results](docs/reports/evidence/task-02/ORCHESTRATION.md)

## Parser fuzzing (Task 3, T9)

Every untrusted-input parser has a libFuzzer harness in [tests/fuzz](tests/fuzz). Each harness also checks the guarantees its parser gives consumers, not only the absence of crashes. A broken guarantee aborts through `JGT_FUZZ_CHECK`.

| Harness | Input surface | Checked guarantees |
|---|---|---|
| `bounded_json` | JSON DOM builder used by IPC, niri and pw-dump | Depth and node limits hold; accepted text is valid JSON; serialization round-trips under the same limits |
| `niri_protocol` | niri event stream and replies | Line splitting is independent of read boundaries; casts ≤ 4096; the active layout index is in range |
| `config_text` | `config.json`, shortcut chords | Validation is deterministic; chord normalization is idempotent and UTF-8 |
| `desktop_entry` | Desktop entries from any `XDG_DATA_DIRS` | Every argv element is UTF-8 without NUL; the executable is bare or absolute and has no `=`; the byte budget holds |
| `calculator` | Launcher queries | Results are short, printable ASCII |
| `notification_text` | Notification markup | Plain text ≤ 4096 bytes and UTF-8; truncation keeps a code-point-boundary prefix |
| `pipewire_dump` | pw-dump document stream | State is independent of chunk boundaries; node limits hold; defaults name a node of the right kind |
| `proc_files` | `/proc/pressure/memory`, `/proc/meminfo` | Finite percentages; consistent memory totals |
| `dbus_messages` | Property maps, PropertiesChanged, BlueZ managed objects, MPRIS, Notify, SNI, dbusmenu, NetworkManager path lists | Keys and types match the schema; text bounds and UTF-8; pixmap sizes match dimensions; menu depth, node count and unique ids |
| `image_decoder` | PNG, JPEG and WebP | Output is the requested size, premultiplied, with no colour channel above alpha |
| `svg_document` | SVG through the allowlist sanitizer and librsvg | Same as images |
| `theme_import` | Custom theme JSON imported by Studio and `jgtctl` | Import yields a typed error or a valid `user:` theme; export is deterministic and a fixed point of re-import; preview then cancel restores the active theme |
| `ipc_frames` | The real IPC server on a private socket | Every reply is one bounded frame with an id and exactly one of result or error; every error reply was reported to the rejection callback; a half-closed peer is closed within 5 s; a sensitive handler never runs |

`dbus_messages` is structure-aware: sd-bus has no public parser for raw wire bytes, so the input drives a generator that builds and seals a real message for the reader's expected signature. In half of the `{sv}` entries, the key comes from the reader's own schema with the signature it expects. One input in eight uses a random signature instead. `ipc_frames` runs the server on an event-loop thread in a private `/tmp/jgt-fuzz-ipc-*` runtime directory and removes it at exit. A run that crashes can leave this directory behind.

```sh
# Corpus replay. Every preset runs it as label `fuzz`, through a replay driver, without libFuzzer.
ctest --preset debug -L fuzz --output-on-failure
# libFuzzer build (Clang, ASan and UBSan, coverage instrumentation on every sanitized JGT target)
cmake --preset fuzz && cmake --build --preset fuzz && ctest --preset fuzz
# Bounded campaign: seconds per target (default 60), all or named targets, run in parallel
scripts/fuzz/run.sh 300
scripts/fuzz/run.sh 120 dbus_messages ipc_frames
# Source coverage that the seeds plus campaign corpora reach
scripts/fuzz/coverage.sh
# Regenerate the committed seeds from the unit-test fixtures. Seeds are added, never rewritten.
python3 -I scripts/fuzz/make_seeds.py
```

- **Inputs.** Campaigns only read [tests/fuzz/corpus](tests/fuzz/corpus). New inputs go to `build/fuzz/campaign/<target>`, reproducers to `build/fuzz/artifacts/<target>`.
- **Regression seeds.** A reproducer becomes a regression seed only after review. Name it by the first 16 hex digits of its SHA-256, and add a unit test for the fixed fault.
- **UBSan.** The `asan-ubsan` and `fuzz` test presets set `UBSAN_OPTIONS=halt_on_error=1`, so undefined behaviour fails the test instead of only printing a report.
- **Instrumentation.** `JGT_BUILD_FUZZERS` requires `JGT_SANITIZERS`. `jgt_enable_sanitizers` adds `-fsanitize=fuzzer-no-link` to the targets it sanitizes, so the coverage callbacks always have a runtime. Unsanitized helpers, such as `jgt_process_test_child`, stay uninstrumented. The whole `fuzz` build links.
- **Deterministic replay.** The replay driver sorts its inputs. In the `fuzz` preset, CTest passes libFuzzer a sorted list of the seed files, which it runs once each, in that order.
- **Unavailable code.** A harness whose code under test cannot start exits with status 78, for example `svg_document` without an SVG backend. CTest then reports it as skipped instead of passed. Status 77 cannot be used for this: libFuzzer exits with 77 when it finds a bug, and 70 on a timeout.
- **Theme import (OPEN).** Fuzzing of theme import and archive paths waits for the ThemeEngine import package (T5b).

## Resource soak (Task 3, T9)

[tests/integration/shell_soak.py](tests/integration/shell_soak.py) runs the shell in private headless Sway against a private fake niri socket and the shell's own IPC socket. It uses only the private runtime directory, never the live session. Each cycle:

- closes the fake niri and waits until the shell reports niri unavailable while it keeps its surfaces;
- starts a new fake niri with new app ids, alternating between one and two windows, and waits for the matching desktop state;
- runs eleven IPC cases, each on a new connection: a valid request, a malformed frame, invalid JSON, an unknown method, a second `hello`, an oversized header, a zero-length frame, a stream that ends inside a header or a body after complete requests, a request without `hello`, and a connection with no data. Every case checks the complete reply stream, not only the absence of a crash.

Every ten cycles, and once after the last cycle, the test fills all sixteen IPC connection slots, checks that a seventeenth connection is refused with `JGT-IPC-005`, and checks that the released slots can be used again.

After two warm-up cycles, the test records a baseline. When the run ends, it checks:

- the file descriptor and thread counts are within one of the baseline;
- resident memory grew by less than 2 MiB (unsanitized run only);
- each (module, code) diagnostic was logged no more than the logger's limit: a burst of 8, plus one per second;
- the desktop state is still healthy;
- `SIGTERM` gives exit status 0. In the sanitized run, LeakSanitizer turns a leak into a nonzero exit status.

```sh
ctest --preset debug -R '^shell_soak$' --output-on-failure            # 40 cycles, about 6 s
cmake --preset asan-ubsan -DJGT_ENABLE_ASAN_UBSAN_E2E=ON && cmake --build --preset asan-ubsan
ctest --preset asan-ubsan -R '^shell_soak_asan_ubsan$' --output-on-failure
# Longer probe, from tests/integration inside the private compositor wrapper
./headless-sway.sh python3 -E -B shell_soak.py <jgt-shell> --mesa-vendor <50_mesa.json> --cycles 1000
```

Labels: `integration`, `wayland` and `slow`. The evidence for the long probes is in [docs/reports/evidence/task-03/t9b/soak.md](docs/reports/evidence/task-03/t9b/soak.md). The Task 4 runs, with the inspector off and on and with a `/proc/<pid>/smaps` attribution of the long-probe RSS step, are in [docs/reports/evidence/task-04/soak.md](docs/reports/evidence/task-04/soak.md).
