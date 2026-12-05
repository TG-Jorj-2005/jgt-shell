# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 4463.46 | 4199.14 | 6211.17 | 5 |
| frames.frame_cpu_us.p50 | 468.424 | 370.322 | 490.596 | 5 |
| frames.frame_cpu_us.p95 | 1693.37 | 1680.39 | 4058.07 | 5 |
| frames.frame_cpu_us.p99 | 4463.46 | 4199.14 | 6211.17 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 50 | 5 |
| frames.frames_skipped_idle | 85 | 85 | 88 | 5 |
| frames.presented_interval_us.p50 | 249965 | 249933 | 250032 | 5 |
| frames.presented_interval_us.p95 | 1.88459e+07 | 6.48832e+06 | 3.28156e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00241e+07 | 7.00169e+07 | 7.00254e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.249999 | 5 |
| idle.cpu_pct | 0 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 498680 | 183300 | 503776 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.102839 | 0.0894259 | 0.106116 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.43234 | 1.11019 | 1.45391 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 21472 | 21460 | 21744 | 5 |
| main.pss_file_kib | 9599 | 9548 | 9643 | 5 |
| main.pss_kib | 31101 | 31042 | 31417 | 5 |
| main.rss_kib | 80736 | 80464 | 80888 | 5 |
| main.threads | 7 | 7 | 8 | 5 |
| main.uss_kib | 23468 | 23448 | 23748 | 5 |
| startup_ms | 86.1941 | 78.0886 | 97.0021 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 21472 | 21460 | 21744 | 5 |
| tree.pss_file_kib | 9599 | 9548 | 9643 | 5 |
| tree.pss_kib | 31101 | 31042 | 31417 | 5 |
| tree.rss_kib | 80736 | 80464 | 80888 | 5 |
| tree.threads | 7 | 7 | 8 | 5 |
| tree.uss_kib | 23468 | 23448 | 23748 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 16332 | 16332 | 16332 | 16332 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 40024 | 9087 | 3256 | 3128 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7520 | 1043 | 168 | 168 | 0 |
| image_svg | 1372 | 1000 | 932 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 141 | 72 | 72 | 0 |
| c_cpp_runtime | 4380 | 345 | 116 | 116 | 0 |
| executable | 1412 | 1412 | 1412 | 12 | 0 |
| other | 7436 | 1543 | 1080 | 1036 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
