# Task 2 P3 Wayland handoff

- `wayland::Display::connect` takes the loop, logger and XDG paths. Discovery is
  asynchronous. Subscribe to capabilities and outputs, then run `Display::run`.
- `createLayer` takes a generation-aware output ID, logical size, anchors and
  layer policy. `LayerSurface::createPopup` takes the parent-local anchor and an
  input seat/serial. The display publishes pointer and keyboard events.
- Observe `Surface::state` for configure serials, logical and buffer sizes,
  integer/fractional scale, generation, closure, frame and presentation updates.
  Acknowledge the pending serial with `acceptConfigure` before using its size.
- After configuration, `EglWindowBridge::create` gives the renderer the
  Wayland display and one native EGL window. Call `resize(generation)` before
  drawing at a new size. Destroy the EGL surface before destroying the bridge.
- `requestRedraw` marks a dirty surface. `canSubmit` gates rendering on accepted
  configuration, dirtiness and frame callback availability. Call
  `armPresentation(generation)` just before the EGL swap. The swap commits
  viewport, scale, callback and optional presentation feedback together.
- The display, its children and the renderer belong to the loop thread. The loop
  and logger must outlive the display and children.

## Gaps

- The bridge has no separate damage submission or failed-swap rollback API.
  GLES supplies damage at swap time. If a failed swap strands an armed frame,
  the caller must recreate the Wayland surface to resume submissions.
- Actual presentation timing is asynchronous through `Surface::state` when the
  compositor supports presentation-time. A submitted frame has no confirmed
  presentation timestamp yet.
- The bridge exposes no compositor dmabuf main-device feedback or output
  transform mapping. Buffers render upright and generation changes invalidate
  old sizing information.
