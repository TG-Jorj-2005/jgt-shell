# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 5569.82 | 4809 | 6252.25 | 5 |
| frames.frame_cpu_us.p50 | 476.337 | 421.921 | 515.443 | 5 |
| frames.frame_cpu_us.p95 | 1787.89 | 1430.39 | 2065.13 | 5 |
| frames.frame_cpu_us.p99 | 5569.82 | 4809 | 6252.25 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 48 | 48 | 50 | 5 |
| frames.frames_skipped_idle | 85 | 85 | 88 | 5 |
| frames.presented_interval_us.p50 | 250050 | 249897 | 250106 | 5 |
| frames.presented_interval_us.p95 | 2.0044e+07 | 6.07201e+06 | 3.46279e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00244e+07 | 7.00186e+07 | 7.00257e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.0333333 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 256776 | 217568 | 280280 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2.5 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.105752 | 0.0985139 | 0.112717 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.39209 | 1.32293 | 1.46714 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 21468 | 21456 | 21480 | 5 |
| main.pss_file_kib | 8008 | 7956 | 8033 | 5 |
| main.pss_kib | 29504 | 29454 | 29535 | 5 |
| main.rss_kib | 80616 | 80444 | 80772 | 5 |
| main.threads | 7 | 7 | 7 | 5 |
| main.uss_kib | 23004 | 22980 | 23024 | 5 |
| startup_ms | 85.465 | 82.6961 | 98.1358 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 21468 | 21456 | 21480 | 5 |
| tree.pss_file_kib | 8008 | 7956 | 8033 | 5 |
| tree.pss_kib | 29504 | 29454 | 29535 | 5 |
| tree.rss_kib | 80616 | 80444 | 80772 | 5 |
| tree.threads | 7 | 7 | 7 | 5 |
| tree.uss_kib | 23004 | 22980 | 23024 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 16328 | 16328 | 16328 | 16328 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 40096 | 8374 | 3188 | 3128 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7440 | 619 | 168 | 168 | 0 |
| image_svg | 1340 | 682 | 516 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2108 | 130 | 72 | 72 | 0 |
| c_cpp_runtime | 4332 | 292 | 132 | 116 | 0 |
| executable | 1416 | 1416 | 1416 | 12 | 0 |
| other | 7476 | 1476 | 1088 | 1036 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
