# ADR-0012 Recovery and supervision

**Status** Proposed  
**Date** 2026-12-04

## Context

The reference session uses systemd user services. The QML lock fallback is external and has a distinct lifecycle.
The specification calls for bounded recovery and for diagnostics independent of GPU status.  
Evidence: `environment-snapshot.txt`, `peer-codex-qml-audit.md`, `DECISIONS.md` §2.

## Decision

- Send `READY=1` only after Wayland globals are bound, the bar and wallpaper surfaces have committed their first frame, and the IPC socket listens.
- A startup failure is an abnormal exit before READY or within 30 s after it. Keep the counter in `$XDG_STATE_HOME/jgt-shell/startup.json` (atomic write). Reset it after 120 s of healthy running.
- After one startup failure, start with validated last-known-good config and theme where available and built-in defaults for missing backups. After two consecutive startup failures, enter and log Safe Mode. Escalated Safe Mode persists across clean exits until the user clears it; a failure in it records a recovery note and latches exit status 78 until the user clears it. An explicit `--safe-mode` start applies to that start only: a clean exit returns to normal mode, and a failure counts as an ordinary startup failure, so a diagnostic run from a TTY cannot latch a refusal.
- Recovery works from a terminal or TTY without systemd: `jgtctl doctor`, `jgtctl recovery restore --last-known-good` (the source-00 §13 name), `jgtctl recovery safe-mode --clear`.
- Use startup and orderly-shutdown state to classify abnormal exits, including cases with no crash-handler marker.
- Safe Mode loads the built-in default configuration and theme, the Lite profile and a solid-colour wallpaper, with no extensions and no optional providers (tray watcher, notification server, visualizer).
- Expose `--safe-mode`, `--no-extensions` and `--no-effects`.
- Ship an optional systemd user unit ordered after and part of `graphical-session.target`.
- Set `Restart=on-failure`, `RestartSec=2`, `StartLimitBurst=3` and `StartLimitIntervalSec=60`: source-00 §15's initial policy; the first start counts, so start, one restart and the Safe Mode start fit. A fourth start is blocked until `systemctl --user reset-failed`. Phase 8 fault test: a crash more than 30 s after READY followed by two startup failures within 60 s. If systemd's limit then blocks the Safe Mode start, raise the limit (for example 5 in 120 s) with that evidence. JGT's own counter, not systemd, decides on Safe Mode. The QML shell is never replaced automatically.
- Enable `WatchdogSec=30` where configured. Create its heartbeat only with a valid `WATCHDOG_USEC` for this process and notify from the healthy main loop.
- On SIGSEGV, SIGBUS, SIGILL, SIGFPE or SIGABRT, write an async-signal-safe marker and re-raise. ASan and TSan builds leave fatal-signal handling to the sanitizer. Use systemd-coredump where configured.
- Attempt one context recreation after GPU loss. If recovery fails or the context fails again, exit with `JGT-GPU-003` in diagnostics.
- When the state directory is unavailable or read-only, run without automatic startup escalation and honor an explicit `--safe-mode`. Supervisor health is Degraded with cause Dependency. Log `JGT-SUP-007` once per process.

### Runtime recovery

| Strategy | Trigger | Attempts and backoff | Terminal state | Diagnostic |
|---|---|---|---|---|
| PipeWire reconnect | Monitor exit, timeout or invalid stream | Six in five minutes. Wait 1, 2, 4, 8, 16 and 16 seconds. One explicit status refresh can re-arm after a one-minute cooldown. | Ready after a valid snapshot. Degraded when exhausted. | JGT-AUDIO-001, JGT-AUDIO-003, JGT-AUDIO-004, JGT-RECOVERY-001, JGT-RECOVERY-002 |
| Niri resync | IPC loss or failed resynchronization | Ten-minute campaign with jittered exponential backoff from 500 ms to 30 s. Make one final attempt after a one-minute pause. Socket appearance, an output change or explicit reconnect can start a fresh campaign. | Ready after the new generation and output metadata. Degraded at exhaustion. | JGT-NIRI-001, JGT-NIRI-005, JGT-RECOVERY-001 |
| Wallpaper fallback | Corrupt or oversized image | One solid-colour commit. Reject the failed candidate for the current wallpaper configuration. | Degraded with the fallback result. | JGT-IMG-001, JGT-IMG-002 |
| Memory shedding | PSI trigger or low MemAvailable | Shed once per critical episode. Restore after 120 seconds of low PSI or MemAvailable above 15%. | Degraded while shedding. Ready after restoration. | JGT-MEM-001, JGT-MEM-002, JGT-MEM-003 |
| Provider isolation | Failed, timed-out or throwing launcher query | Three failures in a rolling 60-second window. | Disable the affected provider for the session. | JGT-EXT-001 |
| GPU recreation | Context loss or failed frame presentation | One recreation. Success requires a presented frame. | Ready or Degraded after presentation. Controlled exit after failure or recurrence. | JGT-GPU-003, JGT-GPU-007, JGT-RECOVERY-001 |
| Suspected corruption | Allocator detects heap corruption, or an internal ledger, worker-result or wallpaper-buffer invariant fails | Abort immediately with SIGABRT. The fatal handler writes the marker. | Process exits. Supervision classifies the marker at the next startup. | JGT-SUP-005 |

Live recovery outcomes appear in the status `health` map and are written to `jgt.recovery.v1` by the supervision worker during runtime. Doctor shows the persisted outcomes under `recovery.recent`. The existing startup workflow handles invalid configuration, invalid theme and repeated startup failures. It preserves rejected input, selects validated settings or appearance, and escalates through Recovery and Safe Mode.

## Alternatives considered

- Continuing after a fatal signal risks running with corrupted process state.
- Supervisor-only restart cannot choose validated Safe Mode settings and can repeat a broken startup configuration.
- Unbounded graphics retries tie up the desktop and can conceal a persistent driver fault.

## Tradeoffs

One context recovery can avoid a full shell restart. Conservatively abandoning a second failure sacrifices availability to bound damage.

## Consequences

- **Positive.** Repeated startup faults have an observable recovery path with independent CLI access.
- **Negative.** Restart budgets can leave the shell stopped after repeated faults. Diagnostics must identify the exhausted budget.

## Verification

- Phase 1 gate. Exercise clean shutdown and bounded GPU initialisation failure.
- Phase 8 gate. Inject failures at startup, after READY and in Safe Mode. Verify each transition, the supervisor limit, and the TTY recovery path in a VM.
- Test watchdog disabled, healthy and stalled cases, plus simulated context reset and failure. Verify locking remains independent in an isolated session.

## Review (v2, 2026-12-04)

The red-team review found three gaps: no startup-success criterion, a Safe Mode attempt that could hit the start limit, and no manual path out. Verdict: ACCEPTED in v2 (readiness, escalation, start limit 5 in 120 s, TTY recovery). v2.1 changes it to PARTIAL: the start limit returns to source-00 §15's initial 3 failures in 60 s, and the late-crash case that motivated 5 in 120 s becomes a Phase 8 test. Source: `DECISIONS.md` §7 (v2.1).

## Related requirements

`source-03.md` §10. `source-00.md` §§14, 17, 20, 24.
