# JGT subset benchmark

nested-niri, EGL vendor system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml

4 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 4 |
| idle.context_switches_per_s | 0.541665 | 0.499999 | 0.799998 | 4 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333333 | 4 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 4 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 4 |
| idle.gpu_render_busy_ns | 408902 | 312884 | 548496 | 4 |
| idle.rss_growth_kib_per_min | -648.924 | -922.55 | -11.6044 | 4 |
| interaction.cpu_ms_per_switch | 5 | 4.5 | 5.5 | 4 |
| main.fds | 35 | 35 | 35 | 4 |
| main.pss_anon_kib | 52030 | 51748 | 52220 | 4 |
| main.pss_file_kib | 50280 | 50181 | 50355 | 4 |
| main.pss_kib | 102530 | 102354 | 102863 | 4 |
| main.rss_kib | 197554 | 197452 | 197928 | 4 |
| main.threads | 23 | 23 | 24 | 4 |
| main.uss_kib | 74210 | 74000 | 74464 | 4 |
| startup_ms | 260.256 | 234.358 | 4325.96 | 4 |
| tree.fds | 35 | 35 | 35 | 4 |
| tree.pss_anon_kib | 52030 | 51748 | 52220 | 4 |
| tree.pss_file_kib | 50280 | 50181 | 50355 | 4 |
| tree.pss_kib | 102530 | 102354 | 102863 | 4 |
| tree.rss_kib | 197554 | 197452 | 197928 | 4 |
| tree.threads | 23 | 23 | 24 | 4 |
| tree.uss_kib | 74210 | 74000 | 74464 | 4 |

