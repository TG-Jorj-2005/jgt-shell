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
- Rebuild on size, scale or wallpaper configuration changes and when no retained buffer is available. Acknowledge and commit unchanged geometry with the retained attachment. Decode and build an initial buffer for each new output or compositor session.
- ASSUMPTION A-1, observed false for niri 26.04 on 2026-12-05 (see Verification): niri releases shm buffers early. Observe release timing in Phase 3 while retaining the last committed buffer per output (about 7.9 MiB for 1920×1080 at four bytes per pixel). Same-size, same-scale configures of a retained wallpaper leave the rebuild counter unchanged.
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

- Phase 3 gate. Test release timing, repaint after release, fractional resize, hotplug and compositor restart, measuring both processes' memory. Status on 2026-12-05:
  - Release timing and both processes' memory: done (A-1 observation below).
  - Repaint after release: not applicable on niri 26.04, which never releases a displayed buffer.
  - Fractional resize: done. Scale reconfigures on niri appear in the A-1 probe. On Sway, `shell_e2e_wallpaper_reconfigure` covers an image wallpaper, and `shell_e2e_fractional` covers 1.5×.
  - Hotplug: done on Sway (`shell_e2e_lifecycle` hotplug cycles with ledger accounting). Not run on niri.
  - Compositor restart: deferred to the Phase 9 reliability gate. A lost Wayland connection ends the shell with `JGT-WAYLAND-001`. A fresh start then decodes again. No service unit ships yet: packaging is Phase 11, so automatic restart is unverified.
- A-1 observation (MEASURED, 2026-12-05). Source: `benchmarks/probes/wallpaper_release_probe.py` on a private nested niri 26.04 with Intel Mesa, a 1920×1080 opaque PNG and the Lite profile. [Raw](../reports/evidence/task-02/g5/a1-wallpaper-release.txt)
  - **niri does not release early.** Over 88 s of idle, ten workspace switches and an overview open and close, `wallpaper_buffer_released` stayed 0. niri released a buffer only when a reconfigure replaced it: a scale change to 1.5 and back gave 1, then 2 releases and 2 rebuilds. The solid-fill matrices agree: a 1×1 buffer was never released in 12 runs.
  - **Memory location.** The 7.9 MiB buffer is shared memory mapped by both processes. Shell `Pss_Shmem` is about 4.0 MiB and niri `Pss_Shmem` about 7.8–9.9 MiB, so PSS splits the buffer between them. The 1×1 viewporter path for solid fills avoids that cost entirely.
  - **Consequence.** ASSUMPTION A-1 is false for niri 26.04. The portable retention baseline stays: keep the last committed buffer per output and count it in the image ledger. Early release would need a compositor change, and is not planned.
  - **Allocator retention, fixed.** Before the fix, each reconfigure left about 8 MiB of free heap: shell `Pss_Anon` went from 21.0 to 29.2 MiB, `mallinfo2` free from 2.9 to 10.9 MiB, with in-use memory unchanged. glibc had raised its mmap threshold to the first freed decode buffer. The next decode then came from a worker arena whose freed top chunk `malloc_trim` does not release. `apps/shell/main.cpp` now fixes `M_MMAP_THRESHOLD` at 1 MiB, and after two reconfigures `Pss_Anon` stays at 20.8 MiB.
- `jgtctl status` exposes cumulative `wallpaper_buffer_released` events and successful post-initial buffer builds in `wallpaper_rebuilds`. Compare `wallpaper_buffers_retained` with `wallpaper_buffers_awaiting_release` to identify the current buffers still held by the compositor. The Phase 3 observation build keeps the last committed buffer per output under the portable retention baseline.
- Exercise corrupt input, empty collections and hotplug. Verify fallback and count shm bytes and GL resources per output.
- No-viewporter ledger pressure (VERIFIED, `shell_e2e_ledger_pressure`, headless sway, 2026-12-05). A test-only `LD_PRELOAD` shim (`tests/integration/no_viewporter.cpp`) hides `wp_viewporter`; the shell has no switch for it. Under the Lite 24 MiB ledger, outputs of 1280×720 and 2×2560×1440 need full-size solid buffers (3.5 + 2 × 14.1 MiB). One large output stays blank with `JGT-RES-002`, and it recovers when the other large output is unplugged. A runtime output resized past the budget keeps its previous backdrop. Unplugging returns the shm and ledger bytes to their earlier values, and `image_ledger_peak_bytes` stays at or below `image_ledger_limit_bytes`. Per output, `jgtctl status` reports `wallpaper_state` (`current`, `previous`, `budget-blocked`, `pending`, `none`, `closed`) and `wallpaper_size`. Mutations that leave the viewporter visible or disable the blank-output retry make the test fail.
- OPEN: a resize under pressure without the viewporter keeps a wrongly sized previous backdrop until the next configure or a reclaimed reservation. Retrying it after an unplug, as blank outputs do, is a possible follow-up.
- Phase 9 gate. Repeat suspend/resume and hotplug checks before broadening the validated fast path.

## Review (v2, 2026-12-04)

The red-team review noted that `wl_buffer.release` guarantees the compositor stopped reading the buffer, not that it can repaint without the client. Verdict: ACCEPTED. A rebuild on configure, cross-output budgets and both-process measurement were added, and transitions were deferred. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§6–7, 9. `source-02.md` §§6, 8, 10. `source-00.md` §§16, 20, 24.
