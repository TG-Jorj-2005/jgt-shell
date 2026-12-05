# JGT subset benchmark

headless-gpu, renderer gles2, EGL vendor mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.566666 | 0.466665 | 0.683331 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333332 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 421980 | 339248 | 533468 | 5 |
| idle.rss_growth_kib_per_min | -220.484 | -246.593 | -23.2088 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.103557 | 0.0985798 | 0.105058 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 44452 | 44388 | 45456 | 5 |
| main.pss_file_kib | 42225 | 42159 | 42272 | 5 |
| main.pss_kib | 87008 | 86915 | 87985 | 5 |
| main.rss_kib | 156024 | 155736 | 156876 | 5 |
| main.threads | 23 | 23 | 23 | 5 |
| main.uss_kib | 66996 | 66952 | 68032 | 5 |
| startup_ms | 193.499 | 183.323 | 205.679 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 44452 | 44388 | 45456 | 5 |
| tree.pss_file_kib | 42225 | 42159 | 42272 | 5 |
| tree.pss_kib | 87008 | 86915 | 87985 | 5 |
| tree.rss_kib | 156024 | 155736 | 156876 | 5 |
| tree.threads | 23 | 23 | 23 | 5 |
| tree.uss_kib | 66996 | 66952 | 68032 | 5 |

