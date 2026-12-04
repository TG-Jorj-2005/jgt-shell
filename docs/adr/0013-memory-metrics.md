# ADR-0013 Memory metrics

**Status** Proposed  
**Date** 2026-12-04

## Context

The spec's budgets are RSS: idle Lite 45, Balanced 60 and Ultra 80 MiB; interactive 80, 100 and 150 MiB (source-03 §9).

Measured floors on the reference machine (MiB, final probe stage):

| Probe | RSS | PSS | Evidence |
|---|---|---|---|
| EGL + GLES3 + FBOs + shader + font stack, default glvnd order | 100.4–100.6 | 32.5 | `memory-floor.txt` |
| The same, glvnd pinned to Mesa | 60.2–60.6 | 20.1 | `glvnd-pinning-floor.txt` |
| GLES pinned to Mesa + shader + Pango text with fallback fonts | 75.3–75.7 | 26.1 | `render-path-floor.txt` |
| CPU raster (cairo/pixman, memfd buffers) + the same Pango text | 29.7–30.0 | 12.1–12.2 | `render-path-floor.txt` |

The QML shell measured 254.1 MiB RSS / 142.5 MiB PSS at 21:45 and 196.3 / 95.9 MiB at 22:34, uncontrolled (`qml-shell-baseline-60s.txt`, `qml-shell-mappings.txt`).
These samples have different functionality and scope.

## Decision

- Keep the spec's RSS budgets as written, and always report them with misses shown. No GLES path meets Lite or Balanced on this machine; Ultra leaves about 4 MiB of headroom only with Mesa pinning.
- Add process and process-tree PSS and USS as **additional** targets. Define USS as `Private_Clean` plus `Private_Dirty`.
- Record raw process RSS and child RSS alongside the per-machine `jgt-bench floor` result. Label any derived deltas and sum of process RSS separately.
- Measure the floor with the same driver, device, GLVND configuration and build type as the feature benchmarks.
- Proposed additional PSS targets reuse the spec's numbers: idle/interactive Lite 45/80, Balanced 60/100 and Ultra 80/150 MiB.
- Propose idle/interactive USS goals in MiB of Lite 30/50, Balanced 40/70 and Ultra 60/110.
- Which metric gates Phase 3 is the user's decision (OPEN-5). Recommendation: gate on PSS and USS, keep RSS visible, and revisit [ADR-0020](0020-cpu-raster-backend.md) if the Lite PSS target is missed.
- Read GPU memory from DRM fdinfo where observable. Report unavailable counters explicitly and keep GPU and CPU metrics separate.

## Alternatives considered

- RSS alone counts shared driver mappings in each process and obscures the private memory cost of features.
- USS alone omits each process's proportional share of common resident pages and understates total system pressure.

## Tradeoffs

PSS and USS show different facets of memory ownership. Sampling them is costlier than reading process RSS.

## Consequences

- **Positive.** The benchmark distinguishes driver cost, shell allocations and auxiliary processes.
- **Negative.** PSS changes with other users of shared mappings. Results require environment and workload context.

## Challenge

Keep the original RSS goals visible beside proposed PSS goals. Use repeated matched workloads on two driver configurations and compare both metrics with the measured native floor before requesting user approval for a revised budget.

## Verification

- Phase 3 gate. Compare equivalent QML-subset and native features, outputs, visual quality, drivers and power state using repeated release runs. The QML shell's PSS varied by about 47 MiB within an hour, so single samples are not evidence.
- Record variation, process-tree membership, GPU counters and resource growth. Advance on demonstrated benefit or explicit tradeoff acceptance.
- Phase 10 gate. Repeat on low-memory and alternate graphics hardware before making wider claims.

## Review (v2, 2026-12-04)

The red-team review warned that reassigning the RSS targets to PSS (v1) silently changed the spec's metric. Verdict: ACCEPTED. RSS targets stay visible, and PSS and USS are added. The render-path measurement was added afterwards. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §9. `source-02.md` §9. `source-00.md` §§16, 20, 24.
