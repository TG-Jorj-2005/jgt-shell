# ADR-0010 Local IPC

**Status** Proposed  
**Date** 2026-12-04

## Context

The QML shell exposes local operations for key bindings, desktop controls and status through Quickshell IPC.
JGT needs a stable shell control interface and an offline CLI.  
Evidence: `peer-codex-qml-audit.md`, IPC contract. `DECISIONS.md` §§2, 5.

## Decision

- Bind a Unix stream socket at `$XDG_RUNTIME_DIR/jgt-shell/ipc.sock` in a `0700` directory with a `0600` socket.
- Validate runtime directory ownership and the socket lifecycle. Refuse ambiguous paths and preserve a live instance on startup collision.
- Use `SO_PEERCRED` on accepted connections. Require peer UID equal to `getuid()` and record rejected peers as `JGT-SEC-001`.
- Frame UTF-8 JSON with a four-byte little-endian length. Check the cap before buffering the body.
- Cap request payloads at 64 KiB and response payloads at 1 MiB. Reject invalid frames and typed parameters without dispatching actions.
- Use protocol `jgt.ipc.v1` with request `{id, method, params}`. Match responses to request IDs and dispatch only allowlisted methods.
- Preserve action-level authorisation and confirmation. Same-UID identity alone does not authorise every method.
- Keep offline CLI commands local. Bound pending output, concurrent connections and incomplete-frame lifetime.
- Start every connection with `hello {min, max}`. The server answers with the chosen version, or `JGT-IPC-003` (incompatible).
- Limits: ≤ 16 connections, ≤ 8 in-flight requests per connection, a 2 s partial-frame deadline, a 30 s idle timeout, and disconnection when unread output exceeds 1 MiB. Event subscriptions use a 256-event queue with drop-oldest and an `overflow` marker. Doctor queries stay responsive while another client is stalled.
- Classify methods as `query`, `action` or `sensitive` (session, power, lock, config apply, extension enable). One `ActionPolicy` checks UI, IPC and keybinding paths against the same rules: Safe Mode restrictions, confirmation and rate limits.
- For `bar.focus`, enforce a shell-wide token bucket on the monotonic clock with capacity eight and one token refilled every two seconds. A new keyboard session or output switch consumes one token. A request on the active bar returns its output name without consuming a token or resetting the 10-second timer. Real key input can reset that timer. An exhausted bucket returns `JGT-IPC-002` with a short `error.message` and preserves the focus state.
- Errors: `JGT-IPC-001` timeout, `-002` rejected by policy, `-003` incompatible version, `-004` malformed or oversized frame, `-005` connection or in-flight limit. `jgtctl` exits 4 when the shell is not running, 5 on IPC failure and 6 on a policy rejection.
- OPEN. Freeze the response and error schema before exposing the v1 contract.

## Alternatives considered

- `org.jgt.Shell1` on D-Bus offers transport and typed introspection but makes shell control depend on session-bus availability.
- Newline JSON is convenient for manual use but needs delimiter scanning and independent byte accumulation limits.

## Tradeoffs

Length framing permits early rejection and incremental reading. It requires a dedicated client for routine manual requests.

## Consequences

- **Positive.** The protocol has an explicit local peer boundary and a small dispatch surface.
- **Negative.** Same-UID clients retain meaningful session access. Method authorisation, limits and versioning remain ongoing obligations.
- Same-UID clients already have compositor control through niri IPC. The `bar.focus` bounds limit request flooding and indefinite renewal of exclusive focus.

## Verification

- Phase 1 gate. Verify mode, ownership, stale socket handling, offline commands and request/response round trips in temporary XDG directories.
- Test rejected credentials using an isolated UID fixture. Verify rejection occurs before dispatch.
- Unit-test the `bar.focus` bucket with a supplied clock. In the fractional-scale Sway fixture, verify the original idle deadline survives renewal and that alternating outputs reaches the rate limit and can recover after refill.
- Phase 9 gate. Fuzz framing and JSON validation. Verify bounded resource use for truncated input and backpressure.
- Confirm privileged or destructive operations still pass through their documented policy path without performing live session actions.

## Review (v2, 2026-12-04)

The red-team review found that UID and frame caps left aggregate resources and method permissions undefined. Verdict: ACCEPTED. A handshake, resource limits, method classes and one action policy were added. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§6, 10. `source-00.md` §§12–13, 17–18, 20, 24.
