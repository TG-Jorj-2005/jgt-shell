# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 5245.35 | 4836.95 | 5984.51 | 5 |
| frames.frame_cpu_us.p50 | 489.504 | 453.203 | 503.283 | 5 |
| frames.frame_cpu_us.p95 | 1867.27 | 1583.16 | 2129.59 | 5 |
| frames.frame_cpu_us.p99 | 5245.35 | 4836.95 | 5984.51 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 50 | 5 |
| frames.frames_skipped_idle | 85 | 85 | 88 | 5 |
| frames.presented_interval_us.p50 | 250037 | 249951 | 250095 | 5 |
| frames.presented_interval_us.p95 | 1.79768e+07 | 7.38389e+06 | 3.19262e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00258e+07 | 7.00186e+07 | 7.00276e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.0333332 | 5 |
| idle.cpu_pct | 0 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 499096 | 497640 | 548028 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2.5 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.102897 | 0.10066 | 0.115412 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.41873 | 1.34268 | 1.44225 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 28516 | 28504 | 28520 | 5 |
| main.pss_file_kib | 16444 | 16395 | 16459 | 5 |
| main.pss_kib | 44988 | 44953 | 45017 | 5 |
| main.rss_kib | 121764 | 121672 | 121908 | 5 |
| main.threads | 7 | 7 | 7 | 5 |
| main.uss_kib | 30520 | 30516 | 30528 | 5 |
| startup_ms | 97.6047 | 95.9492 | 105.679 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 28516 | 28504 | 28520 | 5 |
| tree.pss_file_kib | 16444 | 16395 | 16459 | 5 |
| tree.pss_kib | 44988 | 44953 | 45017 | 5 |
| tree.rss_kib | 121764 | 121672 | 121908 | 5 |
| tree.threads | 7 | 7 | 7 | 5 |
| tree.uss_kib | 30520 | 30516 | 30528 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 18420 | 18420 | 18420 | 18420 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 78808 | 20793 | 8188 | 8060 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7524 | 1050 | 168 | 168 | 0 |
| image_svg | 1348 | 993 | 932 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2056 | 135 | 72 | 72 | 0 |
| c_cpp_runtime | 4480 | 360 | 128 | 128 | 0 |
| executable | 1412 | 1412 | 1412 | 12 | 0 |
| other | 7632 | 1606 | 1108 | 1048 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
