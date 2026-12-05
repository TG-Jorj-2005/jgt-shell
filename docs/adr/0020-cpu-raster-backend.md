# ADR-0020 CPU raster backend for Lite

**Status** Deferred by owner decision on 2026-12-05  
**Date** 2026-12-04, deferral confirmed 2026-12-05

## Context

The spec's idle RSS budgets are Lite 45, Balanced 60 and Ultra 80 MiB (source-03 §9). Task 1 measured the memory floor of two ways to draw a bar-sized surface plus Pango text on the reference laptop. The probes created no Wayland surface, and each ran 3 times.

| Path, final stage | RSS (MiB) | PSS (MiB) | USS (MiB) |
|---|---|---|---|
| CPU raster: cairo/pixman into memfd buffers (bar 1920×48 and panel 800×600, double-buffered), Pango with a Latin line and a fallback line | 29.7–30.0 | 12.1–12.2 | 10.1–10.2 |
| GLES3 with the glvnd vendor pinned to Mesa: 2 FBOs, one program and one draw, the same Pango text uploaded as a texture | 75.3–75.7 | 26.1 | 18.7 |

- With the default glvnd vendor order, the GLES path is about 40 MiB RSS higher still. That is an ESTIMATE, based on the pinning delta measured with `mem_floor.c`.
- The CPU-raster buffers count fully in the probe. A real `wl_shm` client shares them with the compositor.
- The dGPU stayed suspended during all runs.

Evidence: `render-path-floor.txt`, `glvnd-pinning-floor.txt`, `memory-floor.txt`.

So on this machine no GLES path meets the Lite or Balanced RSS budget before any shell code runs. Only CPU raster leaves room: about 15 MiB under Lite and about 30 MiB under Balanced.

The spec says "Implement OpenGL ES first" and "Do not implement Vulkan or a second full software renderer without demonstrated need" (source-02 §6). It also delegates blur to the compositor, and niri advertises `ext_background_effect_manager_v1`.

## Decision

- Do not implement a CPU raster backend now. GLES remains the only backend ([ADR-0004](0004-renderer.md)).
- Keep the scene graph, widgets and `RenderBackend` interface free of GL types, so a CPU backend stays a contained addition.
- OPEN-5 is resolved without RSS gating ([ADR-0013](0013-memory-metrics.md)). The RSS measurements above therefore do not count as "demonstrated need".
- Reopen only if either holds:
  - RSS gating is reinstated;
  - the product configuration misses the absolute private-memory clause of the ADR-0013 gate.
- If adopted, the CPU backend serves the Lite profile only:
  - it renders into `wl_shm` buffers with damage-limited updates;
  - it relies on compositor blur;
  - it has reduced effects.

## Alternatives considered

- **GLES only, with PSS/USS gating.** This is the recommended default. It has one renderer, and its system-wide cost difference is the PSS delta (about 14 MiB), not the RSS delta (about 45 MiB), because driver libraries are shared with the compositor.
- **CPU raster as the only backend.** It conflicts with "Implement OpenGL ES first". It also costs more CPU and compositor upload bandwidth for animations on large surfaces at 144 Hz.
- **Lazy EGL initialisation only when a GPU-heavy surface opens.** Driver libraries stay mapped after the first use, so idle RSS would not return to the CPU-raster floor.

## Tradeoffs

A second backend lowers the Lite floor substantially, but it doubles rendering test surfaces (pixel parity) and adds compositor-side uploads of shm damage.

## Consequences

- **Positive.** The RSS budgets become reachable for Lite and Balanced, if the user requires RSS gating.
- **Negative.**
  - Two backends to maintain.
  - Effects differ between Lite and the GLES profiles.
  - Animations on large surfaces cost more CPU.

## Verification

- Phase 2 gate. Check that no GL type leaks out of the renderer module, for example with a dependency check in CI.
- Phase 3 gate. Measure the native subset (bar, dock, wallpaper) in PSS, USS and RSS against the QML subset. Record the decision on this ADR with the numbers.
- If adopted: pixel-comparison tests between the CPU and GLES backends on the Lite feature set, plus CPU and wakeup measurements during animations.

## Related requirements

`source-03.md` §9. `source-02.md` §§6, 9. `source-00.md` §§6, 16.
