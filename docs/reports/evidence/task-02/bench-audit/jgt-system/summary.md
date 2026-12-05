# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## jgt / system

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | 0 | 0 | 0 | 5 |
| frames.draw_calls | 302 | 302 | 310 | 5 |
| frames.frame_cpu_us.max | 4816.01 | 4250.45 | 6186.52 | 5 |
| frames.frame_cpu_us.p50 | 449.512 | 347.426 | 491.385 | 5 |
| frames.frame_cpu_us.p95 | 1694.88 | 1652.08 | 1915.13 | 5 |
| frames.frame_cpu_us.p99 | 4816.01 | 4250.45 | 6186.52 | 5 |
| frames.frame_cpu_us.samples | 46 | 46 | 47 | 5 |
| frames.frames_rendered | 49 | 48 | 50 | 5 |
| frames.frames_skipped_idle | 85 | 83 | 88 | 5 |
| frames.presented_interval_us.p50 | 249960 | 249873 | 250113 | 5 |
| frames.presented_interval_us.p95 | 2.13293e+07 | 7.3604e+06 | 3.33342e+07 | 5 |
| frames.presented_interval_us.p99 | 7.00262e+07 | 7.00201e+07 | 7.00335e+07 | 5 |
| frames.presented_interval_us.samples | 44 | 44 | 45 | 5 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 5 |
| idle.context_switches_per_s | 0.0333332 | 0.0333332 | 0.0666665 | 5 |
| idle.cpu_pct | 0 | 0 | 0 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 499564 | 498004 | 507208 | 5 |
| idle.rss_growth_kib_per_min | 0 | 0 | 0 | 5 |
| interaction.cpu_ms_per_switch | 2 | 2 | 2.5 | 5 |
| interaction.event_dispatch_ms | 0.0977315 | 0.0893259 | 0.11912 | 5 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 5 |
| interaction.frame_ipc_ms | 1.29616 | 1.18313 | 1.40973 | 5 |
| interaction.frames_per_switch | 2 | 2 | 2 | 5 |
| main.fds | 18 | 18 | 18 | 5 |
| main.pss_anon_kib | 28524 | 28504 | 28536 | 5 |
| main.pss_file_kib | 45814 | 45698 | 45847 | 5 |
| main.pss_kib | 74376 | 74240 | 74409 | 5 |
| main.rss_kib | 121664 | 121540 | 121704 | 5 |
| main.threads | 7 | 7 | 7 | 5 |
| main.uss_kib | 64772 | 64604 | 64800 | 5 |
| startup_ms | 99.7781 | 90.4104 | 104.664 | 5 |
| tree.fds | 18 | 18 | 18 | 5 |
| tree.pss_anon_kib | 28524 | 28504 | 28536 | 5 |
| tree.pss_file_kib | 45814 | 45698 | 45847 | 5 |
| tree.pss_kib | 74376 | 74240 | 74409 | 5 |
| tree.rss_kib | 121664 | 121540 | 121704 | 5 |
| tree.threads | 7 | 7 | 7 | 5 |
| tree.uss_kib | 64772 | 64604 | 64800 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 18424 | 18424 | 18424 | 18424 | 0 |
| stacks | 92 | 92 | 92 | 92 | 0 |
| gl_egl | 78608 | 49974 | 42248 | 8060 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7608 | 972 | 256 | 168 | 0 |
| image_svg | 1332 | 920 | 848 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 188 | 84 | 72 | 0 |
| c_cpp_runtime | 4416 | 383 | 128 | 128 | 0 |
| executable | 1384 | 1384 | 1384 | 12 | 0 |
| other | 7652 | 1941 | 1296 | 1048 | 0 |

- 5 of 5 samples exceeded the Lite RSS (KiB) budget of 46080.
- 5 of 5 samples exceeded the Balanced RSS (KiB) budget of 61440.
- 0 of 5 samples exceeded the Idle CPU (%) budget of 0.1.
