# ADR-0002 Toolchain

**Status** Proposed  
**Date** 2026-12-04

## Context

Fedora 45 has GCC 16.2.1, Clang 23.1.6, CMake 4.3.0 and Ninja 1.13.2.
The development CPU supports x86-64-v3. The platform requirements describe broader Linux hardware.  
Evidence: `environment-snapshot.txt`, `DECISIONS.md` §1.

Noctalia demonstrates another C++23 build using Meson. Its build choices reflect its own dependency and test layout.  
Evidence: `peer-codex-noctalia-analysis.md`, build and dependency analysis.

## Decision

- Set C++23 on production targets. Use headers and translation units without C++ modules.
- Use CMake 3.28 or newer and Ninja, sharing supported build settings through presets.
- Start with provisional minima GCC 14 and Clang 18.
- Validate the compiler and standard library together, including the C++23 facilities used by project code.
- Build public x86-64 release artifacts for baseline x86-64. Omit `-march=native`.
- Keep x86 intrinsics out of portable paths. A future v3 variant requires its own benchmark and release label.
- Document the actual compiler, standard library and ISA minima once the matrix has passed.
- OPEN. ARM64 is a design constraint until a toolchain and runtime row produce evidence.

## Alternatives considered

- Meson is viable and used by Noctalia. CMake presets and CTest align with the requested build and test workflow.
- C++20 may widen compiler availability. C++23 is the specified baseline and the project can constrain feature use to tested toolchains.
- A v3-only release would exploit the reference CPU's ISA and exclude machines that otherwise satisfy runtime requirements.

## Tradeoffs

Two compiler families expose portability issues early. Minimum-version coverage requires additional CI environments.

## Consequences

- **Positive.** Release artifacts have a documented ISA contract independent of the build host.
- **Negative.** Baseline builds may give up vendor-specific optimisations and newer standard-library conveniences.

## Verification

- Phase 1 gate. Configure, build and run CTest with both compiler families, including provisional minimum rows.
- Record compiler and standard-library versions in CI. Treat failures as evidence for revising a floor or avoiding a feature.
- Phase 10 gate. Inspect baseline code-generation settings and run the release build on a baseline-capable environment.
- Phase 10 gate. Report Fedora and Arch results with their actual dependencies and distinguish native hardware from emulation.

## Related requirements

`source-03.md` §§4–5. `source-01.md` §§3–4. `source-00.md` §§19–20, 24.
