# JGT subset benchmark

nested-niri, EGL vendor mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 325 | 325 | 335 | 5 |
| frames.frame_cpu_us.max | 4903.16 | 4685.11 | 6986.27 | 5 |
| frames.frame_cpu_us.p50 | 328.316 | 263.48 | 382.888 | 5 |
| frames.frame_cpu_us.p95 | 2027.18 | 1690.84 | 2244.49 | 5 |
| frames.frame_cpu_us.p99 | 4903.16 | 4685.11 | 6986.27 | 5 |
| frames.frame_cpu_us.samples | 43 | 43 | 44 | 5 |
| frames.frames_rendered | 44 | 44 | 45 | 5 |
| frames.frames_skipped_idle | 57 | 51 | 64 | 5 |
| frames.presented_interval_us.p50 | 250030 | 249983 | 250056 | 5 |
| frames.presented_interval_us.p95 | 2.48893e+07 | 1.17691e+07 | 2.94414e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00283e+07 | 7.00232e+07 | 7.00376e+07 | 5 |
| frames.presented_interval_us.samples | 41 | 41 | 42 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333333 | 0.0333332 | 0.0333333 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0001 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 187096 | 145132 | 305396 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 1.5 | 1 | 2 | 5 |
| main.fds | 16 | 16 | 16 | 5 |
| main.pss_anon_kib | 20948 | 20936 | 21212 | 5 |
| main.pss_file_kib | 10581 | 10530 | 10614 | 5 |
| main.pss_kib | 31575 | 31496 | 31819 | 5 |
| main.rss_kib | 79084 | 78740 | 79204 | 5 |
| main.threads | 7 | 7 | 8 | 5 |
| main.uss_kib | 22552 | 22484 | 22796 | 5 |
| startup_ms | 110.347 | 91.075 | 125.423 | 5 |
| tree.fds | 16 | 16 | 16 | 5 |
| tree.pss_anon_kib | 20948 | 20936 | 21212 | 5 |
| tree.pss_file_kib | 10581 | 10530 | 10614 | 5 |
| tree.pss_kib | 31575 | 31496 | 31819 | 5 |
| tree.rss_kib | 79084 | 78740 | 79204 | 5 |
| tree.threads | 7 | 7 | 8 | 5 |
| tree.uss_kib | 22552 | 22484 | 22796 | 5 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
