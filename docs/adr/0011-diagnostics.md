# ADR-0011 Diagnostics

**Status** Proposed  
**Date** 2026-12-04

## Context

Noctalia has levelled logging and file rotation. JGT additionally requires stable error identifiers, health and offline Doctor.
QML handles data such as notification bodies and focused window titles that require privacy controls.  
Evidence: `peer-codex-noctalia-analysis.md`, `peer-codex-qml-audit.md`, `DECISIONS.md` §5.

## Decision

- Emit `seq`, `ts_mono`, `ts_wall`, `level`, `module`, `code`, `op`, `msg`, allowlisted `fields`, and `recovery{attempt,result}`. Allocate an optional `op_id` once for a correlated operation.
- Support TRACE, DEBUG, INFO, WARN, ERROR and FATAL with per-module verbosity and token buckets per `(module, code)`.
- Send structured records through `sd_journal_send` with `JGT_MODULE`, `JGT_CODE`, `JGT_OP`, `JGT_SEQ` and `PRIORITY`.
- Report identical admitted records through one first event and a `repeated` summary. The default window is 10 seconds. A write, a main-loop drain, eviction from the bounded tracker, or an explicit flush can close a window. Token buckets keep their independent `suppressed` counts.
- Use only `Logger::noteRealtime` for logging in real-time audio or PipeWire callbacks. The main loop drains fixed atomic counters into ordinary records. Stop callback producers before destroying the logger. Shutdown drains and closes the sinks, and counts subsequent writes as dropped.
- Fall back to four files of up to 5 MiB each under `$XDG_STATE_HOME/jgt-shell/logs`. Bound the recent in-memory ring to 512 KiB.
- Use fixed message templates with allowlisted fields (ids, codes, counts, durations, `app_id`). Render home paths with `~`. Redact before sink fan-out.
- Never log window titles, clipboard content, notification summaries or bodies, or credentials, at any level. There is no opt-in. `jgtctl inspect` may show titles live on the terminal only; they never reach logs, the ring or support bundles. While inspection is enabled, which is a startup-only developer opt-in, any same-UID IPC client may request titles from `inspect.windows`. Such a client can already read them from the niri socket, so the terminal-only rule binds `jgtctl` rather than the IPC boundary (R8 audit, 2026-12-07).
- Publish Starting, Ready, Degraded, Unavailable, Recovering, Disabled or Failed with a reason, recovery result and a cause kind of None, OptionalUnavailable, Dependency or Failure.
- Use one machine-readable catalogue for the generated C++ enum, Doctor and the troubleshooting table. Each v2 entry has a severity, certainty, impact, user action and automatic recovery. Record the actual recovery outcome separately. The CLI exit contract is 0–6 and 64.
- Run Doctor offline and keep reports local, opt-in and redacted. Exclude private title data from support bundles.

## Alternatives considered

- Free-text console logs are convenient during development but provide weak machine-readable recovery and rate-limit contracts.
- Journald-only logging removes file rotation code but loses the required fallback where the journal is unavailable.

## Tradeoffs

Allowlisted structured fields improve privacy and supportability. Every producer must express context through that schema.

## Consequences

- **Positive.** Doctor and support reports can correlate failures and recovery without requiring a live renderer.
- **Negative.** Rate limiting can obscure repeated events unless suppression counts remain visible.

## Challenge

Use an ephemeral local inspector for opt-in title inspection. In Phase 8, send a synthetic title through each diagnostics path and confirm it is absent from logs, rings and bundles while remaining visible in the authorised inspector.

## Verification

- Phase 1 gate. Test severity, schema, rate limits, rotation, ring bounds and offline Doctor output.
- Phase 8 gate. Inject service failures and verify health transitions, stable codes, redaction and recovery reports.
- Privacy test: seed private marker strings into window titles, the clipboard and notifications, then assert zero hits in the journal, log files, ring and support bundle.

## Review (v2, 2026-12-04)

The red-team review found that persistent TRACE window titles violate the log privacy requirement. Verdict: ACCEPTED. Titles are never logged, and the opt-in was removed. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §10. `source-00.md` §§13, 15–17, 24.
