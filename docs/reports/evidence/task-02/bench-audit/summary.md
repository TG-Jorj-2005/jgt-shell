# Release benchmark matrix

Git HEAD `d2c5c4478507bfe63c6033a4f196a46a88084493`. Dirty `false`. Allow dirty `false`. JGT SHA-256 `24b726d8afb987215f902790a289055e049470d93b0003d700be38c4103ed2d3`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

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

# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.616666 | 0.466665 | 0.683331 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0333333 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 24594 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0002 | 5 |
| idle.gpu_render_busy_ns | 395564 | 345124 | 778700 | 5 |
| idle.rss_growth_kib_per_min | 42.1977 | -235.781 | 98.3734 | 5 |
| interaction.cpu_ms_per_switch | 5 | 4 | 5.5 | 5 |
| interaction.event_dispatch_ms | 0.088242 | 0.0816219 | 0.103814 | 5 |
| main.fds | 35 | 35 | 36 | 5 |
| main.pss_anon_kib | 44532 | 44456 | 44592 | 5 |
| main.pss_file_kib | 44523 | 44382 | 44775 | 5 |
| main.pss_kib | 89417 | 89218 | 89550 | 5 |
| main.rss_kib | 155788 | 155552 | 155928 | 5 |
| main.threads | 23 | 23 | 23 | 5 |
| main.uss_kib | 70244 | 69932 | 70364 | 5 |
| startup_ms | 193.077 | 185.023 | 196.991 | 5 |
| tree.fds | 35 | 35 | 36 | 5 |
| tree.pss_anon_kib | 44532 | 44456 | 44592 | 5 |
| tree.pss_file_kib | 44523 | 44382 | 44775 | 5 |
| tree.pss_kib | 89417 | 89218 | 89550 | 5 |
| tree.rss_kib | 155788 | 155552 | 155928 | 5 |
| tree.threads | 23 | 23 | 23 | 5 |
| tree.uss_kib | 70244 | 69932 | 70364 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36064 | 36064 | 36064 | 36064 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 39984 | 11730 | 4152 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8904 | 954 | 224 | 168 | 0 |
| image_svg | 188 | 20 | 12 | 12 | 0 |
| qt | 32360 | 24588 | 18104 | 1544 | 0 |
| glib | 3376 | 270 | 92 | 72 | 0 |
| c_cpp_runtime | 4500 | 425 | 184 | 124 | 0 |
| executable | 2792 | 2206 | 1620 | 284 | 0 |
| other | 27588 | 13045 | 9788 | 3056 | 0 |

