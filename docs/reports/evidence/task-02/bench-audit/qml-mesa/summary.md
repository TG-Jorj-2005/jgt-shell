# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.616666 | 0.466665 | 0.683331 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333333 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 24594 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 395564 | 345124 | 778700 | 5 |
| idle.rss_growth_kib_per_min | 42.1977 | -235.781 | 98.3734 | 5 |
| interaction.cpu_ms_per_switch | 5 | 4 | 5.5 | 5 |
| interaction.event_dispatch_ms | 0.088242 | 0.0816219 | 0.103814 | 5 |
| main.fds | 35 | 35 | 36 | 5 |
| main.pss_anon_kib | 44532 | 44456 | 44592 | 5 |
| main.pss_file_kib | 44523 | 44382 | 44775 | 5 |
| main.pss_kib | 89417 | 89218 | 89550 | 5 |
| main.rss_kib | 155788 | 155552 | 155928 | 5 |
| main.threads | 23 | 23 | 23 | 5 |
| main.uss_kib | 70244 | 69932 | 70364 | 5 |
| startup_ms | 193.077 | 185.023 | 196.991 | 5 |
| tree.fds | 35 | 35 | 36 | 5 |
| tree.pss_anon_kib | 44532 | 44456 | 44592 | 5 |
| tree.pss_file_kib | 44523 | 44382 | 44775 | 5 |
| tree.pss_kib | 89417 | 89218 | 89550 | 5 |
| tree.rss_kib | 155788 | 155552 | 155928 | 5 |
| tree.threads | 23 | 23 | 23 | 5 |
| tree.uss_kib | 70244 | 69932 | 70364 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36064 | 36064 | 36064 | 36064 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 39984 | 11730 | 4152 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8904 | 954 | 224 | 168 | 0 |
| image_svg | 188 | 20 | 12 | 12 | 0 |
| qt | 32360 | 24588 | 18104 | 1544 | 0 |
| glib | 3376 | 270 | 92 | 72 | 0 |
| c_cpp_runtime | 4500 | 425 | 184 | 124 | 0 |
| executable | 2792 | 2206 | 1620 | 284 | 0 |
| other | 27588 | 13045 | 9788 | 3056 | 0 |

