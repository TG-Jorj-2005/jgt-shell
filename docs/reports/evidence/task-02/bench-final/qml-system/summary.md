# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.533331 | 0.433332 | 0.633332 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333333 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 24558 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 765128 | 643240 | 810524 | 5 |
| idle.rss_growth_kib_per_min | -144.528 | -865.843 | 55.1207 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5 | 6.5 | 5 |
| interaction.event_dispatch_ms | 0.106159 | 0.101738 | 0.107601 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 51976 | 51924 | 52216 | 5 |
| main.pss_file_kib | 29802 | 29699 | 29869 | 5 |
| main.pss_kib | 82086 | 81935 | 82348 | 5 |
| main.rss_kib | 197576 | 197332 | 197792 | 5 |
| main.threads | 23 | 23 | 24 | 5 |
| main.uss_kib | 52928 | 52860 | 53240 | 5 |
| startup_ms | 215.344 | 204.173 | 239.699 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 51976 | 51924 | 52216 | 5 |
| tree.pss_file_kib | 29802 | 29699 | 29869 | 5 |
| tree.pss_kib | 82086 | 81935 | 82348 | 5 |
| tree.rss_kib | 197576 | 197332 | 197792 | 5 |
| tree.threads | 23 | 23 | 24 | 5 |
| tree.uss_kib | 52928 | 52860 | 53240 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 38548 | 38548 | 38548 | 38548 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 79064 | 20812 | 8084 | 8080 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8876 | 1134 | 168 | 168 | 0 |
| image_svg | 188 | 23 | 12 | 12 | 0 |
| qt | 32348 | 12397 | 1840 | 1544 | 0 |
| glib | 3372 | 184 | 72 | 72 | 0 |
| c_cpp_runtime | 4600 | 371 | 136 | 136 | 0 |
| executable | 2808 | 1636 | 456 | 284 | 0 |
| other | 27672 | 6740 | 3604 | 3068 | 0 |

