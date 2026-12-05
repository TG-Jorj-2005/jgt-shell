# JGT subset benchmark

headless-gpu, renderer gles2, EGL vendor system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 6617.76 | 4826.91 | 7315.16 | 5 |
| frames.frame_cpu_us.p50 | 489.744 | 407.604 | 493.662 | 5 |
| frames.frame_cpu_us.p95 | 2123.33 | 1374.37 | 3202.18 | 5 |
| frames.frame_cpu_us.p99 | 6617.76 | 4826.91 | 7315.16 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 49 | 5 |
| frames.frames_skipped_idle | 85 | 85 | 88 | 5 |
| frames.presented_interval_us.p50 | 250006 | 249985 | 250023 | 5 |
| frames.presented_interval_us.p95 | 1.63607e+07 | 8.94848e+06 | 3.03716e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00017e+07 | 7.00013e+07 | 7.0004e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.0333332 | 5 |
| idle.cpu_pct | 0 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 217776 | 210184 | 279188 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2.5 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.103011 | 0.101208 | 0.115686 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.20837 | 1.18792 | 1.33974 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 16 | 16 | 16 | 5 |
| main.pss_anon_kib | 27816 | 27812 | 28092 | 5 |
| main.pss_file_kib | 22415 | 22279 | 22454 | 5 |
| main.pss_kib | 50284 | 50265 | 50409 | 5 |
| main.rss_kib | 119744 | 119620 | 119904 | 5 |
| main.threads | 7 | 7 | 8 | 5 |
| main.uss_kib | 29980 | 29952 | 30196 | 5 |
| startup_ms | 103.274 | 92.4114 | 117.091 | 5 |
| tree.fds | 16 | 16 | 16 | 5 |
| tree.pss_anon_kib | 27816 | 27812 | 28092 | 5 |
| tree.pss_file_kib | 22415 | 22279 | 22454 | 5 |
| tree.pss_kib | 50284 | 50265 | 50409 | 5 |
| tree.rss_kib | 119744 | 119620 | 119904 | 5 |
| tree.threads | 7 | 7 | 8 | 5 |
| tree.uss_kib | 29980 | 29952 | 30196 | 5 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
