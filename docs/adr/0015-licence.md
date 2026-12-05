# ADR-0015 Licence

**Status** Accepted: MIT, approved by the user on 2026-12-04 (OPEN-2; recorded in `docs/reports/evidence/task-02/ORCHESTRATION.md`)  
**Date** 2026-12-04

## Context

The QML reference has no licence file according to the brief. Noctalia's code licence is MIT, with separate third-party and asset terms to review.
The brief records `niri-ipc` as GPL-3.0-or-later and libqalculate as GPL-2.0-or-later.  
Evidence: `DECISIONS.md` §1, `peer-codex-noctalia-analysis.md`, `noctalia-16e4fbe.tar.gz.sha256`.

## Decision

- Propose MIT for original JGT Shell code. Obtain an explicit user decision before treating MIT as approved or shipping under it.
- Dynamically link LGPL dependencies and retain their applicable notices and distribution obligations.
- Keep libqalculate out of the shell linkage. Offer `qalc` only as an optional out-of-process provider alongside bounded built-in arithmetic.
- Implement the Niri wire adapter independently and exclude `niri-ipc` code from the project.
- Treat Noctalia as an architectural reference. For any explicitly approved adaptation, verify redistribution rights and record file provenance, exact revision and notices in `THIRD_PARTY_NOTICES`.
- Verify theme, font, icon and asset rights individually. Keep unverified material out of distributable artifacts.
- OPEN. The user must approve a project licence. Exact third-party package and asset obligations depend on the selected versions and distribution method.

## Alternatives considered

- Apache-2.0 adds explicit patent terms and termination provisions with a more detailed notice regime. The brief proposes the simpler MIT terms.
- GPL-based release would impose reciprocal distribution conditions. The brief favours permissive licensing for independent JGT code and keeps GPL components outside the shell.

## Tradeoffs

MIT offers simple reuse terms. It leaves downstream redistribution without a reciprocal source-sharing requirement.

## Consequences

- **Positive.** Independent implementation keeps protocol integration separate from reuse of upstream code.
- **Negative.** A permissive project licence leaves substantial work to inventory and satisfy dependency and asset terms.

## Verification

- Phase 0 gate. Review the licence choice with the user and retain the recorded decision.
- Phase 1 gate. Review direct dependencies and provenance before establishing the release licence file.
- Phase 6 gate. Review every theme variant, asset and attribution entering the curated set.
- Phase 11 gate. Audit packaged contents, dynamic linkage and notices against upstream terms and the approved project licence.

## Related requirements

`source-03.md` §§2, 5, 8, 11. `source-00.md` §§19, 23–24.
