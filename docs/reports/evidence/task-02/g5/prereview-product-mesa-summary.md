# Release benchmark matrix

Requested order: interleaved.

Git HEAD `95ed2441cd11567bc4d4b0b5f2dee8ae835a30a1`. Dirty `False`. Allow dirty `False`. JGT SHA-256 `f6525e8c48984ca875fd0b4cf20887787d4d5e6c26353db96cbae364981a01ff`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

## Actual run order (UTC)

| Global run | Pair | Target | Target policy | Compositor policy | Sample | Attempt | Started | Finished | Status | GL / EGL identity | Scope |
|---:|---|---|---|---|---:|---:|---|---|---|---|---|
| 1 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T18:25:30.097728+00:00 | 2026-12-05T18:26:45.590756+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 2 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T18:26:45.591315+00:00 | 2026-12-05T18:28:01.054645+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 3 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T18:28:01.055338+00:00 | 2026-12-05T18:29:16.483669+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 4 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T18:29:16.484218+00:00 | 2026-12-05T18:30:31.943010+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 5 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T18:30:31.943875+00:00 | 2026-12-05T18:31:47.400667+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 6 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T18:31:47.401653+00:00 | 2026-12-05T18:33:02.841671+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 7 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T18:33:02.842460+00:00 | 2026-12-05T18:34:18.268232+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 8 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T18:34:18.268986+00:00 | 2026-12-05T18:35:33.700028+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 9 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T18:35:33.700948+00:00 | 2026-12-05T18:36:49.142783+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 10 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T18:36:49.143663+00:00 | 2026-12-05T18:38:04.590232+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 11 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T18:38:04.591045+00:00 | 2026-12-05T18:39:19.995125+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 12 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T18:39:19.995852+00:00 | 2026-12-05T18:40:35.436791+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |

- [jgt / product](jgt-product/summary.md)
- [qml / mesa](qml-mesa/summary.md)

headless-niri, renderer gles2, requested EGL policy product, 10.0 s warmup, 60.0 s idle.

RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.

## jgt / product

6 of 6 runs completed.

Zero-frame settled window — 6 pass, 0 fail, 0 unverified.

Startup with dropped file cache — cold, best effort without root.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| cold_start.startup_ms | 93.6221 | 80.8549 | 99.6207 | 6 |
| exit_code | 0 | 0 | 0 | 6 |
| frames.draw_calls | 325 | 325 | 325 | 6 |
| frames.frame_cpu_us.max | 5066.81 | 4255.96 | 5906.5 | 6 |
| frames.frame_cpu_us.p50 | 288.549 | 268.728 | 346.252 | 6 |
| frames.frame_cpu_us.p95 | 2003.65 | 1708.18 | 2392.78 | 6 |
| frames.frame_cpu_us.p99 | 5066.81 | 4255.96 | 5906.5 | 6 |
| frames.frame_cpu_us.samples | 43 | 43 | 43 | 6 |
| frames.frames_rendered | 44 | 44 | 44 | 6 |
| frames.frames_skipped_idle | 50 | 47 | 51 | 6 |
| frames.full_frames | 43 | 43 | 43 | 6 |
| frames.last_malloc_trim.mono_us | 7.77878e+10 | 7.73729e+10 | 7.82027e+10 | 6 |
| frames.last_repaired_area_fraction | 1 | 1 | 1 | 6 |
| frames.malloc_trim_calls | 1 | 1 | 1 | 6 |
| frames.partial_frames | 0 | 0 | 0 | 6 |
| frames.presented_interval_us.p50 | 257563 | 256812 | 258060 | 6 |
| frames.presented_interval_us.p95 | 2.81957e+07 | 2.61456e+07 | 3.01979e+07 | 6 |
| frames.presented_interval_us.p99 | 7.00648e+07 | 7.00609e+07 | 7.00702e+07 | 6 |
| frames.presented_interval_us.samples | 41 | 41 | 41 | 6 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 6 |
| frames.wallpaper_buffer_released | 0 | 0 | 0 | 6 |
| frames.wallpaper_rebuilds | 0 | 0 | 0 | 6 |
| idle.clock_tick_frames_estimate | 1 | 1 | 1 | 6 |
| idle.context_switches_per_s | 0.200016 | 0.200012 | 0.333356 | 6 |
| idle.cpu_pct | 0.0166678 | 0 | 0.033335 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.996 | 59.995 | 59.9969 | 6 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 6 |
| idle.gpu_render_busy_ns | 539318 | 383864 | 589524 | 6 |
| idle.rss_growth_kib_per_min | 47.474 | 44.3092 | 60.9256 | 6 |
| interaction.cpu_ms_per_switch | 2 | 1.5 | 2.5 | 6 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 6 |
| interaction.frame_ipc_ms | 1.19638 | 1.01169 | 1.42519 | 6 |
| interaction.frames_per_switch | 2 | 2 | 2 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 21.452 | 20.1423 | 23.8065 | 6 |
| interaction.rss_peak_kib | 82944 | 82768 | 83212 | 6 |
| main.anonymous_kib | 20924 | 20880 | 21204 | 6 |
| main.fds | 19 | 19 | 19 | 6 |
| main.private_clean_file_kib | 2506 | 2496 | 2532 | 6 |
| main.private_excluding_clean_file_kib | 20936 | 20892 | 21216 | 6 |
| main.pss_anon_kib | 20924 | 20880 | 21204 | 6 |
| main.pss_file_kib | 11130 | 11081 | 11143 | 6 |
| main.pss_kib | 32056 | 31991 | 32356 | 6 |
| main.pss_shmem_kib | 18 | 18 | 18 | 6 |
| main.rss_kib | 82900 | 82768 | 83208 | 6 |
| main.threads | 8 | 8 | 9 | 6 |
| main.uss_kib | 23460 | 23400 | 23716 | 6 |
| niri.anonymous_kib | 37058 | 37048 | 37060 | 6 |
| niri.pss_anon_kib | 37058 | 37048 | 37060 | 6 |
| niri.pss_kib | 57471.5 | 57413 | 57502 | 6 |
| niri.uss_kib | 41506 | 41420 | 41544 | 6 |
| niri_baseline_without_target.anonymous_kib | 37058 | 36868 | 37060 | 6 |
| niri_baseline_without_target.pss_anon_kib | 37058 | 36868 | 37060 | 6 |
| niri_baseline_without_target.pss_kib | 59388 | 59369 | 61121 | 6 |
| niri_baseline_without_target.uss_kib | 41548 | 41236 | 41588 | 6 |
| startup_ms | 98.4362 | 94.9173 | 149.292 | 6 |
| target_tree_plus_niri.anonymous_kib | 57984 | 57940 | 58260 | 6 |
| target_tree_plus_niri.pss_anon_kib | 57984 | 57940 | 58260 | 6 |
| target_tree_plus_niri.pss_kib | 89541.5 | 89462 | 89852 | 6 |
| target_tree_plus_niri.uss_kib | 64966 | 64908 | 65260 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 20924 | 20880 | 21372 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 20924 | 20880 | 21372 | 6 |
| target_tree_plus_niri_delta.pss_kib | 30130.5 | 28631 | 30445 | 6 |
| target_tree_plus_niri_delta.uss_kib | 23418 | 23356 | 23888 | 6 |
| tree.anonymous_kib | 20924 | 20880 | 21204 | 6 |
| tree.fds | 19 | 19 | 19 | 6 |
| tree.private_clean_file_kib | 2506 | 2496 | 2532 | 6 |
| tree.private_excluding_clean_file_kib | 20936 | 20892 | 21216 | 6 |
| tree.pss_anon_kib | 20924 | 20880 | 21204 | 6 |
| tree.pss_file_kib | 11130 | 11081 | 11143 | 6 |
| tree.pss_kib | 32056 | 31991 | 32356 | 6 |
| tree.pss_shmem_kib | 18 | 18 | 18 | 6 |
| tree.rss_kib | 82900 | 82768 | 83208 | 6 |
| tree.threads | 8 | 8 | 9 | 6 |
| tree.uss_kib | 23460 | 23400 | 23716 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 15784 | 15784 | 15784 | 15784 | 0 |
| stacks | 96 | 96 | 96 | 96 | 0 |
| gl_egl | 40132 | 9760 | 3312 | 3128 | 0 |
| drm_gpu_buffers | 8 | 4 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7498 | 732 | 208 | 168 | 0 |
| image_svg | 1360 | 956 | 868 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 177 | 72 | 72 | 0 |
| c_cpp_runtime | 4442 | 489 | 308 | 116 | 0 |
| executable | 1440 | 1440 | 1440 | 12 | 0 |
| other | 10016 | 2520.5 | 1360 | 1036 | 0 |

- 6 of 6 samples exceeded the Lite idle RSS (KiB) budget of 46080.
- 6 of 6 samples exceeded the Lite interactive RSS (KiB) budget of 81920.
- 6 of 6 samples exceeded the Balanced idle RSS (KiB) budget of 61440.
- 0 of 6 samples exceeded the Balanced interactive RSS (KiB) budget of 102400.
- 6 of 6 samples exceeded the Ultra idle RSS (KiB) budget of 81920.
- 0 of 6 samples exceeded the Ultra interactive RSS (KiB) budget of 153600.
- 0 of 6 samples exceeded the Idle CPU (%) budget of 0.1.


headless-niri, renderer gles2, requested EGL policy mesa, 10.0 s warmup, 60.0 s idle.

RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.

## qml / mesa

6 of 6 runs completed.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| exit_code | -15 | -15 | -15 | 6 |
| idle.context_switches_per_s | 0.700038 | 0.616702 | 0.783372 | 6 |
| idle.cpu_pct | 0.0166676 | 0.0166669 | 0.0333353 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.997 | 59.9965 | 59.9992 | 6 |
| idle.gpu_render_busy_ns | 534092 | 236132 | 821184 | 6 |
| idle.rss_growth_kib_per_min | -937.703 | -1056.79 | -154.815 | 6 |
| interaction.cpu_ms_per_switch | 5.25 | 4.5 | 6 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 23.3094 | 20.9785 | 25.9264 | 6 |
| interaction.rss_peak_kib | 155244 | 154716 | 156532 | 6 |
| main.anonymous_kib | 43470 | 43344 | 44572 | 6 |
| main.fds | 35 | 35 | 35 | 6 |
| main.private_clean_file_kib | 24962 | 24832 | 26376 | 6 |
| main.private_excluding_clean_file_kib | 43750 | 43624 | 44852 | 6 |
| main.pss_anon_kib | 43470 | 43344 | 44572 | 6 |
| main.pss_file_kib | 42538.5 | 42380 | 43361 | 6 |
| main.pss_kib | 86237 | 86108 | 88161 | 6 |
| main.pss_shmem_kib | 283 | 283 | 283 | 6 |
| main.rss_kib | 154718 | 154460 | 156032 | 6 |
| main.threads | 22 | 22 | 22 | 6 |
| main.uss_kib | 68692 | 68500 | 71172 | 6 |
| niri.anonymous_kib | 37058 | 37052 | 37060 | 6 |
| niri.pss_anon_kib | 37058 | 37052 | 37060 | 6 |
| niri.pss_kib | 57494.5 | 57398 | 57516 | 6 |
| niri.uss_kib | 41520 | 41436 | 41564 | 6 |
| niri_baseline_without_target.anonymous_kib | 37058 | 37052 | 37060 | 6 |
| niri_baseline_without_target.pss_anon_kib | 37058 | 37052 | 37060 | 6 |
| niri_baseline_without_target.pss_kib | 59369 | 59270 | 59400 | 6 |
| niri_baseline_without_target.uss_kib | 41548 | 41468 | 41592 | 6 |
| startup_ms | 234.936 | 211.17 | 273.131 | 6 |
| target_tree_plus_niri.anonymous_kib | 80530 | 80400 | 81628 | 6 |
| target_tree_plus_niri.pss_anon_kib | 80530 | 80400 | 81628 | 6 |
| target_tree_plus_niri.pss_kib | 143716 | 143545 | 145594 | 6 |
| target_tree_plus_niri.uss_kib | 110212 | 109944 | 112608 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 43470 | 43344 | 44572 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 43470 | 43344 | 44572 | 6 |
| target_tree_plus_niri_delta.pss_kib | 84346.5 | 84235 | 86273 | 6 |
| target_tree_plus_niri_delta.uss_kib | 68642 | 68472 | 71140 | 6 |
| tree.anonymous_kib | 43470 | 43344 | 44572 | 6 |
| tree.fds | 35 | 35 | 35 | 6 |
| tree.private_clean_file_kib | 24962 | 24832 | 26376 | 6 |
| tree.private_excluding_clean_file_kib | 43750 | 43624 | 44852 | 6 |
| tree.pss_anon_kib | 43470 | 43344 | 44572 | 6 |
| tree.pss_file_kib | 42538.5 | 42380 | 43361 | 6 |
| tree.pss_kib | 86237 | 86108 | 88161 | 6 |
| tree.pss_shmem_kib | 283 | 283 | 283 | 6 |
| tree.rss_kib | 154718 | 154460 | 156032 | 6 |
| tree.threads | 22 | 22 | 22 | 6 |
| tree.uss_kib | 68692 | 68500 | 71172 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 34972 | 34972 | 34972 | 34972 | 0 |
| stacks | 70 | 70 | 70 | 70 | 0 |
| gl_egl | 40232 | 9782 | 3308 | 3148 | 0 |
| drm_gpu_buffers | 12 | 3 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8900 | 734.5 | 196 | 168 | 0 |
| image_svg | 188 | 22 | 12 | 12 | 0 |
| qt | 32244 | 25067 | 19256 | 1544 | 0 |
| glib | 3376 | 272 | 72 | 72 | 0 |
| c_cpp_runtime | 4500 | 426 | 188 | 124 | 0 |
| executable | 2802 | 2232 | 1660 | 284 | 0 |
| other | 27432 | 12525.5 | 8952 | 3076 | 0 |


