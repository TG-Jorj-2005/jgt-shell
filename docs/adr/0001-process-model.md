# ADR-0001 Process model

**Status** Proposed  
**Date** 2026-12-04

## Context

The spec calls for a modular monolith and diagnostics that remain available after graphics failure.
The measured QML tree includes `qs` and `nmcli monitor`, with 145.6 MiB combined PSS. This is an uncontrolled reference sample.  
Evidence: `qml-shell-baseline-60s.txt`, `DECISIONS.md` §1.

The QML audit records an external locker fallback and shell-specific IPC behind `qs`. Both illustrate lifecycle dependencies that matter during migration.  
Evidence: `peer-codex-qml-audit.md`.

## Decision

- Run Core, Engine, Platform, Services, Desktop, Diagnostics and the extension registries in one `jgt-shell` process.
- Put composition and lifecycle ownership in the shell executable. Keep the module target graph acyclic.
- Engine consumes platform and rendering interfaces. Desktop consumes typed service models and dispatches explicit actions.
- Use direct request interfaces and typed subscriptions. A global event bus would obscure dependency direction.
- Build `jgtctl` separately without linking Engine or EGL. Keep offline checks callable without a shell connection.
- Run a timed `jgt-gpu-probe` child for Doctor graphics checks. Classify timeout, exit and invalid probe output.
- Run `jgt-studio` on demand with Engine. Preview over IPC with an expiry and automatic rollback.
- Keep the existing locking provider during migration. A future `jgt-lock` is a separate, independently approved process.

## Alternatives considered

- Service processes per subsystem would isolate faults but multiply resident state, IPC and supervision paths.
- A single shell and CLI executable would simplify packaging but couple an offline control path to the graphics dependency graph.

## Tradeoffs

Shared state can pass through typed interfaces at low overhead. In-process faults can take down the shell.

## Consequences

- **Positive.** Shutdown, subscription ownership and resource accounting have one composition root.
- **Negative.** Studio and probes add executable packaging, version compatibility and lifecycle tests.

## Verification

- Phase 1 gate. Inspect the target graph and CLI linkage. Start, render and exit the minimal shell in isolation.
- Phase 1 gate. Exercise offline Doctor with the shell stopped and inject probe failure. Doctor must return a diagnostic.
- Phase 6 gate. Kill Studio or expire a preview and verify restoration of the previous committed state.
- Phase 9 gate. Validate and obtain explicit approval before deploying any native locker.

## Related requirements

`source-03.md` §§6, 10. `source-01.md` §5. `source-00.md` §§13, 17, 24.
