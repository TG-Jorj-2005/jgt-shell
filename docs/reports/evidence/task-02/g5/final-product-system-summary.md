# Release benchmark matrix

Requested order: interleaved.

Git HEAD `95ed2441cd11567bc4d4b0b5f2dee8ae835a30a1`. Dirty `False`. Allow dirty `False`. JGT SHA-256 `f6525e8c48984ca875fd0b4cf20887787d4d5e6c26353db96cbae364981a01ff`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

## Actual run order (UTC)

| Global run | Pair | Target | Target policy | Compositor policy | Sample | Attempt | Started | Finished | Status | GL / EGL identity | Scope |
|---:|---|---|---|---|---:|---:|---|---|---|---|---|
| 1 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T18:41:06.491248+00:00 | 2026-12-05T18:42:21.984628+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 2 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T18:42:21.985348+00:00 | 2026-12-05T18:43:37.509127+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 3 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T18:43:37.509825+00:00 | 2026-12-05T18:44:52.949993+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 4 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T18:44:52.950759+00:00 | 2026-12-05T18:46:08.378535+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 5 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T18:46:08.379688+00:00 | 2026-12-05T18:47:23.807831+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 6 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T18:47:23.808321+00:00 | 2026-12-05T18:48:39.273200+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 7 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T18:48:39.274061+00:00 | 2026-12-05T18:49:54.720786+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 8 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T18:49:54.721498+00:00 | 2026-12-05T18:51:10.151420+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 9 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T18:51:10.151907+00:00 | 2026-12-05T18:52:25.625936+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 10 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T18:52:25.626992+00:00 | 2026-12-05T18:53:41.080174+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 11 | product-system | qml | system | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T18:53:41.081010+00:00 | 2026-12-05T18:54:56.492582+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | no target injection |
| 12 | product-system | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T18:54:56.493218+00:00 | 2026-12-05T18:56:11.924031+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |

- [jgt / product](jgt-product/summary.md)
- [qml / system](qml-system/summary.md)

headless-niri, renderer gles2, requested EGL policy product, 10.0 s warmup, 60.0 s idle.

RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.

## jgt / product

6 of 6 runs completed.

Zero-frame settled window — 6 pass, 0 fail, 0 unverified.

Startup with dropped file cache — cold, best effort without root.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| cold_start.startup_ms | 89.382 | 80.329 | 101.11 | 6 |
| exit_code | 0 | 0 | 0 | 6 |
| frames.draw_calls | 330 | 325 | 335 | 6 |
| frames.frame_cpu_us.max | 5030.73 | 4204.4 | 7032.24 | 6 |
| frames.frame_cpu_us.p50 | 306.824 | 276.328 | 328.66 | 6 |
| frames.frame_cpu_us.p95 | 2037.46 | 1638.6 | 3912.76 | 6 |
| frames.frame_cpu_us.p99 | 5030.73 | 4204.4 | 7032.24 | 6 |
| frames.frame_cpu_us.samples | 43.5 | 43 | 44 | 6 |
| frames.frames_rendered | 44.5 | 44 | 45 | 6 |
| frames.frames_skipped_idle | 52 | 51 | 53 | 6 |
| frames.full_frames | 43.5 | 43 | 44 | 6 |
| frames.last_malloc_trim.mono_us | 7.87242e+10 | 7.83093e+10 | 7.91392e+10 | 6 |
| frames.last_repaired_area_fraction | 1 | 1 | 1 | 6 |
| frames.malloc_trim_calls | 1 | 1 | 1 | 6 |
| frames.partial_frames | 0 | 0 | 0 | 6 |
| frames.presented_interval_us.p50 | 257597 | 257349 | 258254 | 6 |
| frames.presented_interval_us.p95 | 1.18354e+07 | 5.14593e+06 | 2.03953e+07 | 6 |
| frames.presented_interval_us.p99 | 7.00646e+07 | 7.00487e+07 | 7.00718e+07 | 6 |
| frames.presented_interval_us.samples | 41.5 | 41 | 42 | 6 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 6 |
| frames.wallpaper_buffer_released | 0 | 0 | 0 | 6 |
| frames.wallpaper_rebuilds | 0 | 0 | 0 | 6 |
| idle.clock_tick_frames_estimate | 1 | 1 | 1 | 6 |
| idle.context_switches_per_s | 0.22501 | 0.216672 | 0.316685 | 6 |
| idle.cpu_pct | 0.0166677 | 0 | 0.0166678 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9963 | 59.9958 | 59.9986 | 6 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 6 |
| idle.gpu_render_busy_ns | 538434 | 315640 | 540436 | 6 |
| idle.rss_growth_kib_per_min | 28.0891 | 4.74749 | 63.2997 | 6 |
| interaction.cpu_ms_per_switch | 2.5 | 2 | 2.5 | 6 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 6 |
| interaction.frame_ipc_ms | 1.36157 | 1.1539 | 1.45229 | 6 |
| interaction.frames_per_switch | 2 | 2 | 2 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 22.2797 | 20.6653 | 23.2899 | 6 |
| interaction.rss_peak_kib | 82896 | 82612 | 82960 | 6 |
| main.anonymous_kib | 20902 | 20868 | 20924 | 6 |
| main.fds | 19 | 19 | 19 | 6 |
| main.private_clean_file_kib | 2538 | 2508 | 2556 | 6 |
| main.private_excluding_clean_file_kib | 20926 | 20896 | 20936 | 6 |
| main.pss_anon_kib | 20902 | 20868 | 20924 | 6 |
| main.pss_file_kib | 11086.5 | 11030 | 11108 | 6 |
| main.pss_kib | 32003 | 31916 | 32042 | 6 |
| main.pss_shmem_kib | 18 | 18 | 18 | 6 |
| main.rss_kib | 82866 | 82564 | 82948 | 6 |
| main.threads | 8 | 8 | 8 | 6 |
| main.uss_kib | 23450 | 23404 | 23484 | 6 |
| niri.anonymous_kib | 36534 | 36528 | 36536 | 6 |
| niri.pss_anon_kib | 36534 | 36528 | 36536 | 6 |
| niri.pss_kib | 57410.5 | 57275 | 57426 | 6 |
| niri.uss_kib | 41564 | 41408 | 41604 | 6 |
| niri_baseline_without_target.anonymous_kib | 36534 | 36332 | 36536 | 6 |
| niri_baseline_without_target.pss_anon_kib | 36534 | 36332 | 36536 | 6 |
| niri_baseline_without_target.pss_kib | 59328.5 | 59324 | 60967 | 6 |
| niri_baseline_without_target.uss_kib | 41606 | 41236 | 41608 | 6 |
| startup_ms | 93.5941 | 87.5144 | 153.556 | 6 |
| target_tree_plus_niri.anonymous_kib | 57434 | 57396 | 57460 | 6 |
| target_tree_plus_niri.pss_anon_kib | 57434 | 57396 | 57460 | 6 |
| target_tree_plus_niri.pss_kib | 89413.5 | 89191 | 89468 | 6 |
| target_tree_plus_niri.uss_kib | 65018 | 64828 | 65080 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 20918 | 20884 | 21064 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 20918 | 20884 | 21064 | 6 |
| target_tree_plus_niri_delta.pss_kib | 30086 | 28224 | 30144 | 6 |
| target_tree_plus_niri_delta.uss_kib | 23444 | 23320 | 23592 | 6 |
| tree.anonymous_kib | 20902 | 20868 | 20924 | 6 |
| tree.fds | 19 | 19 | 19 | 6 |
| tree.private_clean_file_kib | 2538 | 2508 | 2556 | 6 |
| tree.private_excluding_clean_file_kib | 20926 | 20896 | 20936 | 6 |
| tree.pss_anon_kib | 20902 | 20868 | 20924 | 6 |
| tree.pss_file_kib | 11086.5 | 11030 | 11108 | 6 |
| tree.pss_kib | 32003 | 31916 | 32042 | 6 |
| tree.pss_shmem_kib | 18 | 18 | 18 | 6 |
| tree.rss_kib | 82866 | 82564 | 82948 | 6 |
| tree.threads | 8 | 8 | 8 | 6 |
| tree.uss_kib | 23450 | 23404 | 23484 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 15786 | 15786 | 15786 | 15786 | 0 |
| stacks | 96 | 96 | 96 | 96 | 0 |
| gl_egl | 40104 | 9769 | 3312 | 3128 | 0 |
| drm_gpu_buffers | 8 | 4 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7498 | 707.5 | 176 | 168 | 0 |
| image_svg | 1350 | 955 | 868 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 169 | 76 | 72 | 0 |
| c_cpp_runtime | 4444 | 489.5 | 308 | 116 | 0 |
| executable | 1440 | 1440 | 1440 | 12 | 0 |
| other | 10006 | 2495 | 1416 | 1036 | 0 |

- 6 of 6 samples exceeded the Lite idle RSS (KiB) budget of 46080.
- 6 of 6 samples exceeded the Lite interactive RSS (KiB) budget of 81920.
- 6 of 6 samples exceeded the Balanced idle RSS (KiB) budget of 61440.
- 0 of 6 samples exceeded the Balanced interactive RSS (KiB) budget of 102400.
- 6 of 6 samples exceeded the Ultra idle RSS (KiB) budget of 81920.
- 0 of 6 samples exceeded the Ultra interactive RSS (KiB) budget of 153600.
- 0 of 6 samples exceeded the Idle CPU (%) budget of 0.1.


headless-niri, renderer gles2, requested EGL policy system, 10.0 s warmup, 60.0 s idle.

RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.

## qml / system

6 of 6 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 6 |
| idle.context_switches_per_s | 0.675035 | 0.533358 | 0.733368 | 6 |
| idle.cpu_pct | 0.0166672 | 0 | 0.0166676 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9971 | 59.9965 | 59.9992 | 6 |
| idle.gpu_render_busy_ns | 766064 | 641264 | 840008 | 6 |
| idle.rss_growth_kib_per_min | -1093.04 | -1096.08 | -730.019 | 6 |
| interaction.cpu_ms_per_switch | 5 | 5 | 5 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 22.6381 | 20.6117 | 23.4863 | 6 |
| interaction.rss_peak_kib | 196188 | 195680 | 196428 | 6 |
| main.anonymous_kib | 50506 | 50400 | 50720 | 6 |
| main.fds | 35 | 35 | 35 | 6 |
| main.private_clean_file_kib | 28890 | 28716 | 29048 | 6 |
| main.private_excluding_clean_file_kib | 50786 | 50680 | 51000 | 6 |
| main.pss_anon_kib | 50506 | 50400 | 50720 | 6 |
| main.pss_file_kib | 51831 | 51589 | 51956 | 6 |
| main.pss_kib | 102658 | 102273 | 102908 | 6 |
| main.pss_shmem_kib | 284 | 284 | 284 | 6 |
| main.rss_kib | 195670 | 195388 | 195924 | 6 |
| main.threads | 22 | 22 | 23 | 6 |
| main.uss_kib | 79736 | 79396 | 79996 | 6 |
| niri.anonymous_kib | 36534 | 36532 | 36536 | 6 |
| niri.pss_anon_kib | 36534 | 36532 | 36536 | 6 |
| niri.pss_kib | 57424 | 57283 | 57430 | 6 |
| niri.uss_kib | 41574 | 41444 | 41576 | 6 |
| niri_baseline_without_target.anonymous_kib | 36534 | 36532 | 36536 | 6 |
| niri_baseline_without_target.pss_anon_kib | 36534 | 36532 | 36536 | 6 |
| niri_baseline_without_target.pss_kib | 59324 | 59199 | 59329 | 6 |
| niri_baseline_without_target.uss_kib | 41606 | 41488 | 41608 | 6 |
| startup_ms | 251.427 | 225.598 | 308.28 | 6 |
| target_tree_plus_niri.anonymous_kib | 87040 | 86932 | 87256 | 6 |
| target_tree_plus_niri.pss_anon_kib | 87040 | 86932 | 87256 | 6 |
| target_tree_plus_niri.pss_kib | 160084 | 159556 | 160331 | 6 |
| target_tree_plus_niri.uss_kib | 121268 | 120840 | 121568 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 50506 | 50400 | 50720 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 50506 | 50400 | 50720 | 6 |
| target_tree_plus_niri_delta.pss_kib | 100760 | 100356 | 101003 | 6 |
| target_tree_plus_niri_delta.uss_kib | 79704 | 79352 | 79964 | 6 |
| tree.anonymous_kib | 50506 | 50400 | 50720 | 6 |
| tree.fds | 35 | 35 | 35 | 6 |
| tree.private_clean_file_kib | 28890 | 28716 | 29048 | 6 |
| tree.private_excluding_clean_file_kib | 50786 | 50680 | 51000 | 6 |
| tree.pss_anon_kib | 50506 | 50400 | 50720 | 6 |
| tree.pss_file_kib | 51831 | 51589 | 51956 | 6 |
| tree.pss_kib | 102658 | 102273 | 102908 | 6 |
| tree.pss_shmem_kib | 284 | 284 | 284 | 6 |
| tree.rss_kib | 195670 | 195388 | 195924 | 6 |
| tree.threads | 22 | 22 | 23 | 6 |
| tree.uss_kib | 79736 | 79396 | 79996 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 37052 | 37052 | 37052 | 37052 | 0 |
| stacks | 68 | 68 | 68 | 68 | 0 |
| gl_egl | 78954 | 22241 | 9352 | 8080 | 0 |
| drm_gpu_buffers | 16 | 4 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8824 | 726 | 204 | 168 | 0 |
| image_svg | 196 | 22 | 12 | 12 | 0 |
| qt | 32322 | 25467 | 19978 | 1544 | 0 |
| glib | 3376 | 272 | 86 | 72 | 0 |
| c_cpp_runtime | 4600 | 439 | 200 | 136 | 0 |
| executable | 2792 | 2249 | 1700 | 284 | 0 |
| other | 27454 | 13934.5 | 11092 | 3088 | 0 |


