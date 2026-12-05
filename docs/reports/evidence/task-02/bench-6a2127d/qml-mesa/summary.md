# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.583331 | 0.566664 | 0.666664 | 5 |
| idle.cpu_pct | 0 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 739544 | 308464 | 790868 | 5 |
| idle.rss_growth_kib_per_min | -216.792 | -243.692 | -200.176 | 5 |
| interaction.cpu_ms_per_switch | 6 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.103601 | 0.101978 | 0.110157 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 44576 | 44540 | 44664 | 5 |
| main.pss_file_kib | 21666 | 21551 | 21701 | 5 |
| main.pss_kib | 66519 | 66473 | 66629 | 5 |
| main.rss_kib | 155832 | 155796 | 156116 | 5 |
| main.threads | 23 | 23 | 23 | 5 |
| main.uss_kib | 46112 | 46008 | 46164 | 5 |
| startup_ms | 191.306 | 182.494 | 212.96 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 44576 | 44540 | 44664 | 5 |
| tree.pss_file_kib | 21666 | 21551 | 21701 | 5 |
| tree.pss_kib | 66519 | 66473 | 66629 | 5 |
| tree.rss_kib | 155832 | 155796 | 156116 | 5 |
| tree.threads | 23 | 23 | 23 | 5 |
| tree.uss_kib | 46112 | 46008 | 46164 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36108 | 36108 | 36108 | 36108 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 40248 | 8334 | 3152 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8880 | 655 | 172 | 168 | 0 |
| image_svg | 188 | 17 | 12 | 12 | 0 |
| qt | 32308 | 12876 | 2504 | 1544 | 0 |
| glib | 3376 | 165 | 72 | 72 | 0 |
| c_cpp_runtime | 4500 | 298 | 124 | 124 | 0 |
| executable | 2792 | 1654 | 516 | 284 | 0 |
| other | 27500 | 6199 | 3396 | 3056 | 0 |

