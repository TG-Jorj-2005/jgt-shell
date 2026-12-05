# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.549998 | 0.516666 | 0.666664 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333332 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 414856 | 342732 | 422032 | 5 |
| idle.rss_growth_kib_per_min | -587.606 | -852.921 | -208.879 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5 | 5.5 | 5 |
| interaction.event_dispatch_ms | 0.100852 | 0.0967519 | 0.106952 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 51764 | 51616 | 52256 | 5 |
| main.pss_file_kib | 35200 | 35145 | 35229 | 5 |
| main.pss_kib | 87277 | 87118 | 87713 | 5 |
| main.rss_kib | 196900 | 196556 | 197080 | 5 |
| main.threads | 23 | 23 | 25 | 5 |
| main.uss_kib | 65904 | 65696 | 66332 | 5 |
| startup_ms | 201.87 | 198.851 | 250.351 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 51764 | 51616 | 52256 | 5 |
| tree.pss_file_kib | 35200 | 35145 | 35229 | 5 |
| tree.pss_kib | 87277 | 87118 | 87713 | 5 |
| tree.rss_kib | 196900 | 196556 | 197080 | 5 |
| tree.threads | 23 | 23 | 25 | 5 |
| tree.uss_kib | 65904 | 65696 | 66332 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 38336 | 38336 | 38336 | 38336 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 79068 | 19148 | 8340 | 8080 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8856 | 658 | 168 | 168 | 0 |
| image_svg | 188 | 17 | 12 | 12 | 0 |
| qt | 32200 | 19752 | 13228 | 1544 | 0 |
| glib | 3360 | 168 | 72 | 72 | 0 |
| c_cpp_runtime | 4552 | 306 | 152 | 136 | 0 |
| executable | 2728 | 2220 | 1712 | 284 | 0 |
| other | 27436 | 6429 | 3804 | 3068 | 0 |

