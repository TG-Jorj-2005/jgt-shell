# ADR-0019 Build and test

**Status** Proposed  
**Date** 2026-12-04

## Context

Fedora's `catch-devel` is Catch2 v3 and `catch2-devel` is v2. Clang and compiler-rt are present and GCC sanitizer runtimes are missing from the capture.
The EGL probe verified llvmpipe. Archived QML tests record 207 regression passes and 24 separate PipeWire passes.  
Evidence: `fedora45-dev-packages.txt`, `environment-snapshot.txt`, `egl-gles-probe.txt`, `peer-codex-qml-audit.md`.

## Decision

- Provide CMake presets `debug`, `release`, `relwithdebinfo`, `asan-ubsan`, `tsan`, `coverage` and `benchmark`.
- Require Catch2 v3 (Fedora package `catch-devel`, not `catch2-devel`) with CTest labels `unit`, `integration`, `gpu`, `slow`, `fuzz` and `niri-real`.
- Use Clang/compiler-rt for the initial sanitizer matrix. Run leak checks where supported and run TSan separately.
- Start integration tests in temporary XDG directories with a private D-Bus session, private PipeWire and headless Sway.
- OPEN. Sway 1.12 is the proposed integration compositor and requires availability validation in the isolated test environment.
- Tier 1, on every change: headless Sway, the fake niri server, a private D-Bus and PipeWire, and llvmpipe.
- Tier 2, a release gate with a manual trigger: a real niri in an isolated nested instance (niri has no headless mode; nested, it runs as a window without `--session`) or in a VM. It covers layer-shell exclusive zones, focus restoration, mixed-scale outputs (VM), action replies and reconnect. Sway cannot establish niri behaviour, so releases require Tier 2.
- Use pinned fonts and llvmpipe for tolerance-based visual goldens. Record the renderer and capture diff artifacts for significant failures.
- Use Clang libFuzzer for Niri JSON, IPC frames, config/theme, desktop entries, notification markup, image headers and SVG.
- Keep normal builds offline with available dependencies and verified vendored sources. Document dependency versions and `SOURCE_DATE_EPOCH` use.

## Alternatives considered

- Running tests against the active desktop offers immediate coverage but risks touching the user's socket, services and data.
- Real GPU or Niri-only automated checks add valuable coverage but limit routine CI portability and deterministic visual baselines.
- Catch2 v2 is available on Fedora under a confusingly similar name and fails the selected v3 framework contract.

## Tradeoffs

Isolated fixtures make regressions reproducible. Hardware and compositor-specific paths still require their own evidence.

## Consequences

- **Positive.** Most regressions can be reproduced without affecting the active desktop.
- **Negative.** Golden maintenance, nested service fixtures and multiple sanitizer jobs increase CI cost.

## Verification

- Phase 1 gate. Run both compiler builds, core CTest, an available Clang sanitizer job and an isolated minimal graphics smoke test.
- Phases 2–7 gates. Add the relevant visual, parser, service and QML parity checks as each component lands.
- Phase 9 gate. Run sanitizers, fuzz corpus regressions and fault injection. Phase 10 verifies hardware separately.
- Phase 11 gate. Build offline from declared inputs and validate Fedora and Arch packaging and rollback.

## Review (v2, 2026-12-04)

The red-team review noted that Sway cannot establish niri layer-shell and output behaviour. Verdict: ACCEPTED. A real-niri Tier 2 is now a release gate. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5, 10, 12. `source-00.md` §§19–20, 24.
