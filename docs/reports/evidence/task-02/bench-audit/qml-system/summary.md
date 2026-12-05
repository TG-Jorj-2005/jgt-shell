# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.533331 | 0.466665 | 0.699999 | 5 |
| idle.cpu_pct | 0.0166666 | 0.0166666 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 740376 | 627328 | 768144 | 5 |
| idle.rss_growth_kib_per_min | -443.868 | -751.649 | -147.429 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.100338 | 0.0976437 | 0.104053 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 51996 | 51592 | 52092 | 5 |
| main.pss_file_kib | 78265 | 78254 | 78381 | 5 |
| main.pss_kib | 130573 | 130158 | 130741 | 5 |
| main.rss_kib | 197108 | 196732 | 197408 | 5 |
| main.threads | 23 | 23 | 24 | 5 |
| main.uss_kib | 111348 | 110940 | 111520 | 5 |
| startup_ms | 219.825 | 198.808 | 230.507 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 51996 | 51592 | 52092 | 5 |
| tree.pss_file_kib | 78265 | 78254 | 78381 | 5 |
| tree.pss_kib | 130573 | 130158 | 130741 | 5 |
| tree.rss_kib | 197108 | 196732 | 197408 | 5 |
| tree.threads | 23 | 23 | 24 | 5 |
| tree.uss_kib | 111348 | 110940 | 111520 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 38568 | 38568 | 38568 | 38568 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 78836 | 50372 | 42716 | 8080 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8856 | 936 | 208 | 168 | 0 |
| image_svg | 192 | 20 | 12 | 12 | 0 |
| qt | 32320 | 24537 | 18048 | 1544 | 0 |
| glib | 3372 | 254 | 72 | 72 | 0 |
| c_cpp_runtime | 4600 | 439 | 196 | 136 | 0 |
| executable | 2792 | 2182 | 1576 | 284 | 0 |
| other | 27616 | 13089 | 9880 | 3068 | 0 |

