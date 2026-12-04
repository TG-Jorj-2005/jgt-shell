# ADR-0018 Theming

**Status** Proposed  
**Date** 2026-12-04

## Context

QML already separates Monochrome palette and appearance fields, providing a migration reference.
The brief lists theme provenance and records unresolved light variants and redistribution boundaries, including Dracula PRO.  
Evidence: `peer-codex-qml-audit.md`, `DECISIONS.md` §1, theme sources.

## Decision

- Resolve semantic tokens using `jgt.theme.v1` and the bounded JSON rules in ADR-0007. Components consume token roles.
- Keep built-ins immutable and store user themes under `$XDG_DATA_HOME/jgt-shell/themes`. Reject inheritance cycles and depth beyond four.
- Separate colour, typography, visual style, layout, graphics quality and energy policy.
- Treat Glass, Solid, Flat, Minimal and Rounded as style overlays. Apply graphics capability and profile policy to effects.
- Resolve and validate the full theme before activation. Diff effective tokens to invalidate only affected paint, resources or layout.
- Evaluate WCAG 2.x contrast at 4.5:1 for text and 3:1 for UI. For translucent surfaces the backdrop is unknown, because windows can sit behind the compositor blur. Check the composite against both a black and a white backdrop, and raise the backing alpha, or switch to opaque, until both pass. A wallpaper sample is not accepted as proof.
- Dynamic palettes are optional (source-02 §10). They come late, and never in Lite.
- Ship Catppuccin, Tokyo Night, Nord, Gruvbox, Dracula, Rosé Pine, Everforest, One Dark, Kanagawa and Solarized, plus optional Monochrome.
- Include verified redistributable official variants, with provenance and notices. Exclude Dracula PRO.
- Give Studio gallery, editing, duplication, import/export, undo and contrast checks. Validate archive entries and assets before import.
- Preview a candidate from Studio under an expiring IPC transaction. Commit explicitly or restore the previously committed theme on timeout or disconnect.

## Alternatives considered

- Compiled palettes are simple to load but prevent user themes and runtime switching without rebuilding.
- Executable themes or arbitrary shader packs expand styling reach but violate the declarative trust and portability model.

## Tradeoffs

Tokens allow portable styling and selective invalidation. Inheritance and overlays require deterministic precedence and diagnostics.

## Consequences

- **Positive.** Users can create and preview accessible themes offline while preserving a known-good configuration.
- **Negative.** Worst-case contrast reduces translucency on some themes.
- OPEN. Confirm exact variant licences and the sampling strategy before release. Local previews need a defined owner and timeout.

## Verification

- Phase 6 gate. Test precedence, cycles, bounds, invalidation, imports, and theme switching without recompilation.
- Test contrast with bright and dark windows behind Glass surfaces at several scales, checking the weakest text and control. Verify readable fallbacks, scalable text and reduced motion.
- Verify preview expiry, client termination and explicit commit using isolated Studio and shell processes.

## Review (v2, 2026-12-04)

The red-team review noted that a wallpaper sample cannot establish text contrast over windows behind a blurred surface. Verdict: ACCEPTED. The check is now worst-case against black and white backdrops. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§7–8, 10. `source-00.md` §§11, 18, 20–21, 24.
