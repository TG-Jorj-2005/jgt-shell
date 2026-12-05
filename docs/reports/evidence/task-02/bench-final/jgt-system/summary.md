# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 6077.53 | 4339.05 | 6422.85 | 5 |
| frames.frame_cpu_us.p50 | 464.007 | 396.612 | 487.455 | 5 |
| frames.frame_cpu_us.p95 | 1975.95 | 1739.8 | 2534.81 | 5 |
| frames.frame_cpu_us.p99 | 6077.53 | 4339.05 | 6422.85 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 49 | 5 |
| frames.frames_skipped_idle | 85 | 85 | 87 | 5 |
| frames.presented_interval_us.p50 | 250023 | 249938 | 250054 | 5 |
| frames.presented_interval_us.p95 | 1.53586e+07 | 9.99449e+06 | 2.9241e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00243e+07 | 7.00108e+07 | 7.00286e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333333 | 0.0333332 | 0.0499998 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 218192 | 211224 | 226668 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.102053 | 0.0971032 | 0.105482 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.37541 | 1.31825 | 1.42356 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 28516 | 28508 | 28524 | 5 |
| main.pss_file_kib | 13860 | 13771 | 13872 | 5 |
| main.pss_kib | 42415 | 42333 | 42426 | 5 |
| main.rss_kib | 121828 | 121660 | 121864 | 5 |
| main.threads | 7 | 7 | 7 | 5 |
| main.uss_kib | 30240 | 30208 | 30256 | 5 |
| startup_ms | 104.006 | 98.0995 | 145.244 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 28516 | 28508 | 28524 | 5 |
| tree.pss_file_kib | 13860 | 13771 | 13872 | 5 |
| tree.pss_kib | 42415 | 42333 | 42426 | 5 |
| tree.rss_kib | 121828 | 121660 | 121864 | 5 |
| tree.threads | 7 | 7 | 7 | 5 |
| tree.uss_kib | 30240 | 30208 | 30256 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 18420 | 18420 | 18420 | 18420 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 78812 | 19089 | 8308 | 8060 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7612 | 645 | 168 | 168 | 0 |
| image_svg | 1380 | 686 | 516 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2108 | 128 | 72 | 72 | 0 |
| c_cpp_runtime | 4368 | 304 | 144 | 128 | 0 |
| executable | 1416 | 1416 | 1416 | 12 | 0 |
| other | 7612 | 1514 | 1108 | 1048 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
