# JGT subset benchmark

nested-niri, EGL vendor system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt

4 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 4 |
| frames.draw_calls | 325 | 325 | 325 | 4 |
| frames.frame_cpu_us.max | 5241.37 | 5104.69 | 5700.27 | 4 |
| frames.frame_cpu_us.p50 | 327.004 | 323.705 | 348.649 | 4 |
| frames.frame_cpu_us.p95 | 2002.02 | 1403.03 | 2070.51 | 4 |
| frames.frame_cpu_us.p99 | 5241.37 | 5104.69 | 5700.27 | 4 |
| frames.frame_cpu_us.samples | 43 | 43 | 43 | 4 |
| frames.frames_rendered | 44 | 44 | 44 | 4 |
| frames.frames_skipped_idle | 56 | 53 | 57 | 4 |
| frames.presented_interval_us.p50 | 250012 | 250000 | 250041 | 4 |
| frames.presented_interval_us.p95 | 2.72016e+07 | 2.02265e+07 | 3.4172e+07 | 4 |
| frames.presented_interval_us.p99 | 7.00295e+07 | 7.00271e+07 | 7.00348e+07 | 4 |
| frames.presented_interval_us.samples | 41 | 41 | 41 | 4 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 4 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.0666665 | 4 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 4 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 4 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 4 |
| idle.gpu_render_busy_ns | 262548 | 218400 | 304044 | 4 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 4 |
| interaction.cpu_ms_per_switch | 1 | 1 | 1.5 | 4 |
| main.fds | 16 | 16 | 16 | 4 |
| main.pss_anon_kib | 28072 | 28048 | 28336 | 4 |
| main.pss_file_kib | 19112 | 19105 | 19122 | 4 |
| main.pss_kib | 47216 | 47177 | 47478 | 4 |
| main.rss_kib | 120400 | 120332 | 120576 | 4 |
| main.threads | 7 | 7 | 8 | 4 |
| main.uss_kib | 29684 | 29620 | 29960 | 4 |
| startup_ms | 102.18 | 96.7247 | 127.229 | 4 |
| tree.fds | 16 | 16 | 16 | 4 |
| tree.pss_anon_kib | 28072 | 28048 | 28336 | 4 |
| tree.pss_file_kib | 19112 | 19105 | 19122 | 4 |
| tree.pss_kib | 47216 | 47177 | 47478 | 4 |
| tree.rss_kib | 120400 | 120332 | 120576 | 4 |
| tree.threads | 7 | 7 | 8 | 4 |
| tree.uss_kib | 29684 | 29620 | 29960 | 4 |

- 4 of 4 samples exceeded the Lite RSS (KiB) budget of 46080.
- 4 of 4 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 4 samples exceeded the Idle CPU (%) budget of 0.1.
