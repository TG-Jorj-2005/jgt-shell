# Release benchmark matrix

Git HEAD `6a2127dd2364a1143b9af5d36e079accd4a74f13`. Dirty `false`. Allow dirty `false`. JGT SHA-256 `f8724662adf0cbc872dd486a1efe404056ad79f98b28844a8d058253fcc1197f`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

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

# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.583331 | 0.566664 | 0.666664 | 5 |
| idle.cpu_pct | 0 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0002 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 739544 | 308464 | 790868 | 5 |
| idle.rss_growth_kib_per_min | -216.792 | -243.692 | -200.176 | 5 |
| interaction.cpu_ms_per_switch | 6 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.103601 | 0.101978 | 0.110157 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 44576 | 44540 | 44664 | 5 |
| main.pss_file_kib | 21666 | 21551 | 21701 | 5 |
| main.pss_kib | 66519 | 66473 | 66629 | 5 |
| main.rss_kib | 155832 | 155796 | 156116 | 5 |
| main.threads | 23 | 23 | 23 | 5 |
| main.uss_kib | 46112 | 46008 | 46164 | 5 |
| startup_ms | 191.306 | 182.494 | 212.96 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 44576 | 44540 | 44664 | 5 |
| tree.pss_file_kib | 21666 | 21551 | 21701 | 5 |
| tree.pss_kib | 66519 | 66473 | 66629 | 5 |
| tree.rss_kib | 155832 | 155796 | 156116 | 5 |
| tree.threads | 23 | 23 | 23 | 5 |
| tree.uss_kib | 46112 | 46008 | 46164 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36108 | 36108 | 36108 | 36108 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 40248 | 8334 | 3152 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8880 | 655 | 172 | 168 | 0 |
| image_svg | 188 | 17 | 12 | 12 | 0 |
| qt | 32308 | 12876 | 2504 | 1544 | 0 |
| glib | 3376 | 165 | 72 | 72 | 0 |
| c_cpp_runtime | 4500 | 298 | 124 | 124 | 0 |
| executable | 2792 | 1654 | 516 | 284 | 0 |
| other | 27500 | 6199 | 3396 | 3056 | 0 |

