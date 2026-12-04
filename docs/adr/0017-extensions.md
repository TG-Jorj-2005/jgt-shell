# ADR-0017 Extensions

**Status** Proposed  
**Date** 2026-12-04

## Context

Noctalia supports trusted Luau plugins with a 128 MiB allocator cap. Its audit distinguishes VM limits from restrictions on host bindings.
The JGT specification stages extensions and requires explicit trust boundaries.  
Evidence: `peer-codex-noctalia-analysis.md`, `DECISIONS.md` §2.

## Decision

- Stage 1 supports declarative themes, layouts, built-in widget configuration and launcher actions with explicit argv.
- Validate each registration's schema, identity, required capabilities and dependencies. Treat action declarations as user-authorised executable configuration.
- Use lifecycle hooks to own subscriptions and resources. Deactivation cancels work and detaches subscribers.
- Stage 2 runs opted-in providers in separate processes with bounded, versioned IPC, cancellation and deadlines.
- Take the launch argv only from trusted user config: a manifest declares, the user approves.
- Claim each restriction only when a fixture test against the denied resource verifies it:
  - bubblewrap: `--unshare-all` (network only if approved), `--die-with-parent`, `--new-session`, read-only system binds, a private `/tmp`, no inherited fds except the IPC socketpair;
  - Landlock path rules where available, and a seccomp deny-list;
  - `systemd-run --user --scope` with `MemoryMax`, `CPUQuota` and `TasksMax`.
- If a control is unavailable, keep the provider disabled unless the user explicitly allows it unsandboxed, mark it so in the UI, and report `JGT-EXT-002`.
- Stage 2 waits until built-in parity is stable.
- Keep launcher results bounded and route sensitive actions through the shell's confirmation policy.
- Stage 3 executable extension support requires a demonstrated need and a separate decision.
- OPEN. Define provider capabilities, version negotiation and platform fallback behaviour before Stage 2 is enabled.

## Alternatives considered

- In-process native plugins give direct access and lower call overhead but expose shell memory and require ABI stability.
- A scripting VM offers flexible extensions but adds runtime footprint and a host binding security boundary ahead of demonstrated demand.

## Tradeoffs

Declarative extensions limit flexibility and simplify validation. External providers incur IPC and orchestration costs only when enabled.

## Consequences

- **Positive.** Built-in widgets and data packs do not require a plugin runtime.
- **Negative.** Provider trust and enforceable restrictions become separate deployment concerns at Stage 2.

## Verification

- Phase 7 gate. Exercise validated manifests, activation, deactivation, subscription cleanup and bounded requests.
- For any Stage 2 pilot, inject timeouts, excess output and termination in isolation and verify shell responsiveness and recovery.
- Phase 9 gate. Verify effective cgroup bounds and each claimed filesystem, process or network restriction before advertising isolation.
- Confirm systems missing the selected controls expose the provider's actual trust level.

## Review (v2, 2026-12-04)

The red-team review noted that the presence of bubblewrap, Landlock or seccomp proves no specific restriction. Verdict: ACCEPTED. Concrete, tested controls were added, and the argv comes from trusted config. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§6–8, 10. `source-02.md` §10. `source-00.md` §§11–12, 17, 24.
