# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.533331 | 0.449999 | 0.749997 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 409656 | 335140 | 456144 | 5 |
| idle.rss_growth_kib_per_min | -37.7143 | -255.297 | 34.0219 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.105733 | 0.100134 | 0.114016 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 44528 | 44464 | 44628 | 5 |
| main.pss_file_kib | 29015 | 28942 | 29125 | 5 |
| main.pss_kib | 73826 | 73758 | 74033 | 5 |
| main.rss_kib | 155700 | 155408 | 155780 | 5 |
| main.threads | 23 | 23 | 24 | 5 |
| main.uss_kib | 57652 | 57592 | 57832 | 5 |
| startup_ms | 199.718 | 195.915 | 207.923 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 44528 | 44464 | 44628 | 5 |
| tree.pss_file_kib | 29015 | 28942 | 29125 | 5 |
| tree.pss_kib | 73826 | 73758 | 74033 | 5 |
| tree.rss_kib | 155700 | 155408 | 155780 | 5 |
| tree.threads | 23 | 23 | 24 | 5 |
| tree.uss_kib | 57652 | 57592 | 57832 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36048 | 36048 | 36048 | 36048 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 40320 | 8438 | 3220 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8872 | 667 | 192 | 168 | 0 |
| image_svg | 196 | 17 | 12 | 12 | 0 |
| qt | 32224 | 19340 | 12420 | 1544 | 0 |
| glib | 3364 | 170 | 72 | 72 | 0 |
| c_cpp_runtime | 4452 | 293 | 140 | 124 | 0 |
| executable | 2728 | 2212 | 1696 | 284 | 0 |
| other | 27388 | 6415 | 3780 | 3056 | 0 |

