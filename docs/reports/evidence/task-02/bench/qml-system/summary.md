# JGT subset benchmark

headless-gpu, renderer gles2, EGL vendor system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.666664 | 0.516665 | 0.799997 | 5 |
| idle.cpu_pct | 0.0166666 | 0.0166666 | 0.0333332 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 366496 | 332072 | 431080 | 5 |
| idle.rss_growth_kib_per_min | -198.33 | -432.791 | -90.1981 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.10133 | 0.0980868 | 0.105633 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 51964 | 51892 | 52048 | 5 |
| main.pss_file_kib | 53725 | 53702 | 53837 | 5 |
| main.pss_kib | 106038 | 105978 | 106085 | 5 |
| main.rss_kib | 197636 | 197508 | 197704 | 5 |
| main.threads | 23 | 23 | 24 | 5 |
| main.uss_kib | 74872 | 74792 | 75000 | 5 |
| startup_ms | 210.552 | 203.794 | 234.558 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 51964 | 51892 | 52048 | 5 |
| tree.pss_file_kib | 53725 | 53702 | 53837 | 5 |
| tree.pss_kib | 106038 | 105978 | 106085 | 5 |
| tree.rss_kib | 197636 | 197508 | 197704 | 5 |
| tree.threads | 23 | 23 | 24 | 5 |
| tree.uss_kib | 74872 | 74792 | 75000 | 5 |

