# ADR-0007 Configuration and theme data

**Status** Proposed  
**Date** 2026-12-04

## Context

The QML reference reloads JSON, normalises values and preserves live configuration on malformed input. Noctalia uses TOML for settings.
The package captures list nlohmann/json 3.12 on Fedora and Arch.  
Evidence: `peer-codex-qml-audit.md`, `peer-codex-noctalia-analysis.md`, `fedora45-dev-packages.txt`, `arch-packages.txt`.

## Decision

- Use versioned JSON with nlohmann/json 3.12, an integer `schemaVersion` and schemas in `config/schemas` and `themes/schemas`.
- Cap config at 1 MiB and theme files at 256 KiB. Enforce a finite nesting limit in the SAX parser before constructing typed values.
- Validate structure and semantics before replacing live state. Emit a stable code and JSON pointer for invalid fields.
- Write a temporary file in the destination directory, `fsync` it, rename it over the destination and `fsync` the directory.
- Every JGT writer (shell, Studio, `jgtctl`) holds an advisory `flock` on `<config dir>/.lock` for its read-modify-write. It commits only if the on-disk content hash still equals its base hash, and otherwise fails with `JGT-CONFIG-004`. Key-level edits are re-applied to the fresh file automatically; other edits are reported for a retry.
- External editors take no lock. Their changes arrive through inotify and are validated like any other.
- Report an uncertain durability result if failure occurs after rename.
- Keep five rotating backups under `$XDG_STATE_HOME/jgt-shell/backups`. Promote a version to last-known-good only after it validated, applied, and the shell stayed healthy for 10 s.
- Preserve invalid originals as `*.invalid-<UTC>` before any repair would overwrite them. Use validated fallback and report persistence errors.
- Bound that preservation (Task 2 audit, 2026-12-05). An archive holds at most 4 MiB, four times the 1 MiB config limit. A larger original keeps its first 4 MiB under a `-truncated` name. Deduplication compares only the first 4 MiB of oversized files. Retention keeps the newest 8 archives. Concurrent starts can transiently leave one archive above that limit until the next archival. The scan manages only caller-owned regular files named `<name>.invalid-YYYYMMDDTHHMMSSZ-<digits>`, with one or more digits and an optional `-truncated` suffix. Startup work stays synchronous. Its worst case is reading 4 MiB from the original and 4 MiB from the newest archive, plus one 4 MiB write. The retained archives take about 32 MiB on disk at the normal limit.
- Implement migration as successive pure vN→vN+1 transforms. Validate the result before commit.
- `jgtctl config import --from niri-monochrome` defaults to `--dry-run`, which reports mapped, unmapped and rejected keys. An explicit `--apply` writes only JGT's config, with a backup; `jgtctl recovery restore --last-known-good` undoes it. QML files are opened read-only.
- OPEN. Bind the nesting cap and unknown-field policy before the Phase 1 validation gate.

## Alternatives considered

- TOML improves hand-editing ergonomics. JSON matches the specification and the existing import format.
- YAML adds a larger grammar and parser dependency for a schema-driven input that JSON already represents.

## Tradeoffs

Durable writes and validated recovery copies add filesystem operations. They bound the impact of partial writes.

## Consequences

- **Positive.** Schema validation, migration and import can be verified without a graphical session.
- **Negative.** Backup pruning, forward-version handling and write failures need explicit lifecycle tests.

## Verification

- Phase 1 gate. Test malformed, oversized, deeply nested and forward-version files and precise diagnostics.
- Inject process death and ENOSPC around write, fsync and rename, plus permission failures. Interleave writers (shell, Studio, CLI, an external editor). Check that readable validated state and the original evidence survive and that no update is lost silently.
- Phase 5 gate. Run the QML importer against a copied fixture, verify its mapping report and compare source hashes.
- Phase 6 gate. Exercise theme fallback with malformed reloads and failed writes.

## Review (v2, 2026-12-04)

The red-team review found that atomic replacement protects one file but not concurrent writers, and that the import had no apply step. Verdict: ACCEPTED. Base-hash commits, `JGT-CONFIG-004`, last-known-good after a healthy apply, and an explicit `--apply` were added. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§5, 7–8, 10. `source-00.md` §§11, 18, 20, 24.
