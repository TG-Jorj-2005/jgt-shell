# ADR-0009 Compositor adapter

**Status** Proposed  
**Date** 2026-12-04

## Context

The observed Niri 26.04 initial EventStream burst includes window, workspace and other state but omits outputs.
The QML reference uses the persistent stream and separate `niri msg` requests. Noctalia uses blocking request sockets with a 500 ms timeout.  
Evidence: `DECISIONS.md` §1, `niri-outputs.json`, `peer-codex-qml-audit.md`, `peer-codex-noctalia-analysis.md`.

## Decision

- Define a narrow `CompositorAdapter` with capabilities, immutable snapshots, typed subscriptions and actions returning `Result<T, Error>`.
- Implement the Niri JSON protocol independently. Check `Version` and report unknown versions or drift through `JGT-NIRI-003`.
- Use a persistent EventStream. Each connection builds a staging snapshot with generation N+1 and publishes it atomically once `WorkspacesChanged`, `WindowsChanged` and `KeyboardLayoutsChanged` have arrived. If they have not all arrived within 2 s, it publishes what it has, with per-domain `stale` flags and `JGT-NIRI-005` (health Degraded). Models never expose a half-applied burst; the stream has no end-of-snapshot marker.
- On disconnect, mark the affected models Unavailable and invalidate pending stream-generation work.
- Use short-lived non-blocking request connections, with one second across connect, write and reply, and a 4 MiB reply cap.
- Buffer fragmented input and complete event lines up to 1 MiB. Ignore unknown fields and events with once-only DEBUG reporting using bounded bookkeeping.
- Use exponential reconnect from 0.5 to 30 seconds with ±20% jitter. Report Recovering, then Degraded after five consecutive failures.
- Bound the timer retries (source-00 §14: "Never retry indefinitely"). After 10 minutes without success (about 25 attempts) they stop and health stays Degraded with `JGT-NIRI-001`. A new bounded schedule starts only on an event: the `$NIRI_SOCKET` path reappearing (inotify on its directory), a Wayland output change, or `jgtctl reload`.
- Cancel reconnects when the adapter is disabled or shutting down.
- Treat Wayland outputs as authoritative. The event stream carries no outputs, so request Niri `Outputs` at connect and on every Wayland output change, and discard replies for stale topology generations.
- Map the bar with layer-shell keyboard interactivity set to `None`. In Niri 26.04, mapping a bar with `OnDemand` transfers keyboard focus from the active window to the bar. The explicit `bar.focus` action temporarily commits `Exclusive` on the selected bar.
- Verify the required snapshot set and the 2 s deadline against each supported Niri version.

## Alternatives considered

- Blocking UI-thread requests simplify socket handling but can stall frames for the full I/O timeout.
- Invoking `niri msg` preserves the old command path but adds subprocess churn and complicates deadline and output ownership.
- Linking `niri-ipc` would reuse upstream definitions but introduces GPL-3.0-or-later code into the proposed dependency model.

## Tradeoffs

Non-blocking sockets keep rendering responsive. The adapter carries a versioned wire contract and reconnect state machine.

## Consequences

- **Positive.** Consumers share typed compositor state and receive explicit stale-state invalidation.
- **Negative.** Niri schema changes require maintained fixtures and real-compositor validation.

## Verification

- Phase 4 gate. Port fake-server cases (from the QML suite's `tests/fake-niri-server.py`) for fragmented lines, reordered and missing snapshot events, resync, reconnect storms, disconnect, malformed data and rejected actions.
- Measure dispatch responsiveness and reconnect timing with a delayed peer. Check stale generations and output removal.
- Tier 2 ([ADR-0019](0019-build-and-test.md)): run a contract suite against an isolated real Niri (nested or in a VM) and verify the actual burst, Version handling, actions and output reconciliation.

## Review (v2, 2026-12-04)

The red-team review raised two points. First, the initial burst had no completion barrier. Verdict: ACCEPTED (snapshot barrier, deadline, independent outputs). Second, it proposed bounding the reconnect attempts. v2 rejected this because one attempt every 30 s costs nothing measurable. v2.1 changes the verdict to PARTIAL: source-00 §14 says "Never retry indefinitely", so timer retries stop after 10 minutes and later attempts are re-armed by events, which avoids a manual recovery in the common case. Source: `DECISIONS.md` §7 (v2.1).

## Related requirements

`source-03.md` §6. `source-02.md` §§7–8. `source-00.md` §§17, 20, 24.
