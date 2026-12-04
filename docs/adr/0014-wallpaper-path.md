# ADR-0014 Wallpaper path

**Status** Proposed  
**Date** 2026-12-04

## Context

The reference compositor advertises `wl_shm`, layer-shell and `wp_viewporter`. It does not advertise the single-pixel-buffer protocol.
The QML reference implements per-output wallpaper and skips corrupt assets.  
Evidence: `wayland-globals.txt`, `niri-outputs.json`, `peer-codex-qml-audit.md`.

## Decision

- Decode static wallpaper on a bounded worker for the target output's physical size, with cancellation on topology or asset change.
- Commit a memfd-backed `wl_shm` buffer on a background layer surface after configure and acknowledgement.
- Retain the compositor-facing buffer until `wl_buffer.release`. Track the lifetime of the buffer handle and client backing storage explicitly.
- After `wl_buffer.release` the compositor no longer reads the buffer, and the client may free it; the compositor's own copy serves repaints.
- The client must rebuild, by re-decoding from the source file, on every configure (size or scale change), output hotplug and compositor restart.
- ASSUMPTION A-1: niri releases shm buffers early. Observe it in Phase 3. If it does not, keep the buffer (about 7.9 MiB for 1920×1080 at four bytes per pixel).
- Budget wallpaper pixels across all outputs in the aggregate ledger. Measure both processes (shell PSS, niri PSS and DRM fdinfo) to show that memory moves rather than disappears.
- Use a 1×1 shm buffer with a viewporter destination for solid fills. Fall back to a correctly sized shm fill if viewporter is missing.
- Defer transitions, which the spec makes optional: none in Lite, and a crossfade in Balanced/Ultra only after the static path passes its Phase 3 checks.
- Keep the last valid image during a failed replacement, or use a solid fill when no valid wallpaper is available.

## Alternatives considered

- A permanent GL swapchain simplifies effects but retains GPU resources for static wallpaper.
- Always keeping the shm buffer is portable and predictable but increases client memory for each output.

## Tradeoffs

Static shm avoids a permanent graphics surface. Early release of backing storage requires compositor-specific evidence.

## Consequences

- **Positive.** Settled wallpaper has no recurring render work and can operate on a simple shared-memory path.
- **Negative.** Multiple high-resolution outputs can retain substantial shm memory on the fallback path.

## Challenge

Keep portable retention as the initial baseline. Compare it with post-release destruction across visibility changes, output reconfigure and resume. Enable destruction only when content persists and memory savings are measurable.

## Verification

- Phase 3 gate. Test release timing, repaint after release, fractional resize, hotplug and compositor restart, measuring both processes' memory.
- Exercise corrupt input, empty collections and hotplug. Verify fallback and count shm bytes and GL resources per output.
- Phase 9 gate. Repeat suspend/resume and hotplug checks before broadening the validated fast path.

## Review (v2, 2026-12-04)

The red-team review noted that `wl_buffer.release` guarantees the compositor stopped reading the buffer, not that it can repaint without the client. Verdict: ACCEPTED. A rebuild on configure, cross-output budgets and both-process measurement were added, and transitions were deferred. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§6–7, 9. `source-02.md` §§6, 8, 10. `source-00.md` §§16, 20, 24.
