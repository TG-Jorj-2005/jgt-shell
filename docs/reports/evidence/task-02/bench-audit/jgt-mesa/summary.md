# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 5717.3 | 4243.05 | 6218.9 | 5 |
| frames.frame_cpu_us.p50 | 474.718 | 427.955 | 514.474 | 5 |
| frames.frame_cpu_us.p95 | 1775.63 | 1678.04 | 3124.73 | 5 |
| frames.frame_cpu_us.p99 | 5717.3 | 4243.05 | 6218.9 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 50 | 5 |
| frames.frames_skipped_idle | 86 | 85 | 88 | 5 |
| frames.presented_interval_us.p50 | 249995 | 249865 | 250096 | 5 |
| frames.presented_interval_us.p95 | 1.41211e+07 | 1.12657e+07 | 2.80226e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00244e+07 | 7.00163e+07 | 7.00295e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.083333 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0003 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 505076 | 498992 | 555880 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.10309 | 0.09338 | 0.112194 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.37804 | 1.31902 | 1.44375 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2.05 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 21472 | 21464 | 21476 | 5 |
| main.pss_file_kib | 12164 | 12081 | 12217 | 5 |
| main.pss_kib | 33670 | 33583 | 33719 | 5 |
| main.rss_kib | 80460 | 80396 | 80528 | 5 |
| main.threads | 7 | 7 | 7 | 5 |
| main.uss_kib | 24128 | 24028 | 24160 | 5 |
| startup_ms | 94.0961 | 81.094 | 100.949 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 21472 | 21464 | 21476 | 5 |
| tree.pss_file_kib | 12164 | 12081 | 12217 | 5 |
| tree.pss_kib | 33670 | 33583 | 33719 | 5 |
| tree.rss_kib | 80460 | 80396 | 80528 | 5 |
| tree.threads | 7 | 7 | 7 | 5 |
| tree.uss_kib | 24128 | 24028 | 24160 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 16328 | 16328 | 16328 | 16328 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 39876 | 11412 | 3748 | 3128 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7484 | 957 | 228 | 168 | 0 |
| image_svg | 1356 | 923 | 848 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 185 | 88 | 72 | 0 |
| c_cpp_runtime | 4376 | 371 | 116 | 116 | 0 |
| executable | 1384 | 1384 | 1384 | 12 | 0 |
| other | 7520 | 1912 | 1268 | 1036 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
