# Release benchmark matrix

Git HEAD `1f4cda7496bbb46c3ba23d85424185494669868a`. Dirty `false`. Allow dirty `false`. JGT SHA-256 `32d3b13868a91c1b745ee6ebc4ac97008ad13ace093e60ede95b9f3c41a87cb6`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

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

# JGT subset benchmark

headless-gpu, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

Idle RSS budgets are 45 MiB for Lite and 60 MiB for Balanced. Idle CPU budget is 0.1% of one logical CPU. PSS and USS gating remains OPEN-5.

## qml / mesa

5 of 5 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 5 |
| idle.context_switches_per_s | 0.533331 | 0.449999 | 0.749997 | 5 |
| idle.cpu_pct | 0.0166666 | 0 | 0.0166666 | 5 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 5 |
| idle.elapsed_s | 60.0002 | 60.0001 | 60.0003 | 5 |
| idle.gpu_render_busy_ns | 409656 | 335140 | 456144 | 5 |
| idle.rss_growth_kib_per_min | -37.7143 | -255.297 | 34.0219 | 5 |
| interaction.cpu_ms_per_switch | 5.5 | 5.5 | 6 | 5 |
| interaction.event_dispatch_ms | 0.105733 | 0.100134 | 0.114016 | 5 |
| main.fds | 35 | 35 | 35 | 5 |
| main.pss_anon_kib | 44528 | 44464 | 44628 | 5 |
| main.pss_file_kib | 29015 | 28942 | 29125 | 5 |
| main.pss_kib | 73826 | 73758 | 74033 | 5 |
| main.rss_kib | 155700 | 155408 | 155780 | 5 |
| main.threads | 23 | 23 | 24 | 5 |
| main.uss_kib | 57652 | 57592 | 57832 | 5 |
| startup_ms | 199.718 | 195.915 | 207.923 | 5 |
| tree.fds | 35 | 35 | 35 | 5 |
| tree.pss_anon_kib | 44528 | 44464 | 44628 | 5 |
| tree.pss_file_kib | 29015 | 28942 | 29125 | 5 |
| tree.pss_kib | 73826 | 73758 | 74033 | 5 |
| tree.rss_kib | 155700 | 155408 | 155780 | 5 |
| tree.threads | 23 | 23 | 24 | 5 |
| tree.uss_kib | 57652 | 57592 | 57832 | 5 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 36048 | 36048 | 36048 | 36048 | 0 |
| stacks | 64 | 64 | 64 | 64 | 0 |
| gl_egl | 40320 | 8438 | 3220 | 3148 | 0 |
| drm_gpu_buffers | 0 | 0 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8872 | 667 | 192 | 168 | 0 |
| image_svg | 196 | 17 | 12 | 12 | 0 |
| qt | 32224 | 19340 | 12420 | 1544 | 0 |
| glib | 3364 | 170 | 72 | 72 | 0 |
| c_cpp_runtime | 4452 | 293 | 140 | 124 | 0 |
| executable | 2728 | 2212 | 1696 | 284 | 0 |
| other | 27388 | 6415 | 3780 | 3056 | 0 |

