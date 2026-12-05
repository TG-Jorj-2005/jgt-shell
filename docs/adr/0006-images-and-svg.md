# ADR-0006 Images and SVG

**Status** Accepted, librsvg selected by owner decision on 2026-12-05  
**Date** 2026-12-04, decision recorded 2026-12-05

## Context

The reference shell loads notification images, MPRIS artwork and wallpaper from external inputs.
Fedora lists LunaSVG and PlutoVG development packages. Neither is listed in the captured official Arch package inventory.
Noctalia uses librsvg/Cairo among a wider optional codec set.  
Evidence: `peer-codex-qml-audit.md`, `fedora45-dev-packages.txt`, `arch-packages.txt`, `peer-codex-noctalia-analysis.md`.

## Decision

- Decode raster images on bounded workers using libpng, libjpeg-turbo and libwebp. Keep libspng as the PNG alternative.
- Decode to the target size, so peak memory is about the target bytes plus a few rows: JPEG scaled IDCT then a final resample, PNG streaming row decode with incremental downscale, WebP built-in scaling.
- Cap untrusted image inputs at 16 MiB encoded, 8192 pixels per side and 64 MiB decoded. Check dimensions and byte arithmetic before allocation.
- Reserve each decode's peak bytes from the aggregate ledger before it starts ([ADR-0003](0003-event-loop.md)). Never exceed the profile's in-flight decode budget (Lite 24, Balanced 48, Ultra 96 MiB). Cancel stale work on asset, output or scale change. Report `JGT-IMG-001` for corrupt input and `JGT-IMG-002` for limits.
- Return typed decode failures and perform texture uploads under the renderer's main-thread budget.
- Put SVG behind an `SvgRasterizer` interface, with complexity caps (file ≤ 2 MiB, ≤ 20,000 elements, nesting ≤ 64, no external references) and a time budget per icon.
- A Phase 2 spike chooses between two candidates by measured peak PSS, raster fidelity on a fixed icon corpus, and cancellation behaviour under a mixed import workload. On a tie, prefer librsvg.
  - Candidate A, librsvg (LGPL-2.1-or-later, linked dynamically): distro-packaged on Fedora and Arch, memory-safe parser (Rust), installed here (2.63.4). Its cairo, Pango and GLib dependencies are already in the text stack.
  - Candidate B, LunaSVG + PlutoVG (MIT): Fedora packages 3.5.0 and 1.3.3. They are not in Arch's official repositories, so they would be vendored and pinned under `third_party/` there.
- Record exact source revisions, licence files and SHA-256 digests. Audit the selected revisions and all notices before shipping.
- **Decision (2026-12-05).** The owner selected **librsvg** as the SVG backend.
  - It is distro-packaged on both target distributions, its parser is memory-safe, and the tie rule above prefers it.
  - The Task 2 spike measured LunaSVG + PlutoVG at a smaller isolated PSS delta and faster per icon. In the shell at idle, the SVG cost was 0.7–1.0 MiB PSS, and Massif showed no librsvg heap.
  - The owner judged that difference too small to justify a dependency change on isolated microbenchmarks.
- LunaSVG remains a build-time alternative behind `SvgRasterizer` (`JGT_SVG_LUNA`, off by default), for a future evaluation.
- **Evidence exception.** Three measurements from the spike plan are deferred to the first package that imports third-party SVG (tray, notification and application icons):
  - peak PSS through the real worker path, under a mixed import workload;
  - fidelity against an independent reference corpus;
  - cancellation latency.

  They are recorded as follow-up checks, not as Phase 2 gate criteria.
- Phase 9 can evaluate an optional sandboxed decoder.

## Alternatives considered

- Choosing LunaSVG now (v1) was rejected: librsvg's memory-safe parser and distro packaging may outweigh its larger dependency surface, which the text stack already loads. The spike measures it.
- NanoSVG has a small footprint. Its limited SVG feature coverage risks rejecting or misrendering required icon assets.

## Tradeoffs

Separate decoders let each format use established libraries. Aggregate budget enforcement must account for codec scratch space.

## Consequences

- **Positive.** Decode work leaves the UI loop available and asset loading has measurable memory limits.
- **Negative.** Vendored dependencies require provenance tracking, updates and tests against the selected versions.

## Verification

- Phase 2 gate. Compare icon fidelity, decode latency and peak memory on representative assets and corrupt or oversized fixtures.
- Fuzz bounded decoder entry points and image headers. Exercise cancellation and simultaneous worst-case valid inputs.
- Phase 9 gate. Recheck resource caps and rejection behaviour. Measure isolation and IPC cost before adopting a helper.

## Review (v2, 2026-12-04)

The red-team review pointed out that per-file limits let two Lite workers hold 128 MiB of decoded output. Verdict: ACCEPTED. Aggregate reservation, SVG caps and a librsvg-versus-LunaSVG benchmark were added. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5–6, 10. `source-02.md` §6. `source-00.md` §§11, 17, 19–20, 24.
