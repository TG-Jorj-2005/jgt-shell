# Release benchmark matrix

Requested order: interleaved.

Git HEAD `3b2d4cb6d41d512959cfbadb2f681d8e35d3eaf4`. Dirty `False`. Allow dirty `False`. JGT SHA-256 `f6bbeba672d32ae088236bc5684c2948a3507a11081581178dd9ccb52e62162d`. Quickshell SHA-256 `f73998c207ecc24d22d99fb077a573323084340142e91779d8f5dbe8941a9688`.

## Actual run order (UTC)

| Global run | Pair | Target | Target policy | Compositor policy | Sample | Attempt | Started | Finished | Status | GL / EGL identity | Scope |
|---:|---|---|---|---|---:|---:|---|---|---|---|---|
| 1 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T19:17:12.534322+00:00 | 2026-12-05T19:18:28.037036+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 2 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 1 | 1 | 2026-12-05T19:18:28.038308+00:00 | 2026-12-05T19:19:43.494315+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 3 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T19:19:43.494989+00:00 | 2026-12-05T19:20:58.894835+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 4 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 2 | 1 | 2026-12-05T19:20:58.895560+00:00 | 2026-12-05T19:22:14.332409+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 5 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T19:22:14.332954+00:00 | 2026-12-05T19:23:29.779274+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 6 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 3 | 1 | 2026-12-05T19:23:29.780058+00:00 | 2026-12-05T19:24:45.177077+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 7 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T19:24:45.177959+00:00 | 2026-12-05T19:26:00.591016+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 8 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 4 | 1 | 2026-12-05T19:26:00.591699+00:00 | 2026-12-05T19:27:16.037120+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 9 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T19:27:16.037984+00:00 | 2026-12-05T19:28:31.498747+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |
| 10 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 5 | 1 | 2026-12-05T19:28:31.499862+00:00 | 2026-12-05T19:29:46.913973+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 11 | product-mesa | qml | mesa | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T19:29:46.914702+00:00 | 2026-12-05T19:31:02.353548+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / 4.6 (Compatibility Profile) Mesa 26.2.8 | fixture only |
| 12 | product-mesa | jgt | product | compositor=headless-niri, renderer=gles2, compositor_egl_vendor=mesa, niri_egl_vendor=mesa, drm_driver=i915, render_node_source=boot_vga, boot_vga_matched=True, software=False | 6 | 1 | 2026-12-05T19:31:02.354322+00:00 | 2026-12-05T19:32:17.786218+00:00 | ok | Intel / Mesa Intel(R) Graphics (RPL-S) / OpenGL ES 3.2 Mesa 26.2.8 / Mesa Project / 1.5 / {"main_device_driver": "i915", "policy": "auto", "reason": "mesa-driver", "vendor": "mesa"} | no target injection |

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
| cold_start.startup_ms | 93.202 | 89.8977 | 101.562 | 6 |
| exit_code | 0 | 0 | 0 | 6 |
| frames.draw_calls | 325 | 325 | 335 | 6 |
| frames.frame_cpu_us.max | 4648.29 | 4242.52 | 6018.58 | 6 |
| frames.frame_cpu_us.p50 | 292.307 | 249.866 | 319.938 | 6 |
| frames.frame_cpu_us.p95 | 2038.38 | 1732.13 | 2110.28 | 6 |
| frames.frame_cpu_us.p99 | 4648.29 | 4242.52 | 6018.58 | 6 |
| frames.frame_cpu_us.samples | 43 | 43 | 44 | 6 |
| frames.frames_rendered | 44 | 44 | 45 | 6 |
| frames.frames_skipped_idle | 49.5 | 47 | 51 | 6 |
| frames.full_frames | 43 | 43 | 44 | 6 |
| frames.last_malloc_trim.mono_us | 8.08902e+10 | 8.04753e+10 | 8.1305e+10 | 6 |
| frames.last_repaired_area_fraction | 1 | 1 | 1 | 6 |
| frames.malloc_trim_calls | 1 | 1 | 1 | 6 |
| frames.partial_frames | 0 | 0 | 0 | 6 |
| frames.presented_interval_us.p50 | 258299 | 256988 | 258520 | 6 |
| frames.presented_interval_us.p95 | 1.76772e+07 | 9.11316e+06 | 2.62731e+07 | 6 |
| frames.presented_interval_us.p99 | 7.00647e+07 | 7.00485e+07 | 7.00692e+07 | 6 |
| frames.presented_interval_us.samples | 41 | 41 | 42 | 6 |
| frames.texture_bytes | 262144 | 262144 | 262144 | 6 |
| frames.wallpaper_buffer_released | 0 | 0 | 0 | 6 |
| frames.wallpaper_rebuilds | 0 | 0 | 0 | 6 |
| idle.clock_tick_frames_estimate | 1 | 1 | 1 | 6 |
| idle.context_switches_per_s | 0.200012 | 0.183343 | 0.266682 | 6 |
| idle.cpu_pct | 0 | 0 | 0.0166677 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9963 | 59.9962 | 59.9967 | 6 |
| idle.frames_in_settled_window | 0 | 0 | 0 | 6 |
| idle.gpu_render_busy_ns | 538382 | 518700 | 539708 | 6 |
| idle.rss_growth_kib_per_min | 50.7716 | 5.80247 | 60.9257 | 6 |
| interaction.cpu_ms_per_switch | 2 | 2 | 2.5 | 6 |
| interaction.frame_ipc_errors | 0 | 0 | 0 | 6 |
| interaction.frame_ipc_ms | 1.34185 | 1.22134 | 1.50247 | 6 |
| interaction.frames_per_switch | 2 | 2 | 2 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 22.0842 | 21.0047 | 24.8401 | 6 |
| interaction.rss_peak_kib | 82290 | 82164 | 82432 | 6 |
| main.anonymous_kib | 20592 | 20588 | 20624 | 6 |
| main.fds | 19 | 19 | 19 | 6 |
| main.private_clean_file_kib | 2564 | 2520 | 2600 | 6 |
| main.private_excluding_clean_file_kib | 20606 | 20600 | 20644 | 6 |
| main.pss_anon_kib | 20592 | 20588 | 20624 | 6 |
| main.pss_file_kib | 13215.5 | 13131 | 13417 | 6 |
| main.pss_kib | 33825.5 | 33763 | 34023 | 6 |
| main.pss_shmem_kib | 18 | 18 | 18 | 6 |
| main.rss_kib | 82238 | 82152 | 82388 | 6 |
| main.threads | 8 | 8 | 8 | 6 |
| main.uss_kib | 23182 | 23120 | 23204 | 6 |
| niri.anonymous_kib | 35552 | 35440 | 35564 | 6 |
| niri.pss_anon_kib | 35552 | 35440 | 35564 | 6 |
| niri.pss_kib | 57630.5 | 57460 | 57657 | 6 |
| niri.uss_kib | 40096 | 39932 | 40156 | 6 |
| niri_baseline_without_target.anonymous_kib | 35550 | 35408 | 35564 | 6 |
| niri_baseline_without_target.pss_anon_kib | 35550 | 35408 | 35564 | 6 |
| niri_baseline_without_target.pss_kib | 60853 | 60845 | 62625 | 6 |
| niri_baseline_without_target.uss_kib | 40150 | 39872 | 40164 | 6 |
| startup_ms | 100.029 | 92.4635 | 133.853 | 6 |
| target_tree_plus_niri.anonymous_kib | 56154 | 56028 | 56172 | 6 |
| target_tree_plus_niri.pss_anon_kib | 56154 | 56028 | 56172 | 6 |
| target_tree_plus_niri.pss_kib | 91462 | 91383 | 91483 | 6 |
| target_tree_plus_niri.uss_kib | 63278 | 63080 | 63360 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 20596 | 20588 | 20624 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 20596 | 20588 | 20624 | 6 |
| target_tree_plus_niri_delta.pss_kib | 30585.5 | 28858 | 30624 | 6 |
| target_tree_plus_niri_delta.uss_kib | 23128 | 23052 | 23208 | 6 |
| tree.anonymous_kib | 20592 | 20588 | 20624 | 6 |
| tree.fds | 19 | 19 | 19 | 6 |
| tree.private_clean_file_kib | 2564 | 2520 | 2600 | 6 |
| tree.private_excluding_clean_file_kib | 20606 | 20600 | 20644 | 6 |
| tree.pss_anon_kib | 20592 | 20588 | 20624 | 6 |
| tree.pss_file_kib | 13215.5 | 13131 | 13417 | 6 |
| tree.pss_kib | 33825.5 | 33763 | 34023 | 6 |
| tree.pss_shmem_kib | 18 | 18 | 18 | 6 |
| tree.rss_kib | 82238 | 82152 | 82388 | 6 |
| tree.threads | 8 | 8 | 8 | 6 |
| tree.uss_kib | 23182 | 23120 | 23204 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 15488 | 15488 | 15488 | 15488 | 0 |
| stacks | 98 | 98 | 98 | 98 | 0 |
| gl_egl | 39900 | 11303 | 3312 | 3128 | 0 |
| drm_gpu_buffers | 8 | 4 | 0 | 0 | 0 |
| wayland_shm | 4 | 2 | 0 | 0 | 0 |
| text_fonts | 7514 | 789.5 | 200 | 168 | 0 |
| image_svg | 1380 | 961 | 868 | 516 | 0 |
| qt | 0 | 0 | 0 | 0 | 0 |
| glib | 2116 | 188 | 80 | 72 | 0 |
| c_cpp_runtime | 4438 | 486 | 304 | 116 | 0 |
| executable | 1440 | 1440 | 1440 | 12 | 0 |
| other | 9954 | 3017 | 1418 | 1036 | 0 |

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
| idle.context_switches_per_s | 0.666709 | 0.600035 | 0.71671 | 6 |
| idle.cpu_pct | 0.0166677 | 0.016667 | 0.0333353 | 6 |
| idle.dgpu_runtime_active_ms | 0 | 0 | 0 | 6 |
| idle.elapsed_s | 59.9965 | 59.9959 | 59.9987 | 6 |
| idle.gpu_render_busy_ns | 570102 | 238628 | 809432 | 6 |
| idle.rss_growth_kib_per_min | -900.646 | -1016.96 | -110.241 | 6 |
| interaction.cpu_ms_per_switch | 5 | 4.5 | 5.5 | 6 |
| interaction.ipc_errors | 0 | 0 | 0 | 6 |
| interaction.ipc_reply_ms | 23.5462 | 22.0311 | 24.691 | 6 |
| interaction.rss_peak_kib | 154874 | 154492 | 156148 | 6 |
| main.anonymous_kib | 43522 | 43296 | 44756 | 6 |
| main.fds | 35 | 35 | 35 | 6 |
| main.private_clean_file_kib | 22318 | 22152 | 22520 | 6 |
| main.private_excluding_clean_file_kib | 43802 | 43576 | 45036 | 6 |
| main.pss_anon_kib | 43522 | 43296 | 44756 | 6 |
| main.pss_file_kib | 43761 | 43639 | 43922 | 6 |
| main.pss_kib | 87537.5 | 87470 | 88688 | 6 |
| main.pss_shmem_kib | 283 | 283 | 283 | 6 |
| main.rss_kib | 154386 | 154036 | 155628 | 6 |
| main.threads | 22 | 22 | 23 | 6 |
| main.uss_kib | 66120 | 65832 | 67276 | 6 |
| niri.anonymous_kib | 35550 | 35512 | 35564 | 6 |
| niri.pss_anon_kib | 35550 | 35512 | 35564 | 6 |
| niri.pss_kib | 57637.5 | 57500 | 57657 | 6 |
| niri.uss_kib | 40118 | 39968 | 40136 | 6 |
| niri_baseline_without_target.anonymous_kib | 35550 | 35484 | 35564 | 6 |
| niri_baseline_without_target.pss_anon_kib | 35550 | 35484 | 35564 | 6 |
| niri_baseline_without_target.pss_kib | 60845 | 60719 | 60859 | 6 |
| niri_baseline_without_target.uss_kib | 40150 | 39992 | 40164 | 6 |
| startup_ms | 220.09 | 204.482 | 258.285 | 6 |
| target_tree_plus_niri.anonymous_kib | 79072 | 78860 | 80300 | 6 |
| target_tree_plus_niri.pss_anon_kib | 79072 | 78860 | 80300 | 6 |
| target_tree_plus_niri.pss_kib | 145182 | 144998 | 146319 | 6 |
| target_tree_plus_niri.uss_kib | 106246 | 105824 | 107392 | 6 |
| target_tree_plus_niri_delta.anonymous_kib | 43522 | 43296 | 44756 | 6 |
| target_tree_plus_niri_delta.pss_anon_kib | 43522 | 43296 | 44756 | 6 |
| target_tree_plus_niri_delta.pss_kib | 84336.5 | 84270 | 85482 | 6 |
| target_tree_plus_niri_delta.uss_kib | 66096 | 65832 | 67232 | 6 |
| tree.anonymous_kib | 43522 | 43296 | 44756 | 6 |
| tree.fds | 35 | 35 | 35 | 6 |
| tree.private_clean_file_kib | 22318 | 22152 | 22520 | 6 |
| tree.private_excluding_clean_file_kib | 43802 | 43576 | 45036 | 6 |
| tree.pss_anon_kib | 43522 | 43296 | 44756 | 6 |
| tree.pss_file_kib | 43761 | 43639 | 43922 | 6 |
| tree.pss_kib | 87537.5 | 87470 | 88688 | 6 |
| tree.pss_shmem_kib | 283 | 283 | 283 | 6 |
| tree.rss_kib | 154386 | 154036 | 155628 | 6 |
| tree.threads | 22 | 22 | 23 | 6 |
| tree.uss_kib | 66120 | 65832 | 67276 | 6 |

### Main-process memory attribution (median KiB)

| Category | RSS | PSS | Private | Anonymous | Swap |
|---|---:|---:|---:|---:|---:|
| heap_anon | 35028 | 35028 | 35028 | 35028 | 0 |
| stacks | 68 | 68 | 68 | 68 | 0 |
| gl_egl | 40056 | 11335.5 | 3276 | 3148 | 0 |
| drm_gpu_buffers | 12 | 3 | 0 | 0 | 0 |
| wayland_shm | 0 | 0 | 0 | 0 | 0 |
| text_fonts | 8886 | 774 | 184 | 168 | 0 |
| image_svg | 194 | 32 | 12 | 12 | 0 |
| qt | 32354 | 22969 | 14910 | 1544 | 0 |
| glib | 3364 | 274.5 | 74 | 72 | 0 |
| c_cpp_runtime | 4500 | 426 | 188 | 124 | 0 |
| executable | 2792 | 2092 | 1392 | 284 | 0 |
| other | 27182 | 14401 | 11002 | 3076 | 0 |


