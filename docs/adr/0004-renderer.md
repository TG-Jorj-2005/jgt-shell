# ADR-0004 Renderer

**Status** Proposed  
**Date** 2026-12-04

## Context

The reference probe verified Mesa EGL 1.5 and Intel GLES 3.2, with buffer age, partial update and swap-with-damage extensions.
The same probe obtained GLES 3.2 through llvmpipe.
Noctalia uses GLES 2, full-surface clears and Wayland callback pacing.  
Evidence: `egl-gles-probe.txt`, `peer-codex-noctalia-analysis.md`.

## Decision

- Implement a narrow `RenderBackend` with a GLES 3.0 baseline. Prefer EGL 1.5 with EGL 1.4 plus `EXT_platform_wayland` as fallback.
- Own one `EGLDisplay` and one `EGLContext` per shell renderer, with one `EGLSurface` per GL-backed `wl_surface`.
- Separate logical layout from buffer pixel dimensions. Negotiate fractional scale and viewport support.
- Batch premultiplied-alpha SDF quads for rectangles, corners, borders, gradients and shadows. Clip with scissor or stencil as appropriate.
- Pre-link programs during initialisation, using `KHR_parallel_shader_compile` when supported.
- Request reset notification where supported and use the recovery policy in ADR-0012.
- Use swap interval zero and Wayland frame callbacks. Submit a new frame only for visible dirtiness or an active animation.
- Always send precise `wl_surface.damage_buffer` regions to the compositor.
- Stage repaint damage, as source-02 §6 allows ("where correct and beneficial"):
  - Phase 2: full repaint of a dirty surface, with no buffer-age reuse.
  - Phase 3: buffer-age repair (`EXT_buffer_age` + `KHR_partial_update` or swap-with-damage) behind `render.partialRedraw`, default off. It becomes the default only after pixel-comparison tests pass and a GPU-time or power benefit is measured.
- Keep the scene graph and widgets free of GL types, so a CPU raster backend stays possible ([ADR-0020](0020-cpu-raster-backend.md)).
- Keep the program count small: compiling the first program costs about 6 MiB anon on iris (`render-path-floor.txt`).
- Delegate background blur to the compositor and supply readable opaque or translucent fallbacks.
- Govern software renderers (llvmpipe, softpipe, swrast) with `graphics.softwareRendering`:
  - `notify` (default): run in forced Lite, raise `JGT-GPU-005` (warning, health Degraded), show a persistent bar indicator and one notification, and explain the fix in Doctor. It is never silent.
  - `refuse`: exit with an actionable report (`JGT-GPU-005` as an error).
  - `allow`: tests and CI only, with no indicator.
- If EGL initialisation fails, produce the actionable diagnostic report before any fallback.

## Alternatives considered

- GLES 2 widens device coverage but gives up the common GLES 3.0 feature baseline and adds branching.
- Vulkan or Skia expands the initial backend and dependency scope before evidence justifies it.
- CPU raster (cairo/pixman into `wl_shm`) has a much lower memory floor (29.7–30.0 MiB RSS against 75.3–75.7 MiB for GLES pinned to Mesa, `render-path-floor.txt`). It puts compositing on the CPU, costs compositor-side uploads, and would be a second renderer. It is deferred in [ADR-0020](0020-cpu-raster-backend.md).

## Tradeoffs

Damage tracking can reduce GPU work. Buffer age and scale changes add correctness cases.

## Consequences

- **Positive.** Quiescent outputs stop generating frame submissions.
- **Negative.** Unsupported drivers need actionable diagnostics and a usable offline CLI.

## Verification

- Phase 1 gate. Exercise EGL initialisation, surface teardown and software admission in isolated environments.
- Phase 2 gate. Full repaint only. Require zero frames after settling, and correct `damage_buffer` regions.
- Before `render.partialRedraw` can default on, compare partial and full redraw pixels through resize, scale change, buffer age 0 or unknown, clipping, animation and mixed 60/144 Hz outputs. These were Phase 3 gate items. The owner-approved Phase 3 exit (ROADMAP) asks only that partial redraw be evaluated behind the flag, so they were deferred on 2026-12-05 to the default-on decision. The flag stays off. Done so far: buffer age 0, unknown and resize on llvmpipe and Intel (`gles_partial_redraw`, `gles_partial_redraw_hw`).
- Before the default-on decision, likewise deferred on 2026-12-05: measure frame-time distributions and missed presentations with and without damage tracking. The partial-redraw probe measured only GPU render-engine time and CPU per frame.

## Implementation status (Phase 3, 2026-12-05)

`render.partialRedraw` is implemented and stays **off by default**.

- The OpenGL ES backend queries `EGL_EXT_buffer_age`. It repairs the bounding box of this frame's scene damage plus the damage of the `age - 1` previous frames, keeping three frames of history.
  - Age 0 or unknown is a full repaint.
  - So are a size, scale, clear colour or configure-generation change, an abandoned frame and an age beyond the history.
- Drawing and clearing are scissored to the repair box. `eglSetDamageRegionKHR` is used when `EGL_KHR_partial_update` exists.
- The compositor receives only this frame's damage through swap-with-damage. With the option off, it receives the full buffer.
- Status reports per-bar `bar_last_swap_damage`, and `render.full_frames`, `partial_frames` and `last_repaired_area_fraction`.

Pixel equality is verified:
- `gles_partial_redraw` and `gles_partial_redraw_hw` draw 24 frames, comparing every back buffer byte for byte against a full repaint. Each frame has a colour change, a moving translucent element and a nested rounded clip whose content changes.
  - On llvmpipe under Pixman, the back buffer is always age 1.
  - On Intel iris with a GLES2 compositor, ages reach 3.
  - A mutation that ignores the history fails only the hardware run.
- Unit tests cover ages 0 to 5, history overflow and fractional-scale rounding.
- Resize and scale change are covered by the full-repaint rule (unit-tested) and the E2E damage assertion at 1.5x.

Benefit (MEASURED 2026-12-05, `benchmarks/probes/partial_probe.py`; raw output in `docs/reports/evidence/task-02/g5/partial-redraw.jsonl`):
- Environment: release `2ebcfd3`, private nested niri 26.04, Intel RPL-S (i915, Mesa 26.2.8), Lite profile. The workload is 40 niri workspace switches 250 ms apart. Six runs in ABBA order: off, on, on, off, off, on.
- With the option on, 80 of 87 frames were partial, and the last repaired area was 2.8% of the buffer.
- DRM render-engine time over the 40 switches (fdinfo `drm-engine-render`): 71.7–95.0 ms off (median 73.8) and 28.3–35.8 ms on (median 35.5), about −52%.
- Frame CPU p50 did not change measurably: 297–337 µs off and 276–337 µs on. The CPU builds the same draw list, and the saving is in GPU fill.

Not yet measured: power, AMD and NVIDIA drivers, and mixed 60/144 Hz outputs.

Both conditions for enabling it are now met on Intel: pixel equivalence and a measured benefit. The default stays off until the Phase 3 go/no-go review decides, because buffer-age behaviour on other drivers is unverified (Phase 10). Recommendation: enable by default after an AMD or NVIDIA equality run, or enable it for Mesa drivers only.

## Review (v2, 2026-12-04)

The red-team review found two problems. First, v1 both required opt-in for software rendering and prescribed Lite for it. Verdict: PARTIAL. The setting is now tri-state with a visible default (`notify`) instead of refuse-by-default. The spec forbids *silent* enabling, and refusing would leave no shell when the hardware path breaks after a driver update. Second, the review suggested starting with full redraw. Verdict: ACCEPTED (staged damage). Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5–6, 9–10. `source-02.md` §§6, 8. `source-00.md` §§16, 24.
