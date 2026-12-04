# ADR-0011 Diagnostics

**Status** Proposed  
**Date** 2026-12-04

## Context

Noctalia has levelled logging and file rotation. JGT additionally requires stable error identifiers, health and offline Doctor.
QML handles data such as notification bodies and focused window titles that require privacy controls.  
Evidence: `peer-codex-noctalia-analysis.md`, `peer-codex-qml-audit.md`, `DECISIONS.md` §5.

## Decision

- Emit `ts_mono`, `ts_wall`, `level`, `module`, `code`, `op`, `msg`, allowlisted `fields`, and `recovery{attempt,result}`.
- Support TRACE, DEBUG, INFO, WARN, ERROR and FATAL with per-module verbosity and token buckets per `(module, code)`.
- Send structured records through `sd_journal_send` with `JGT_MODULE`, `JGT_CODE` and `PRIORITY`.
- Fall back to four files of up to 5 MiB each under `$XDG_STATE_HOME/jgt-shell/logs`. Bound the recent in-memory ring to 512 KiB.
- Use fixed message templates with allowlisted fields (ids, codes, counts, durations, `app_id`). Render home paths with `~`. Redact before sink fan-out.
- Never log window titles, clipboard content, notification summaries or bodies, or credentials, at any level. There is no opt-in. `jgtctl inspect` may show titles live on the terminal only; they never reach logs, the ring or support bundles.
- Publish Starting, Ready, Degraded, Unavailable, Recovering, Disabled or Failed with a reason and recovery result.
- Generate the error enum, the Doctor output and the documentation from one machine-readable catalogue (`DECISIONS.md` v2 §5: 43 codes in 13 areas). Each entry has severity, impact, probable causes with confidence, user action, and automatic recovery with its outcome. The CLI exit contract is 0–6 and 64.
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
