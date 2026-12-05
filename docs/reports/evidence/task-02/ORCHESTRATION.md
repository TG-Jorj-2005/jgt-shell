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

## Final audit (2026-12-05, after the report draft)

- **Codex part 1** (task e393097e, first call, write mode, effort xhigh). It added build provenance, graphics-stack identity and memory attribution to the benchmark harness. It ended at the 600 s timeout with its changes in place. A timed-out call records no token counts. Claude reviewed and adjusted the changes and committed them as `d2c5c44`.
- **Codex part 2A** (task e393097e). Read-only independent audit of the implementation and benchmark method at `d2c5c44`: 319.8 s, 2,950,851 input tokens (208,195 uncached), 13,630 output tokens, 55 steps. Verdict: NO-GO for Phase 3 entry. Saved as `AUDIT-PART-2A.md`.
- **Verified matrix at `d2c5c44`.** Claude ran it with `benchmarks/run_all.sh`. All 20 runs were valid, and the results are kept in `bench-audit/`. The matrix showed that the `574741d` numbers are not reproducible from host-independent factors; see AUDIT.md §3.2.
- **Codex part 2B, step 1.** Write mode. It reached the Codex plan's usage limit after 133.4 s, and the reset time given was 15:06. Its partial changes (the wallpaper ledger and the `-Wshadow` renames) were reviewed and kept. Claude completed the remaining fixes in `6a2127d`.
- **Claude's checks.**
  - **Heap profile.** Two Valgrind Massif profiles of the release binary (SHA-256 prefix `24b726d8`), in a private headless Sway on the boot-VGA node, with 0 ms of dGPU activity. The first attempt stalled for 50 s in `ld.so`, because Valgrind queried debuginfod for every library. The reruns used `env -u DEBUGINFOD_URLS`.
  - **Host check.** A read-only check of which host processes map the NVIDIA EGL libraries, and how much of them is still resident.
  - **Mutation check.** The new ledger assertions were confirmed to fail with the reservation disabled.
- **Interrupted benchmark.** The first matrix at `6a2127d` stopped during its second run, when the previous Claude session ended. It is kept outside the repository and not used. The matrix was rerun detached with `setsid`.

### Final test status at `6a2127d` (Claude's runs)

| Run | Result |
|---|---|
| debug (GCC 16) | 110/110, 0 warnings in the incremental rebuild of the changed files |
| debug-clang (Clang 23) | 110/110, 0 warnings |
| asan-ubsan (with `ASAN_OPTIONS=detect_leaks=1` and the shell E2E variant) | 107/107 |
| tsan | 105/105, with the same documented exclusion |
| release (`run_all.sh`, fresh, clean-first) | Built. 14 GCC `-Wmaybe-uninitialized` warnings, all in `tests/unit/` inside libstdc++ `std::move_only_function` moves at `-O2`. Product code has 0 warnings. |

In both sanitizer builds, the LunaSVG branch of one SVG unit test reports "skipped", because those builds compile only librsvg.

### Codex final review and fixes (`1f4cda7`)

- **Codex final review** (task 2d50dc4d, level 3, read-only, effort high). It reviewed `6a2127d` and the audit draft: 168.3 s, 928,694 input tokens (105,654 uncached), 7,299 output tokens, 29 steps. It agreed with the CONDITIONAL GO. It reported four Medium findings and one Low: archive pruning could remove user files that only share the prefix; retention can race and the scan is linear; outcome reporting after publication; a refused wallpaper replacement and blank outputs; and the unchecked `--render-node`. It also corrected several evidence statements, which were applied to the audit.
- **Budget refusal.** A second call on 2d50dc4d was refused with exit 4, because the review had used the task's 400k-token budget. Per the user's standing instruction for this project, the fixes ran as a new task.
- **Codex fix package** (task 3401eeb0, level 5, write mode, effort high): 357.1 s, 1,358,944 input tokens (91,616 uncached), 15,956 output tokens, 44 steps. In its sandbox, 13 of 91 unit tests failed only because they could not bind a Unix socket. Claude reviewed the diff and committed it as `1f4cda7`. What stays open is recorded in AUDIT.md §6.
- **Final benchmark matrix at `1f4cda7`.** Claude ran `benchmarks/run_all.sh` detached with `setsid`. The fresh `--clean-first` Release build succeeded. All 20 runs were valid, with JGT SHA-256 `32d3b13868a91c1b…`, and no run recorded dGPU activity. The results are in `bench-final/`. The `6a2127d` matrix moved to `bench-6a2127d/`.

### Final test status at `1f4cda7` (Claude's runs)

| Run | Result |
|---|---|
| debug (GCC 16) | Full clean rebuild of 52 translation units with 0 warnings. 110/110. |
| debug-clang (Clang 23) | 13 affected translation units rebuilt with 0 warnings. 110/110. |
| asan-ubsan (with `ASAN_OPTIONS=detect_leaks=1` and the shell E2E variant) | 107/107 |
| tsan | 105/105, with the same documented exclusion |
| release (`run_all.sh`, fresh, clean-first) | Built. 14 GCC `-Wmaybe-uninitialized` warnings from libstdc++ `move.h`, all in three unit-test translation units: `os/worker_pool.cpp`, `engine/images.cpp` and `niri/adapter.cpp`. Product code has 0. |
| `benchmarks/bench.py --self-test` | Passed, including the render-node refusal cases. |
