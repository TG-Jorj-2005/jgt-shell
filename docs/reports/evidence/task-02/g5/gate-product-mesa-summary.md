# Release benchmark matrix

Requested order: interleaved.

Git HEAD `e12bdbe2c858232bccd855cd557211e0c82c64e7`. Dirty `False`. Allow dirty `False`. JGT SHA-256 `57744fa4dfdeb2e2e22538489d16ae1221d2b558652afcb28ce28dac35a01bad`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

## Actual run order (UTC)

| Global run | Pair | Target | Target policy | Compositor policy | Sample | Attempt | Started | Finished | Status | GL / EGL identity | Scope |
|---:|---|---|---|---|---:|---:|---|---|---|---|---|
| 1 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T19:56:01.410248+00:00 | 2026-12-05T19:57:17.024635+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 2 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T19:57:17.025540+00:00 | 2026-12-05T19:58:32.440328+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 3 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T19:58:32.440989+00:00 | 2026-12-05T19:59:47.848786+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 4 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T19:59:47.849470+00:00 | 2026-12-05T20:01:03.405694+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 5 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T20:01:03.406652+00:00 | 2026-12-05T20:02:18.951387+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 6 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T20:02:18.952335+00:00 | 2026-12-05T20:03:34.380452+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 7 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T20:03:34.381174+00:00 | 2026-12-05T20:04:49.794751+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 8 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T20:04:49.795660+00:00 | 2026-12-05T20:06:05.357472+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 9 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T20:06:05.358354+00:00 | 2026-12-05T20:07:20.925477+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 10 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T20:07:20.926267+00:00 | 2026-12-05T20:08:36.328700+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 11 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T20:08:36.329132+00:00 | 2026-12-05T20:09:51.736636+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 12 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T20:09:51.737157+00:00 | 2026-12-05T20:11:07.288252+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |

- [jgt / product](jgt-product/summary.md)
- [qml / mesa](qml-mesa/summary.md)

headless-niri, renderer gles2, requested EGL policy product, 10.0 s warmup, 60.0 s idle.

RSS budgets are non-gating. Idle CPU budget is 0.1% of one logical CPU.

## jgt / product

6 of 6 runs completed.

Zero-frame settled window — 6 pass, 0 fail, 0 unverified.

VERIFIED cold start (JGT binary evicted) — 6 samples.

| Metric | Median | Min | Max | Samples |
|---|---:|---:|---:|---:|
| cold_start.first_presentation_ms | 110.98 | 105.957 | 119.502 | 6 |
| cold_start.startup_ms | 97.4433 | 92.3346 | 105.229 | 6 |
| exit_code | 0 | 0 | 0 | 6 |
| first_presentation_ms | 106.123 | 100.806 | 160.32 | 6 |
| frames.draw_calls | 330 | 325 | 335 | 6 |
| frames.frame_cpu_us.max | 4404.52 | 4323.28 | 4668.65 | 6 |
| frames.frame_cpu_us.p50 | 294.947 | 279.694 | 315.151 | 6 |
| frames.frame_cpu_us.p95 | 1945.65 | 1031.21 | 2267.72 | 6 |
| frames.frame_cpu_us.p99 | 4404.52 | 4323.28 | 4668.65 | 6 |
| frames.frame_cpu_us.samples | 43.5 | 43 | 44 | 6 |
| frames.frames_rendered | 44.5 | 44 | 45 | 6 |
| frames.frames_skipped_idle | 51.5 | 49 | 54 | 6 |
| frames.full_frames | 43.5 | 43 | 44 | 6 |
| frames.last_malloc_trim.mono_us | 8.32193e+10 | 8.28042e+10 | 8.36344e+10 | 6 |
| frames.last_repaired_area_fraction | 1 | 1 | 1 | 6 |
| frames.malloc_trim_calls | 1 | 1 | 1 | 6 |
| frames.partial_frames | 0 | 0 | 0 | 6 |
| frames.presented_interval_us.p50 | 258039 | 257915 | 258481 | 6 |
| frames.presented_interval_us.p95 | 1.18735e+07 | 8.13094e+06 | 1.56199e+07 | 6 |
| frames.presented_interval_us.p99 | 7.01151e+07 | 7.0105e+07 | 7.01231e+07 | 6 |
| frames.presented_interval_us.samples | 41.5 | 41 | 42 | 6 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 6 |
| frames.wallpaper_buffer_released | 0 | 0 | 0 | 6 |
| frames.wallpaper_rebuilds | 0 | 0 | 0 | 6 |
| idle.clock_tick_frames_estimate | 1 | 1 | 1 | 6 |
| idle.context_switches_per_s | 0.21668 | 0.150011 | 0.233352 | 6 |
| idle.cpu_pct | 0 | 0 | 0.033336 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9955 | 59.9952 | 59.9967 | 6 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 6 |
| idle.gpu_render_busy_ns | 538278 | 518596 | 539032 | 6 |
| idle.rss_growth_kib_per_min | 29.2754 | 0 | 47.4749 | 6 |
| interaction.cpu_ms_per_switch | 2.5 | 1.5 | 2.5 | 6 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 6 |
| interaction.frame_ipc_ms | 1.41638 | 1.31364 | 1.46462 | 6 |
| interaction.frames_per_switch | 2 | 2 | 2.05 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 22.287 | 21.7417 | 22.7206 | 6 |
| interaction.rss_peak_kib | 82300 | 82248 | 82420 | 6 |
| main.anonymous_kib | 20642 | 20600 | 20740 | 6 |
| main.fds | 19 | 19 | 19 | 6 |
| main.private_clean_file_kib | 2564 | 2524 | 2592 | 6 |
| main.private_excluding_clean_file_kib | 20656 | 20612 | 20752 | 6 |
| main.pss_anon_kib | 20642 | 20600 | 20740 | 6 |
| main.pss_file_kib | 13279 | 13254 | 13324 | 6 |
| main.pss_kib | 33946.5 | 33883 | 34033 | 6 |
| main.pss_shmem_kib | 18 | 18 | 18 | 6 |
| main.rss_kib | 82280 | 82232 | 82412 | 6 |
| main.threads | 8 | 8 | 9 | 6 |
| main.uss_kib | 23204 | 23148 | 23316 | 6 |
| niri.anonymous_kib | 35820 | 35748 | 35832 | 6 |
| niri.pss_anon_kib | 35820 | 35748 | 35832 | 6 |
| niri.pss_kib | 58018.5 | 57832 | 58046 | 6 |
| niri.uss_kib | 40528 | 40344 | 40560 | 6 |
| niri_baseline_without_target.anonymous_kib | 35818 | 35708 | 35832 | 6 |
| niri_baseline_without_target.pss_anon_kib | 35818 | 35708 | 35832 | 6 |
| niri_baseline_without_target.pss_kib | 61334 | 61324 | 63040 | 6 |
| niri_baseline_without_target.uss_kib | 40606 | 40324 | 40620 | 6 |
| startup_ms | 92.1095 | 86.9046 | 130.833 | 6 |
| target_tree_plus_niri.anonymous_kib | 56462 | 56352 | 56572 | 6 |
| target_tree_plus_niri.pss_anon_kib | 56462 | 56352 | 56572 | 6 |
| target_tree_plus_niri.pss_kib | 91965 | 91737 | 92079 | 6 |
| target_tree_plus_niri.uss_kib | 63732 | 63532 | 63876 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 20644 | 20600 | 20740 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 20644 | 20600 | 20740 | 6 |
| target_tree_plus_niri_delta.pss_kib | 30639 | 28697 | 30739 | 6 |
| target_tree_plus_niri_delta.uss_kib | 23148 | 23060 | 23256 | 6 |
| tree.anonymous_kib | 20642 | 20600 | 20740 | 6 |
| tree.fds | 19 | 19 | 19 | 6 |
| tree.private_clean_file_kib | 2564 | 2524 | 2592 | 6 |
| tree.private_excluding_clean_file_kib | 20656 | 20612 | 20752 | 6 |
| tree.pss_anon_kib | 20642 | 20600 | 20740 | 6 |
| tree.pss_file_kib | 13279 | 13254 | 13324 | 6 |
| tree.pss_kib | 33946.5 | 33883 | 34033 | 6 |
| tree.pss_shmem_kib | 18 | 18 | 18 | 6 |
| tree.rss_kib | 82280 | 82232 | 82412 | 6 |
| tree.threads | 8 | 8 | 9 | 6 |
| tree.uss_kib | 23204 | 23148 | 23316 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 15498 | 15498 | 15498 | 15498 | 0 |
| stacks | 96 | 96 | 96 | 96 | 0 |
| gl_egl | 39916 | 11413 | 3340 | 3128 | 0 |
| drm_gpu_buffers | 8 | 4 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7520 | 779 | 188 | 168 | 0 |
| image_svg | 1356 | 956.5 | 868 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 176 | 72 | 72 | 0 |
| c_cpp_runtime | 4444 | 490 | 308 | 116 | 0 |
| executable | 1452 | 1452 | 1452 | 12 | 0 |
| other | 9902 | 2993 | 1394 | 1036 | 0 |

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
| first_presentation_ms | — | — | — | 0 |
| idle.context_switches_per_s | 0.70837 | 0.600032 | 0.783378 | 6 |
| idle.cpu_pct | 0.0166676 | 0 | 0.0333353 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9968 | 59.9965 | 59.997 | 6 |
| idle.gpu_render_busy_ns | 816660 | 647868 | 859560 | 6 |
| idle.rss_growth_kib_per_min | -521.266 | -1078.93 | -15.8166 | 6 |
| interaction.cpu_ms_per_switch | 5 | 4.5 | 5 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 21.9428 | 21.3084 | 23.7377 | 6 |
| interaction.rss_peak_kib | 155270 | 154572 | 155996 | 6 |
| main.anonymous_kib | 44006 | 43240 | 44620 | 6 |
| main.fds | 35 | 35 | 35 | 6 |
| main.private_clean_file_kib | 22836 | 22724 | 22928 | 6 |
| main.private_excluding_clean_file_kib | 44286 | 43520 | 44900 | 6 |
| main.pss_anon_kib | 44006 | 43240 | 44620 | 6 |
| main.pss_file_kib | 44128 | 44025 | 44155 | 6 |
| main.pss_kib | 88437 | 87574 | 89049 | 6 |
| main.pss_shmem_kib | 283 | 283 | 283 | 6 |
| main.rss_kib | 154810 | 154068 | 155540 | 6 |
| main.threads | 22 | 22 | 23 | 6 |
| main.uss_kib | 67172 | 66244 | 67768 | 6 |
| niri.anonymous_kib | 35818 | 35788 | 35832 | 6 |
| niri.pss_anon_kib | 35818 | 35788 | 35832 | 6 |
| niri.pss_kib | 57976 | 57829 | 58009 | 6 |
| niri.uss_kib | 40458 | 40312 | 40496 | 6 |
| niri_baseline_without_target.anonymous_kib | 35818 | 35784 | 35832 | 6 |
| niri_baseline_without_target.pss_anon_kib | 35818 | 35784 | 35832 | 6 |
| niri_baseline_without_target.pss_kib | 61326 | 61170 | 61340 | 6 |
| niri_baseline_without_target.uss_kib | 40606 | 40456 | 40620 | 6 |
| startup_ms | 226.971 | 218.253 | 243.977 | 6 |
| target_tree_plus_niri.anonymous_kib | 79820 | 79056 | 80452 | 6 |
| target_tree_plus_niri.pss_anon_kib | 79820 | 79056 | 80452 | 6 |
| target_tree_plus_niri.pss_kib | 146348 | 145442 | 147058 | 6 |
| target_tree_plus_niri.uss_kib | 107570 | 106704 | 108264 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 44006 | 43240 | 44620 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 44006 | 43240 | 44620 | 6 |
| target_tree_plus_niri_delta.pss_kib | 85089.5 | 84236 | 85718 | 6 |
| target_tree_plus_niri_delta.uss_kib | 67020 | 66124 | 67644 | 6 |
| tree.anonymous_kib | 44006 | 43240 | 44620 | 6 |
| tree.fds | 35 | 35 | 35 | 6 |
| tree.private_clean_file_kib | 22836 | 22724 | 22928 | 6 |
| tree.private_excluding_clean_file_kib | 44286 | 43520 | 44900 | 6 |
| tree.pss_anon_kib | 44006 | 43240 | 44620 | 6 |
| tree.pss_file_kib | 44128 | 44025 | 44155 | 6 |
| tree.pss_kib | 88437 | 87574 | 89049 | 6 |
| tree.pss_shmem_kib | 283 | 283 | 283 | 6 |
| tree.rss_kib | 154810 | 154068 | 155540 | 6 |
| tree.threads | 22 | 22 | 23 | 6 |
| tree.uss_kib | 67172 | 66244 | 67768 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 35510 | 35510 | 35510 | 35510 | 0 |
| stacks | 68 | 68 | 68 | 68 | 0 |
| gl_egl | 40078 | 11464 | 3304 | 3148 | 0 |
| drm_gpu_buffers | 12 | 3 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8902 | 772.5 | 176 | 168 | 0 |
| image_svg | 190 | 31 | 12 | 12 | 0 |
| qt | 32174 | 22793 | 14716 | 1544 | 0 |
| glib | 3374 | 267 | 72 | 72 | 0 |
| c_cpp_runtime | 4500 | 426 | 188 | 124 | 0 |
| executable | 2792 | 2092 | 1392 | 284 | 0 |
| other | 27282 | 14833 | 11646 | 3076 | 0 |


