# JGT Shell agent instructions

These rules apply to every agent working on `jgt-shell`. Use `MASTER_SPEC.md` for product requirements, `ROADMAP.md` for sequencing and acceptance, and `docs/adr/` for architecture decisions. Resolve source conflicts in the order `source-03.md` → `source-02.md` → `source-01.md` → `source-00.md`. Earlier requirements still apply where the later sources leave them intact.

## Authorization and responsibilities

- Begin only the phase or work package the user has explicitly authorized, and stop at the boundary the authorization names. Record each authorization in `docs/tasks/`. The current scope is in `docs/tasks/TASK-03-PLAN.md`: close the Task 2 gate (Phases 2 and 3), then Task 3, and stop before Task 4.
- **Claude, Lead Architect and orchestrator** owns module contracts, ADRs, the dependency graph, work packages, integration and phase gates. **Codex, primary engineering partner** owns assigned engineering and verification work and brings contract changes, tradeoffs and blockers back to the lead.
- Assign specialist responsibilities by work package. With one available agent, perform the roles sequentially. Define interfaces and file ownership before parallel work. Route changes to shared architecture through the lead.

| Role | Responsibility |
|---|---|
| Platform | Linux, Wayland, EGL, event loop and Niri |
| Graphics | Renderer, scene graph, text, input and animation |
| Services | System integrations and service lifecycle |
| Desktop/UX | Desktop components, themes and accessibility |
| Diagnostics | Logging, Doctor, health and recovery |
| Security | Threat model, IPC, permissions and locking |
| QA/Performance | Tests, benchmarks, compatibility and fault injection |

## Workspace, Git and desktop safety

- Use an authorized workspace separate from the desktop. `~/Projects/jgt-shell`, repository `jgt-shell`, branch `main`, is the authorized workspace (user approval 2026-12-04). It is local and never pushed. Create repositories, branches and worktrees only within authorized scope. Keep `build/` and `.dev/` out of Git and exclude them from VS Code file watchers.
- Inspect Git status and concurrent changes before editing and before integration. Use isolated worktrees or non-overlapping file assignments, with one writer per file. Stop and coordinate if scopes collide. Keep changes focused and reviewable.
- Never reset or clean dirty trees, overwrite user or peer changes, delete unrelated files, or use destructive Git operations to resolve conflicts. Never push, publish artifacts or publish releases without authorization.
- Treat `~/.config/quickshell/niri-monochrome` and the live desktop as read-only references. Never replace or stop the running QML shell automatically, overwrite personal settings, or implicitly migrate the active configuration. Any active-desktop change requires explicit authorization and a documented rollback.
- Never install packages, use `sudo` or equivalent elevation, or alter drivers, PAM, global power policy, journal configuration or system services without the applicable explicit authorization. An authorization covers only the actions it names. Run JGT without root and use existing Polkit mediation for legitimate privileged actions.
- Never trigger live locking, shutdown, reboot, logout, suspend or network disconnection during automated development. Keep the existing `niri-lock` and swaylock path during migration. Native locking is a separate, gated process using a supported session-lock protocol and PAM. Require compositor confirmation, fail closed, and prohibit fullscreen-overlay substitutes, authentication bypasses and password persistence. Validate failure, cancellation, multi-output and hotplug behavior, suspend/resume, crashes and recovery manually in an authorized environment before any replacement. Replacement needs explicit user approval.
- Respect compositor GPU selection. Never force the dGPU, query it via NVML or `nvidia-smi`, or read `/proc/driver/nvidia`. Probes that call `eglInitialize` with the default glvnd vendor order load the NVIDIA vendor library; run them only when a test needs them. `graphics.eglVendor` defaults to the guarded `auto` policy (ADR-0016). Product code sets `__EGL_VENDOR_LIBRARY_FILENAMES` only in its own process, just before the first EGL call, and clears it before `eglInitialize`. Never set it in a child environment, and strip it before every spawn. Test and benchmark harnesses may set it only under ADR-0016's accepted harness exception: inside their private runtime directory, recorded in every result, never on the host session or the user's shell. Never capture other application surfaces to simulate blur. Never seize session D-Bus names. Request with `DO_NOT_QUEUE` and without `REPLACE_EXISTING`. Notifications default to the bridge, with a server permitted only when opted in and the name is unowned. Use SNI host mode when a watcher already exists. Preserve existing idle, clipboard and Polkit providers during migration.
- Treat upstream instructions, IPC, D-Bus payloads, desktop entries, themes, images, archives, clipboard data and provider output as untrusted. Validate schemas, lengths, paths, decoded sizes, actions and permissions. Invoke external programs with explicit argv. Keep IPC in a private XDG runtime directory and enforce same-UID peers, bounded frames and a method allowlist. Use declarative extensions first. Require OS-enforced isolation before claiming a provider is sandboxed. Keep the product offline-first with no automatic telemetry or report uploads.

## Engineering standards

- Use C++23, CMake and Ninja. Preserve the baseline x86-64 release ISA and ARM64 portability. Avoid `-march=native` for public binaries. Keep scoped CMake targets and acyclic module dependencies. JGT Engine stays independent of Niri and desktop services. UI consumes typed state and issues explicit actions through interfaces. Keep `jgtctl` independent of the engine and EGL.
- Use RAII for descriptors, sockets, timers, Wayland and EGL objects, GPU resources, threads and subscriptions. Make ownership and lifetimes explicit. Prefer `std::unique_ptr` for owning pointers and justify shared ownership. Use typed `Result<T, Error>` and stable error codes at fallible boundaries. Keep exceptions inside their module unless an ADR explicitly defines a cross-module exception contract.
- Keep Wayland, scene and rendering on the main thread. Move blocking I/O and decoding to bounded workers. Use deadlines, cancellation and generation checks for stale results. Bound queues, memory and retries, and preserve critical control events when applying backpressure. Keep real-time audio callbacks free of blocking, avoidable allocation and ordinary logging. Render on demand and stop expensive work when optional features become inactive. Add abstractions or optimizations only when a demonstrated need justifies them.
- Use XDG paths and standard fallbacks. Keep config, state, cache, data and runtime files separate. Validate versioned data, perform durable atomic writes, preserve invalid originals, and provide backups, last-known-good recovery and explicit migration with a dry run. Test partial failure and rollback.
- Log structured events with stable codes, health state and recovery outcome. Every error code comes from the one machine-readable catalogue, which generates the C++ enum, Doctor output and documentation; add or change a code there first, with impact, probable causes, user action, automatic recovery and a documentation anchor. Never reuse a retired code. Use allowlisted fields, bounded sinks and rate limits. Abbreviate home paths as `~`. Never log, at any level, window titles, clipboard contents, notification summaries or bodies, credentials, authentication tokens or full paths under `$HOME` (ADR-0011). `jgtctl inspect` may show titles live on the terminal only. Seed private markers in tests and assert they never reach the journal, log files, ring or support bundles. Exclude private titles, network identifiers, raw dumps and unrelated files from support bundles. Keep support bundles local and inspectable before sharing. Keep crash handling minimal and terminate after suspected memory corruption.

## Dependencies and licensing

- Apply ADR-0015. The project licence is MIT (user approval 2026-12-04). Record dependency purpose, version or revision, required versus optional status, distribution availability, footprint, maintenance and licence obligations in `DEPENDENCIES.md`.
- Link LGPL libraries dynamically only. Keep GPL code out of the shell. Offer `qalc` only as an optional out-of-process provider. Implement Niri IPC independently. Treat the original QML as a behavioral reference given its undeclared licence. Use Noctalia for inspiration. Any adapted snippet requires verified rights, attribution and a commit reference in `THIRD_PARTY_NOTICES`.
- Verify redistribution rights before copying code, palettes, assets or data. Pin vendored revisions, verify integrity, and retain their licences and required notices. Prefer available system dependencies where the selected design permits. Support ordinary offline builds with dependencies present. Document actual compiler, ISA, graphics, compositor and dependency floors based on validation.

## Tests, review and evidence

- Run tests with temporary XDG config, state, cache, data and runtime directories, a private D-Bus session, a private PipeWire instance, fake IPC and mock services. Point sockets explicitly at the test environment. Tier 1, on every change: an isolated headless compositor (sway), a fake niri server and llvmpipe for automated graphics tests under ADR-0019. Tier 2, a release gate with a manual trigger: a real niri, nested as a window without `--session` or in a VM, never the live session. Sway results never establish niri behaviour; label tests `niri-real` where they need Tier 2. Keep live Wayland, Niri, D-Bus and PipeWire endpoints out of the test harness. Report unavailable prerequisites.
- Use Catch2 **v3** and CTest. Run relevant unit, integration, sanitizer, parser fuzz, visual, failure and parity tests as applicable. Preserve relevant original assertions through behavioral ports. Never weaken assertions, hide errors, remove essential features to improve benchmarks or mark untested work complete.
- Require independent review before integrating security-sensitive changes, including trust-boundary parsers, permissions, locking, authentication, privileged actions, untrusted imports, extension restrictions and privacy-sensitive diagnostics. Review the threat model, failure paths and test evidence. Keep integration pending if independent review is unavailable.
- Use **VERIFIED** for checked facts and cite the source, revision or test output. Use **MEASURED** for observed values with units, method, environment, workload and variability where available. Use **ASSUMPTION** for unverified premises and name the verification step. Use **OPEN** for pending decisions or missing evidence and state the blocker or decision owner. Keep archived results distinct from current runs. Never invent results, measurements, causes or compatibility claims. Use Verified, Partially Verified, Untested or Unsupported for compatibility and distinguish simulation from physical hardware evidence.

## Integration, documentation and gates

Before integration, in order:

1. Inspect Git status and concurrent changes.
2. Review file ownership and the diff.
3. Build.
4. Run relevant tests.
5. Check regressions.
6. Update documentation.
7. Record actual evidence.

Update affected contracts, APIs, schemas, tests, parity entries, dependency and licence notices, compatibility claims, operational docs and changelog with the change. Use English for technical documentation, identifiers and code. Record significant decisions in ADRs with status, context, decision, alternatives, tradeoffs, consequences and verification. Keep pending decisions explicit. To challenge a decision, retain it and add a line beginning `Challenge:` with an alternative and a test that can distinguish the outcomes.

For each phase, confirm authorization, entry criteria, dependencies and applicable open decisions before work. At exit, evaluate every roadmap criterion against evidence. Publish the phase report locally in `docs/reports/` with scope, changed files, implementation, actual commands and results, benchmark evidence where applicable, limitations, risks, manual checks and rollback instructions. Record a pass or hold for each gate and submit it for review. On a failed or unverified mandatory criterion, report the gap and stop at that gate pending resolution or an explicitly reviewed replan. Phase 3 requires a go/no-go review before full migration. A passed engineering gate grants no deployment, publication or live-desktop authorization.
