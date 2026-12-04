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
- Phase 3 gate. Compare partial and full redraw pixels through resize, scale change, buffer age 0 or unknown, clipping, animation and mixed 60/144 Hz outputs before `render.partialRedraw` can default on.
- Phase 3 gate. Measure frame-time distributions and missed presentations with and without damage tracking.

## Review (v2, 2026-12-04)

The red-team review found two problems. First, v1 both required opt-in for software rendering and prescribed Lite for it. Verdict: PARTIAL. The setting is now tri-state with a visible default (`notify`) instead of refuse-by-default. The spec forbids *silent* enabling, and refusing would leave no shell when the hardware path breaks after a driver update. Second, the review suggested starting with full redraw. Verdict: ACCEPTED (staged damage). Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5–6, 9–10. `source-02.md` §§6, 8. `source-00.md` §§16, 24.
