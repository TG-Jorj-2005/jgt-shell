# Task 4 benchmark (R9, 2026-12-06 22:39–23:11 UTC)

Both runs used the Phase 3 gate command, `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa OUT`.

- **Order.** Each run has 12 interleaved runs, six for JGT and six for QML, with no retries.
- **Checkout.** A clean checkout in a separate worktree. `run_all.sh` does a clean Release build first.
- **Status.** All 24 runs are `ok`, and none is `dgpu_contaminated`. The discrete GPU recorded 0 ms of runtime activity during the idle windows.
- **Graphics stack.** Mesa 26.2.8 on i915 (`Mesa Intel(R) Graphics (RPL-S)`), GLES2, the boot-VGA render node, software rendering off.
- **Comparison.** Each run was compared with `regress.py` against [the Phase 3 baseline](../../../../benchmarks/baselines/phase3-e12bdbe-product-mesa.json) (`e12bdbe`, six JGT runs). The baseline, the tolerances and the gate were not changed.

## Runs

| Run | Commit | What differs | JGT SHA-256 | `gate.py` | `regress.py` |
|---|---|---|---|---|---|
| Gate | `9403af0` (main, full Task 4 code) | Nothing: the gate command as committed | `11e8d686…b0cb` | PASS | FAIL: `frames.frame_cpu_us.p95` only |
| Dock visible | `39aef2a`, a local cherry-pick of `f1be0d6` (`diag/dock-visible`) onto `9403af0`, not merged | The fixture sets `dock.autoHide=false`, as the baseline effectively had | `45404b4f…462c` | PASS | PASS, 15/15 |

The dock-visible commit changes only `benchmarks/bench.py`. Its binary hash differs because `cmake/BuildInfo.cmake` embeds `git describe`.

## Phase 3 memory gate

| Check | Gate run | Dock-visible run | Task 3 final (`0a14f8a`) |
|---|---|---|---|
| Median Pss_Anon, JGT / QML (limit 50%) | 20.707 / 43.039 MiB = 48.11% | 20.750 / 42.986 MiB = 48.27% | 47.63% |
| JGT private memory excluding clean file pages (limit 30 MiB) | 20.723 MiB | 20.764 MiB | 20.541 MiB |
| Cold start to first presentation (limit 500 ms) | 107.6 ms | 115.7 ms | 123.7 ms |
| Warm start to first presentation (informational) | 120.2 ms | 109.7 ms | 118.8 ms |
| RSS, idle and interactive (non-gating) | 84.05 MiB | 83.91 MiB | 83.94 MiB |

As in Phase 3 and Task 3, the Lite RSS budgets of 45 and 80 MiB, the Balanced idle budget of 60 MiB and the Ultra idle budget of 80 MiB are missed. The Balanced and Ultra interactive budgets are met. RSS budgets are non-gating.

## Regression comparison

The table shows medians over six JGT runs, with [min, max] in brackets. The limit is the baseline median plus the tolerance in `regress.py`.

| Metric | Baseline `e12bdbe` | Gate `9403af0` | Dock visible | Limit |
|---|---:|---:|---:|---:|
| tree.pss_anon_kib | 20642 [20600, 20740] | 21204 [21196, 21352] | 21248 [21224, 21260] | 22698 |
| tree.private_excluding_clean_file_kib | 20656 [20612, 20752] | 21220 [21212, 21368] | 21262 [21236, 21272] | 22713 |
| tree.rss_kib | 82280 [82232, 82412] | 86066 [85776, 86268] | 85920 [85784, 86056] | 88442 |
| interaction.rss_peak_kib | 82300 [82248, 82420] | 86070 [85776, 86268] | 85936 [85792, 86088] | 88463 |
| idle.rss_growth_kib_per_min | 29.28 [0, 47.47] | 20.84 [11.08, 24.79] | 45.36 [20.04, 50.11] | 93.28 |
| cold_start.first_presentation_ms | 111 [106, 119.5] | 107.6 [88.19, 122.7] | 115.7 [108.2, 134.1] | 137.6 |
| idle.cpu_pct | 0 [0, 0.033] | 0.017 [0.017, 0.033] | 0.025 [0.017, 0.033] | 0.05 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 0 |
| idle.context_switches_per_s | 0.217 [0.15, 0.233] | 0.675 [0.617, 0.900] | 0.583 [0.567, 0.667] | 0.825 |
| interaction.cpu_ms_per_switch | 2.5 [1.5, 2.5] | 2 [1.5, 2] | 2.75 [2.5, 3] | 3.625 |
| interaction.frames_per_switch | 2 [2, 2.05] | **1** [1, 1.05] | 2 [2, 2.05] | 2.5 |
| interaction.ipc_reply_ms | 22.29 [21.74, 22.72] | 25.96 [22.73, 27.18] | 22.16 [20.04, 23.03] | 32.86 |
| frames.frame_cpu_us.p95 | 1946 [1031, 2268] | **4822** [4509, 5124] REGRESSION | 1851 [1711, 2433] | 2632 |
| tree.threads | 8 [8, 9] | 8 [8, 9] | 8 [8, 8] | 10 |
| tree.fds | 19 | 22 [21, 22] | 22 [21, 22] | 27 |

## The `frame_cpu_us.p95` flag

The cause is the one Task 3 found, in [task-03/final/benchmark.md](../task-03/final/benchmark.md#why-run-1-flags-frame_cpu_usp95).

- Since T6c the dock auto-hides by default, and the benchmark fixture uses the defaults.
- A workspace switch therefore repaints only the bar: 22 frame samples per run instead of 44.
- The shell's nearest-rank p95 then selects the second-largest frame, which is one of the few startup-sized frames.

The dock-visible run restores the baseline's surface set and passes every metric, with p95 at 1851 µs (−4.9% against the baseline).

Like-for-like frame cost against the Task 3 dock-visible run (run 3 at `f1be0d6`):

| Metric | Task 3 dock visible | Task 4 dock visible |
|---|---:|---:|
| frame p50 | 333 µs | 343 µs [266, 377] |
| frame p95 | 2079 µs | 1851 µs |
| frame max (not gated) | 6234 µs | 6200 µs |

The gate run's p50 of 476 µs is not a like-for-like number. Without the dock, the sample is mostly bar frames.

## Changes from Task 3, within tolerance

- **Descriptors: 19 → 22.** Task 4 holds three descriptors for the shell's whole lifetime: the PSI trigger on `/proc/pressure/memory` (R3) and two supervision directory descriptors (R2). This matches the soak ([soak.md](soak.md)).
- **Pss_Anon: +190–200 KiB over Task 3 (21016 and 21046 KiB), +560–610 KiB over the Phase 3 baseline.** This is within tolerance. It was not attributed further.
- **Idle context switches: 0.45/s in Task 3, now 0.58–0.68/s.** This is within the 0.825/s limit, and below the QML shell's 0.758/s in the same runs. Idle CPU stays at 0.017–0.025% of one logical CPU, against a 0.1% target.
  - The source is not attributed in the benchmark environment.
  - A follow-up check traced an idle Release shell at `9403af0` with `strace` for 60 s, in private headless Sway with llvmpipe and without the benchmark's niri, D-Bus or PipeWire.
    - The PSI descriptor did not fire.
    - The main thread woke five times: at the minute boundary for the clock, and twice for each of two timers about 30 s apart. Those timers are consistent with the 30 s maximum reconnect backoff of absent services in that environment.
    - The PSI trigger is therefore not shown to be the source.
  - Attribution in the benchmark environment is a Task 5 profiling item.
  - Per-thread wakeup attribution is part of the Task 5 profiling plan.

## Status

- **Phase 3 memory gate:** PASS on the final Task 4 revision.
- **Regression comparison with the committed gate command:** FAIL on one metric, `frames.frame_cpu_us.p95`. The cause is the Task 3 surface-set change, and the dock-visible run passes all 15 metrics.
- **Owner decision, carried over from Task 3:** pin `dock.autoHide=false` in the benchmark fixture, or record a new baseline for the auto-hide default.

## Reproduce

Run from a clean checkout. The discrete GPU must be runtime-suspended, and no GPU monitor may hold it.

```sh
benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa OUT
python3 benchmarks/gate.py OUT/summary.json
python3 benchmarks/regress.py benchmarks/baselines/phase3-e12bdbe-product-mesa.json OUT/summary.json
```

For the dock-visible run, cherry-pick `f1be0d6` onto the revision under test first. Each run takes about 16 minutes, including the clean Release build. Raw results are git-ignored, in the lead's `.dev/bench-t4-gate` and `.dev/bench-t4-dock`.

The Release build reports 6 GCC `-Wmaybe-uninitialized` warnings in `tests/integration/clipboard_smoke.cpp`. They come from libstdc++ `std::move_only_function` moves at `-O2`, the class of warning recorded in Task 2. That test file is unchanged since Task 3, and product code has 0 warnings.
