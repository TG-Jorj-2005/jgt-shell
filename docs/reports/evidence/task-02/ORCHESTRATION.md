# Task 2 orchestration record (facts for the report)

Recorded by Claude (orchestrator). Times are local, from 2026-12-04 to 2026-12-05.

## Roles and approvals

- User approvals for Task 2, given 2026-12-04 at about 23:20 (OPEN-2, OPEN-3 and OPEN-4 resolved):
  - Workspace `~/Projects/jgt-shell`, a new local git repo on branch `main`, never pushed.
  - Licence: MIT.
  - The full Task 2 development package set was installed with `pkexec dnf`. See `dnf-transaction.txt`.
- Codex usage:
  - At first, short Codex reviews only.
  - During implementation, the user asked to use Codex usage first and Claude's after it ("Claude at 92% usage"). From then on, Codex implemented each work package with `--write`. Claude wrote the briefs, verified, fixed integration issues and committed.
  - Later, the user asked for "very high" reasoning (`--effort xhigh`) for test work, after the laptop lock screen disturbed the benchmark.
- OPEN-5 (the memory gating metric) and OPEN-9 (`~/Documents/jgt-shell-phase0`) are still open. Task 2 did not touch that folder.

## Peer usage (ai-peer usage database)

- Codex calls since 2026-12-04 23:20: 17, all in write mode, 146 minutes of wall time in total.
  - 10 calls ended at the 600 s timeout. Each was followed by a continuation call.
  - 1 call failed at the Codex plan's usage limit; the reset time given was 02:40.
- Tokens recorded for completed calls only: input 8,879,596 (8,352,128 cached, 527,468 uncached), output 115,512. Calls that timed out record no token counts.
- Calls per package, with task IDs:

  | Package | Calls | Task |
  |---|---:|---|
  | P1 | 2 | de7a298e |
  | P2 | 2 | aae141ae |
  | P3 | 2 | c89fbe9b |
  | P4a | 2, the second at the usage limit | 23aec756 |
  | P5 | 1 | fe3ecc97 |
  | P6a + P6b | 2 | c2b33808 |
  | Benchmark rework + E2E tests | 2, xhigh | 8dd610d8 |
  | Security review | 2, xhigh then high | 6a80d0a0 |
  | P4b | 2, xhigh | 338f1aa4 |

- Codex's sandbox cannot bind or connect Unix sockets. Claude therefore ran every Wayland, IPC, fake-niri and benchmark test outside the sandbox.

## Claude's verification and fixes, by package

- **P1:** re-ran ASan with LeakSanitizer enabled (the sandbox had it disabled) and ran TSan: 21/21 each.
- **P2:**
  - Ran the 7 IPC tests that the sandbox could not run: all passed.
  - Checked `jgt-gpu-probe` on the live session: Mesa Intel, GLES 3.2, robustness. The dGPU stayed suspended.
  - Confirmed that `jgtctl doctor` created no directories in the real XDG locations.
- **P3:** confirmed that the headless-sway Wayland smoke test, the llvmpipe pixel-readback test and the GPU-init failure test really ran rather than being skipped.
- **P5:**
  - Fixed the fake niri server. It treated EPIPE as a harness fault, but the adapter had legitimately cancelled an obsolete-generation `Outputs` request.
  - Added narrow TSan `called_from_lib` suppressions for uninstrumented GLib, GObject, Pango and fontconfig worker threads.
- **P6b:** fixed the QML readiness probe. `QsWindow.window` is the panel interface, so the code now uses `Window.window` and its `frameSwapped` signal.
- **Benchmark:**
  - The first full run used nested niri on the live desktop. The host idle policy dims the screen and locks it after a few minutes on battery, which stalled the nested compositor, and 4 of 16 runs failed. The run was aborted and kept as raw evidence in `bench-aborted-host-lock/`.
  - The benchmark moved to a private headless sway on the boot GPU, with a deterministic fake niri. Claude did not change or inhibit the user's lock policy, because doing so would weaken security.
- **dGPU wake:** under the default glvnd vendor order, wlroots' EGL device enumeration in the headless sway kept the NVIDIA dGPU active (7.3 s within 8 s). With Mesa pinned for the private compositor only, it was 0 ms. That pin was applied to the test compositor alone. The targets' EGL environment is the variable under test.
- **Mesa what-if variant:** Claude re-enabled `--egl-vendor mesa` in the benchmark. It applies `__EGL_VENDOR_LIBRARY_FILENAMES` identically to both targets.
  - `jgt-shell` does not yet implement `graphics.eglVendor=mesa` itself. It logs JGT-GPU-006 and keeps the system order. Implementing it needs a main-device check (dmabuf feedback) before EGL loads.
- **Hotplug test flakiness:** after the review fixes, the lifecycle E2E test sometimes failed its 2 MiB RSS assertion (4 of 24 runs).
  - Claude probed the cause (`hotplug-rss-probe.txt`). glibc's dynamic mmap threshold made RSS oscillate between baseline and about +10 MiB. With a fixed threshold, 800 cycles plateaued at +2.4 MiB with no linear trend.
  - The test now pins the threshold for the shell process and keeps the assertion: 30/30 passes.
- **P4b TSan:**
  - Claude extended the `called_from_lib` list to libgio and librsvg. The list previously ignored libglib's lock but not libgio's unlock.
  - One decoder test is excluded from the TSan presets only. libpng and libjpeg longjmp out of uninstrumented code, and TSan aborts in its LongJmp interceptor. That is a tool limitation, not a race.

## Final test status (Claude's runs, 2026-12-05)

| Run | Result |
|---|---|
| debug (GCC 16) | 108/108 |
| debug-clang (Clang 23, 0 warnings) | 108/108 |
| asan-ubsan (with `ASAN_OPTIONS=detect_leaks=1`) | 105/105. The shell E2E ASan variant (`-DJGT_ENABLE_ASAN_UBSAN_E2E=ON`) passed. |
| tsan | 103/103, with one documented exclusion |

## Environment side effects to report

- The dnf transaction (`dnf-transaction.txt`) upgraded fontconfig to 2.18.4. It also pulled in foot, wmenu, xdg-desktop-portal-wlr and sway-systemd as dependencies, and invalidated a pending offline update transaction. To reschedule that transaction, run `dnf5daemon-server`.
- `~/.vscode/settings.json` gained `files.watcherExclude` entries for `Projects/jgt-shell/build/**` and `Projects/jgt-shell/.dev/**`. The backup is `~/.vscode/settings.json.bak-2026-12-04-jgt`.
- The repository's local git identity was copied from the QML repository's local config, because no global git identity exists.
- No system services, drivers, PAM settings, power policy or lock settings were changed. The QML shell and its config were only read: `NiriService.qml` was inspected to match the transport.
