# ADR-0003 Event loop

**Status** Proposed  
**Date** 2026-12-04

## Context

Wayland, Niri IPC, service buses, audio and workers must share a responsive UI runtime.
Noctalia uses `poll()` with Wayland prepare/read/cancel symmetry.
The QML idle sample recorded two CPU ticks over 60.2 seconds, a coarse measurement of steady-state CPU cost.  
Evidence: `peer-codex-noctalia-analysis.md`, `qml-shell-baseline-60s.txt`.

## Decision

- Run UI, Wayland dispatch and rendering on one thread with close-on-exec `epoll` and RAII-owned descriptors.
- Dispatch pending Wayland events before retrying `prepare_read`. Flush and watch `EPOLLOUT` only while flush is blocked on `EAGAIN`.
- After waiting, resolve every successful prepare with `read_events` or `cancel_read` before handling unrelated callbacks, including on error or interruption.
- Post worker results through `eventfd`. Use `CLOCK_MONOTONIC` timerfds for durations and deadlines.
- Use a `CLOCK_REALTIME` timerfd with absolute time and `TFD_TIMER_CANCEL_ON_SET` for wall-clock display scheduling.
- Block INT, TERM, HUP and CHLD before creating threads. Consume them through `signalfd` and reap exited children.
- Integrate sd-bus fd, events and timeout, PipeWire fd with `iterate(0)`, and inotify.
- Integrate a GLib `GMainContext` only if the WirePlumber library is adopted. Keep real-time audio callbacks free of blocking and ordinary logging.
- Keep lifecycle and critical control work on the loop: output hotplug, surface configure, shutdown, lock and session events never enter the worker queue.
- Create the worker pool lazily, with no threads before the first job. Lite 2, Balanced 3 and Ultra 4 are caps, not pre-spawned threads.
- Bound the queue at 256 jobs, of which 32 are reserved for interactive work (icons for an open view, an output's wallpaper). Background work covers thumbnails and prefetch. Coalesce replaceable work by key.
- Each job declares its peak byte cost and reserves it from the aggregate memory ledger before admission. A refused reservation returns a typed `OverBudget` error (`JGT-RES-002`). Background work is dropped or deferred; interactive work waits and is never silently lost.
- Reserve one completion slot per admitted job at admission, so the completion queue cannot overflow.
- Bound each source's dispatch per loop iteration so one source cannot starve the others.
- Use cancellation tokens and generation checks before applying asynchronous results.
- On worker shutdown, cancel outstanding delivery and wait up to 100 ms for cooperative calls. A native call that remains blocked may run until it returns or the process exits, retaining its memory reservation. Its work must own its inputs and it cannot post results or access the event loop after shutdown. Raster decoding checks for cancellation between chunks or rows. The current SVG path checks before and after the synchronous backend call.

## Alternatives considered

- `poll()` is simpler for small descriptor sets. `epoll` fits the Linux target and its dynamic registrations.
- GLib or libuv as the primary loop adds another lifecycle contract. Direct integration keeps Wayland read ownership explicit.
- A thread per service increases scheduling and synchronisation costs and conflicts with the runtime specification.

## Tradeoffs

A single loop simplifies state ownership. Fair servicing of each ready source requires measured dispatch limits.

## Consequences

- **Positive.** File descriptors, deadlines and worker completions share one scheduling path.
- **Negative.** A blocking callback stalls UI and service progress together.

## Verification

- Phase 1 gate. Exercise flush backpressure, interrupted waits, stale completions and queue saturation, including saturation during output hotplug and shutdown. Assert p99 event-to-dispatch latency and ledger peaks stay within bounds.
- Phase 1 gate. Measure dispatch latency during worker load and idle wakeups after sources quiesce.
- Phase 4 gate. Exercise real service integrations and suspend/resume. Verify overdue timers avoid retry bursts.

## Review (v2, 2026-12-04)

The red-team review found that a full queue left critical work with no defined admission path. Verdict: ACCEPTED. Critical work stays on the loop; admission classes, reserved completion slots, byte reservations and the lazy pool were added. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5–6, 9. `source-02.md` §§7, 9. `source-00.md` §§16, 24.
