# Final Task 3 benchmark (2026-12-06)

All three runs used the Phase 3 gate command, `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa OUT`.

- **Order.** Each run is 12 interleaved runs, six for JGT and six for QML, with no retries.
- **Checkout and machine.** Each run used a clean checkout. The discrete GPU stayed `suspended` before and after every run.
- **Status.** Every run finished `ok`; none was `contaminated`.
- **Graphics stack.** Mesa on i915 with GLES2. The render node is the boot-VGA one (`boot_vga_matched=True`), and software rendering is off.
- **Comparison.** Each run was compared with `regress.py` against [the Phase 3 baseline](../../../../../benchmarks/baselines/phase3-e12bdbe-product-mesa.json) (`e12bdbe`, six JGT runs).

## Runs

| Run | Commit | What differs | `gate.py` | `regress.py` |
|---|---|---|---|---|
| 1 | `0a14f8a` (main) | Nothing: the gate command as committed | PASS | FAIL: `frames.frame_cpu_us.p95` only |
| 2 | `af87638` (discarded) | A harness change meant to record startup-frame percentiles | PASS | FAIL: `frames.frame_cpu_us.p95` only |
| 3 | `f1be0d6` (`diag/dock-visible`, not merged) | The fixture sets `dock.autoHide=false`, as the baseline effectively had | PASS | PASS, 15/15 |

**Notes on runs 2 and 3.**

- **Run 2 is a repeat of run 1.**
  - It recorded no startup data, because the status reply does not carry `frame_cpu_us`; only the exit statistics do. The commit was therefore discarded.
  - Its source differs from `0a14f8a` only in `benchmarks/bench.py`. The binary hash differs only because `cmake/BuildInfo.cmake` embeds `git describe`.
- **Run 3 is a diagnostic.** It is not the gate command, and its fixture change is not merged.

## Phase 3 memory gate (run 1, `0a14f8a`)

| Check | Result |
|---|---|
| Median Pss_Anon, JGT / QML | 20.523 / 43.090 MiB = 47.63% (limit 50%): PASS |
| Median JGT private memory excluding clean file pages | 20.541 MiB (limit 30 MiB): PASS |
| Cold start to first presentation | 123.749 ms (limit 500 ms): PASS |
| Warm start to first presentation | 118.769 ms (informational) |
| RSS budgets (non-gating) | Idle 83.938 MiB and interactive 83.943 MiB. Lite misses both budgets (45 and 80 MiB), Balanced meets only interactive (100 MiB), Ultra misses idle (80 MiB) and meets interactive (150 MiB) |

Runs 2 and 3 also pass, at 48.45% and 48.42% of the QML Pss_Anon, with cold starts of 125.1 ms and 119.2 ms.

## Regression comparison

The table shows medians over six JGT runs, with [min, max] in brackets. A metric regresses when it exceeds its limit, which is the baseline median plus the tolerance in `regress.py`.

| Metric | Baseline `e12bdbe` | Run 1 `0a14f8a` | Run 3 (dock visible) | Limit |
|---|---:|---:|---:|---:|
| tree.pss_anon_kib | 20642 [20600, 20740] | 21016 [21012, 21020] | 21046 [21028, 21072] | 22698 |
| tree.private_excluding_clean_file_kib | 20656 [20612, 20752] | 21034 [21028, 21040] | 21058 [21040, 21084] | 22713 |
| tree.rss_kib | 82280 [82232, 82412] | 85952 [85476, 86152] | 86100 [85852, 86136] | 88442 |
| interaction.rss_peak_kib | 82300 [82248, 82420] | 85958 [85484, 86160] | 86100 [85864, 86176] | 88463 |
| idle.rss_growth_kib_per_min | 29.28 [0, 47.47] | 0 [0, 14.24] | 46.02 [33.23, 55.39] | 93.28 |
| cold_start.first_presentation_ms | 111 [106, 119.5] | 123.7 [114.3, 129.1] | 119.2 [108.3, 128] | 137.6 |
| idle.cpu_pct | 0 [0, 0.033] | 0.008 [0, 0.033] | 0.025 [0, 0.033] | 0.05 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 0 |
| idle.context_switches_per_s | 0.217 [0.15, 0.233] | 0.45 [0.45, 0.517] | 0.458 [0.433, 0.517] | 0.825 |
| interaction.cpu_ms_per_switch | 2.5 [1.5, 2.5] | 2 [2, 2.5] | 2.5 [2, 2.5] | 3.625 |
| interaction.frames_per_switch | 2 [2, 2.05] | **1** [1, 1] | 2 [2, 2] | 2.5 |
| interaction.ipc_reply_ms | 22.29 [21.74, 22.72] | 21.75 [21.15, 22.75] | 22.31 [21.22, 22.93] | 32.86 |
| frames.frame_cpu_us.p95 | 1946 [1031, 2268] | **5071** [2663, 5382] REGRESSION | 2079 [1720, 2359] | 2632 |
| tree.threads | 8 [8, 9] | 8 [8, 8] | 8 [8, 8] | 10 |
| tree.fds | 19 | 19 | 19 | 27 |

Run 2 flagged the same metric, at 5127 [4587, 5602] µs, and passed every other metric.

## Why run 1 flags `frame_cpu_us.p95`

1. **The dock surface is missing.** T6c (`7a8739d`) made the dock auto-hide by default, and the benchmark fixture uses the defaults. The surface list in run 1 is therefore `wallpaper, bar`, while the T9b attempt at `f8816fb` and run 3 show `wallpaper, bar, dock`. The Tier 2, shell E2E and soak configs already set `dock.autoHide=false` (`2a4441e`); the benchmark fixture does not.
2. **Fewer frames per switch means fewer samples.** Without the dock, a workspace switch repaints only the bar: one frame per switch instead of two. Each run then has 22 or 23 frame samples instead of 43 or 44.
3. **The percentile lands on a different rank.** The shell's p95 is nearest-rank: `sorted[ceil(0.95 n) - 1]` (`FrameSamples::json`, `apps/shell/shell.cpp`).
   - With n = 22 or 23, it selects the second-largest frame.
   - With n = 43 or 44, it selects the third-largest.
   
   The largest frames are a few milliseconds each, the steady-state frames a few hundred microseconds. The reported value therefore jumps once the rank lands on one of the few expensive frames.
4. **Run 3 restores the baseline's surface set.** The dock is pinned visible, which brings back two frames per switch and 43 samples. p95 is 2079 µs against 1946 µs (+6.9%, within tolerance), and every metric passes.

Per switch, run 1 does less work: 2 ms of CPU instead of 2.5 ms, with one frame instead of two.

## Observations within tolerance

These metrics are within tolerance or not gated, but they did grow.

- **Most expensive single frame.** `frames.frame_cpu_us.max` (not gated) went from a 4405 µs median in the baseline to 6234 µs in run 3 (+42%) and 6529 µs in run 1. The shell reports CPU per frame only in its exit statistics, so this report does not identify which frame that is. Its timing is consistent with a startup frame.
- **Median frame.** p50 went from 295 µs to 333 µs in run 3 (+13%).
- **Memory.**
  - Pss_Anon grew by 374–404 KiB and RSS by 3.7–3.8 MiB. Both are within tolerance.
  - Lite-profile RSS stays above its non-gating 45 MiB and 80 MiB budgets, as it was at the Phase 3 gate.
- **Idle context switches.** About 0.45/s instead of 0.22/s, within the 0.825/s limit.

## Status

- **Phase 3 memory gate:** PASS on the final revision.
- **Regression comparison with the gate command as committed:** FAIL on one metric, `frames.frame_cpu_us.p95`. The analysis above attributes it to the T6c change in the measured surface set, and run 3 confirms it: with the baseline's surface set, every metric passes.
- **What is left is an owner decision on the comparison method, not a code fix:**
  - pin `dock.autoHide=false` in the benchmark fixture, so that it measures the same surfaces as the baseline; or
  - record a new baseline for the auto-hide default by explicit decision, as `regress.py` requires.

  Nothing in the gate, the tolerances or the baseline was changed.

## Reproduce

Run from a clean checkout. The discrete GPU must be runtime-suspended, and no GPU monitor may hold it.

```sh
benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa build/bench/OUT
python3 benchmarks/gate.py build/bench/OUT/summary.json
python3 benchmarks/regress.py benchmarks/baselines/phase3-e12bdbe-product-mesa.json \
    build/bench/OUT/summary.json --variant jgt-product
```

For run 3, check out `diag/dock-visible` (`f1be0d6`).

Each run takes about 16 minutes, including an incremental Release build. Raw results (git-ignored) are in `build/bench/task3-final`, `task3-final-diag` and `task3-dock-visible` of the benchmark worktree.

Run 1 lasted from 17:13 to 17:27 UTC. Its JGT SHA-256 is `d39aa15bc9a865eadf4c8253714e2da15892cdca06b3319c3a32178fb07fc799`.
