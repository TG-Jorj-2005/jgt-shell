# JGT Shell Design System

**Status:** draft for review. No theme, control or Studio code exists yet. Theme decisions are in [ADR-0018](docs/adr/0018-theming.md); the schemas are in [CONFIG_SCHEMA.md](docs/schemas/CONFIG_SCHEMA.md).

JGT Engine controls consume semantic tokens from ThemeEngine. A theme is declarative, versioned data that can be applied at runtime. Colour values belong in palette data. Control implementations refer to roles such as `text`, `focus`, and `surface`.

## Independent settings

| Setting | Owns |
|---|---|
| Colour scheme | Semantic colours, light or dark appearance, and an optional wallpaper-derived accent. Dynamic palettes are optional, come late and are never used in Lite; generate them asynchronously on demand and discard results from superseded wallpapers. |
| Typography | Local font families and fallbacks, sizes, weights, line heights, and text scaling. |
| Visual style | Glass requests translucency and compositor blur. Solid uses opaque surfaces. Flat suppresses elevation. Minimal reduces decorative chrome. Rounded increases corner radii. Each style supplies defaults that users can override. |
| Desktop layout | Widget placement and order, bar and dock placement, and per-output arrangements. Store these in layout configuration. |
| Graphics profile | Effect eligibility, rendering quality, and resource limits. See `PERFORMANCE.md`. |
| Energy policy | Animation pacing, reduced activity on battery, and background cadence. See `PERFORMANCE.md`. |

Resolve the selected scheme, typography and style, then apply explicit user overrides. Apply accessibility preferences and clamp the resulting effect requests to compositor capabilities, graphics and energy limits, and memory-pressure policy. A theme bundle may supply defaults for the first three settings. Applying its palette alone leaves the user's independent selections in place.

## Semantic token catalogue

Sizes are logical pixels before output scaling. Resolve text scaling before measurement and convert logical damage and geometry to physical buffer coordinates per output.

| Group | Tokens and use |
|---|---|
| Colour | `background`, `surface`, `raised` for layers. `text`, `textMuted`, `textDisabled` for content. `border`, `accent`, `onAccent`, `focus`, `selection`, `onSelection`, `info`, `success`, `warning`, `danger`, `scrim`, `shadow` for structure and meaning. Pair selected and accent fills with their corresponding foregrounds. Status always carries a text or icon cue. |
| Typography | Ordered `families` and the `caption`, `body`, `label`, `title`, and `display` roles. Each role sets `size`, `weight`, and `lineHeight`. The engine resolves local font fallback, shaping, wrapping, and bidi. |
| Geometry and spacing | `spacing.xs`, `sm`, `md`, `lg`, `xl` for gaps and padding. `geometry.controlMin`, `targetMin`, `iconSize`, `radius`, `panelRadius` for controls, hit targets, icons, and rounding. Hit areas may exceed visible bounds. |
| Borders and focus | `border.width`, `focusWidth`, `focusOffset`, and `focus` colour. Keep a distinct keyboard focus ring visible against adjacent colours and outside ordinary content clipping where necessary. |
| Opacity | `opacity.panel`, `overlay`, and `disabled` are independent 0–1 values. Panel opacity affects the backdrop fill, while text keeps its validated contrast. |
| Effects | `effects.blur` requests compositor background blur. `shadowRadius`, `shadowOffsetY`, and `shadowOpacity` control built-in shadows. Blur is always the compositor's (`ext_background_effect_manager_v1`); JGT never captures other surfaces. Fall back to a readable solid or translucent fill when blur is unavailable. The Lite profile requests no blur. Use compositor blur without sampling other applications. |
| Motion | `motion.enterMs`, `exitMs`, `stateMs`, and `easing` for built-in timelines. Reduced motion removes nonessential translation, scale, and looping effects and permits immediate transitions. |
| Interaction | `interaction.hover`, `pressed`, and `selected` specify accent-overlay strength. Disabled state uses the disabled foreground and opacity. Focus is independent of hover and selection. Error and warning use semantic roles with labels or icons. Revalidate effective colour pairs in each supported state. |

## `jgt.theme.v1` schema proposal

Ship this Draft 2020-12 schema in `themes/schemas`. It validates source documents, including sparse overrides. ThemeEngine separately validates the resolved document against the required token catalogue and cross-field constraints. Numeric bounds and parser limits below are proposed contract values. Colours use sRGB `#RRGGBB`. Opacity is explicit.

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://jgt-shell.invalid/schemas/jgt.theme.v1.json",
  "title": "jgt.theme.v1",
  "type": "object",
  "additionalProperties": false,
  "required": ["schemaVersion", "id", "name"],
  "properties": {
    "schemaVersion": { "const": 1, "type": "integer" },
    "id": { "$ref": "#/$defs/id" },
    "name": { "type": "string", "minLength": 1, "maxLength": 80 },
    "inherits": { "$ref": "#/$defs/id" },
    "appearance": { "enum": ["light", "dark"] },
    "colour": {
      "type": "object",
      "propertyNames": {
        "enum": ["background", "surface", "raised", "text", "textMuted", "textDisabled",
                 "border", "accent", "onAccent", "focus", "selection", "onSelection",
                 "info", "success", "warning", "danger", "scrim", "shadow"]
      },
      "additionalProperties": { "type": "string", "pattern": "^#[0-9A-Fa-f]{6}$" }
    },
    "typography": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "families": {
          "type": "array", "minItems": 1, "maxItems": 8, "uniqueItems": true,
          "items": { "type": "string", "minLength": 1, "maxLength": 80 }
        },
        "roles": {
          "type": "object",
          "propertyNames": { "enum": ["caption", "body", "label", "title", "display"] },
          "additionalProperties": { "$ref": "#/$defs/textRole" }
        }
      }
    },
    "spacing": {
      "type": "object",
      "propertyNames": { "enum": ["xs", "sm", "md", "lg", "xl"] },
      "additionalProperties": { "$ref": "#/$defs/size" }
    },
    "geometry": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "controlMin": { "$ref": "#/$defs/positiveSize" },
        "targetMin": { "$ref": "#/$defs/positiveSize" },
        "iconSize": { "$ref": "#/$defs/positiveSize" },
        "radius": { "$ref": "#/$defs/size" },
        "panelRadius": { "$ref": "#/$defs/size" }
      }
    },
    "border": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "width": { "type": "number", "minimum": 0, "maximum": 8 },
        "focusWidth": { "type": "number", "minimum": 1, "maximum": 8 },
        "focusOffset": { "type": "number", "minimum": 0, "maximum": 16 }
      }
    },
    "opacity": {
      "type": "object",
      "propertyNames": { "enum": ["panel", "overlay", "disabled"] },
      "additionalProperties": { "$ref": "#/$defs/unit" }
    },
    "effects": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "blur": { "type": "boolean" },
        "shadowRadius": { "$ref": "#/$defs/size" },
        "shadowOffsetY": { "type": "number", "minimum": -32, "maximum": 32 },
        "shadowOpacity": { "$ref": "#/$defs/unit" }
      }
    },
    "motion": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "enterMs": { "$ref": "#/$defs/duration" },
        "exitMs": { "$ref": "#/$defs/duration" },
        "stateMs": { "$ref": "#/$defs/duration" },
        "easing": { "enum": ["linear", "ease-in", "ease-out", "ease-in-out"] }
      }
    },
    "interaction": {
      "type": "object",
      "propertyNames": { "enum": ["hover", "pressed", "selected"] },
      "additionalProperties": { "$ref": "#/$defs/unit" }
    }
  },
  "$defs": {
    "id": {
      "type": "string", "maxLength": 80,
      "pattern": "^(builtin|user):[a-z0-9]+([.-][a-z0-9]+)*$"
    },
    "size": { "type": "number", "minimum": 0, "maximum": 128 },
    "positiveSize": { "type": "number", "minimum": 1, "maximum": 128 },
    "unit": { "type": "number", "minimum": 0, "maximum": 1 },
    "duration": { "type": "integer", "minimum": 0, "maximum": 2000 },
    "textRole": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "size": { "type": "number", "minimum": 8, "maximum": 96 },
        "weight": { "type": "integer", "minimum": 100, "maximum": 900 },
        "lineHeight": { "type": "number", "minimum": 1, "maximum": 3 }
      }
    }
  }
}
```

Complete optional Monochrome example. The palette values come from the decisions brief. The role assignments and measurements are proposed defaults. The status foregrounds intentionally share a neutral colour in this scheme.

```json
{
  "schemaVersion": 1,
  "id": "builtin:monochrome",
  "name": "Monochrome",
  "appearance": "dark",
  "colour": {
    "background": "#080808",
    "surface": "#141414",
    "raised": "#1a1a1a",
    "text": "#ffffff",
    "textMuted": "#999999",
    "textDisabled": "#999999",
    "border": "#292929",
    "accent": "#f5f5f5",
    "onAccent": "#080808",
    "focus": "#f5f5f5",
    "selection": "#f5f5f5",
    "onSelection": "#080808",
    "info": "#f5f5f5",
    "success": "#f5f5f5",
    "warning": "#f5f5f5",
    "danger": "#f5f5f5",
    "scrim": "#080808",
    "shadow": "#080808"
  },
  "typography": {
    "families": ["sans-serif"],
    "roles": {
      "caption": { "size": 12, "weight": 400, "lineHeight": 1.4 },
      "body": { "size": 14, "weight": 400, "lineHeight": 1.45 },
      "label": { "size": 14, "weight": 600, "lineHeight": 1.35 },
      "title": { "size": 20, "weight": 600, "lineHeight": 1.25 },
      "display": { "size": 28, "weight": 700, "lineHeight": 1.2 }
    }
  },
  "spacing": { "xs": 4, "sm": 8, "md": 12, "lg": 16, "xl": 24 },
  "geometry": { "controlMin": 32, "targetMin": 32, "iconSize": 16, "radius": 6, "panelRadius": 12 },
  "border": { "width": 1, "focusWidth": 2, "focusOffset": 2 },
  "opacity": { "panel": 1, "overlay": 0.6, "disabled": 0.65 },
  "effects": { "blur": false, "shadowRadius": 12, "shadowOffsetY": 4, "shadowOpacity": 0.24 },
  "motion": { "enterMs": 140, "exitMs": 100, "stateMs": 90, "easing": "ease-out" },
  "interaction": { "hover": 0.08, "pressed": 0.16, "selected": 0.2 }
}
```

## Resolution and switching

- Resolve `inherits` by stable ID from the local registry. Allow one parent per document and at most four parent edges. Track visited IDs, including the starting ID, and reject self-reference, cycles, missing parents, namespace violations, and unsupported versions. Built-ins can inherit only from built-ins. An imported user theme cannot claim a built-in ID.
- Apply overrides root first. Merge objects by key and replace arrays and scalars as units. Identity fields belong to each source document. The resolved theme must supply `appearance` and every catalogue leaf. Reject invalid side effects before publication, including inconsistent spacing order or non-finite quantities. Report errors with a stable code and JSON pointer.
- Parse UTF-8 locally through the bounded SAX parser. Cap each theme at 256 KiB and JSON nesting at 16 levels (proposed). Reject duplicate keys, unknown fields, malformed values, control characters in labels and family names, and external references. Keep the schema and all references local. Identity lookup never interprets IDs as paths.
- Build an immutable candidate, validate it, compute effective contrast, and stage any needed resources. Publish one generation at an event-loop boundary and retain the previous generation until successful activation. Diff effective tokens by dependency. Colours and opacity ordinarily invalidate paint. Font metrics, spacing, and hit geometry invalidate affected layout and input regions. Radius, shadows and blur invalidate affected paint, clips, damage bounds and compositor effect regions. Motion changes affect relevant timelines. Reuse unchanged textures and glyph pages. Coalesce invalidation per surface and discard stale asynchronous results.
- Package immutable themes under `themes/builtin`. Store user themes under `$XDG_DATA_HOME/jgt-shell/themes`, selection in `$XDG_CONFIG_HOME/jgt-shell/`, and backups under `$XDG_STATE_HOME/jgt-shell/backups`, with standard XDG defaults. Use same-directory temporary files, file sync, atomic rename, and directory sync, with five backups plus last-known-good state. Preserve invalid originals as `*.invalid-<UTC>`. On failure keep the effective last-known-good theme and report `JGT-THEME-001`. Use an available built-in default when no last-known-good copy exists.

## Curated families

Phase 6 loads palettes from pinned upstream files. Record source path, revision, licence and applicable notices with each distribution artifact. For MIT copies retain the upstream copyright and permission notice. For Apache-2.0 copies include the licence, preserve required attribution and any applicable `NOTICE`, and mark modified files. Retain the origin and separate redistribution record for any imported user asset.

| Family | Variants | Upstream and licence |
|---|---|---|
| Catppuccin | Latte, Frappé, Macchiato, Mocha | `catppuccin/palette`, MIT |
| Tokyo Night | Night, Storm, Moon, Day from Folke. Enkia supplies Night, Storm, Light. | `folke/tokyonight.nvim`, Apache-2.0. `enkia/tokyo-night-vscode-theme`, MIT. |
| Nord | Dark only. No official light variant verified. | `nordtheme/nord`, MIT |
| Gruvbox | Dark and light subject to confirmation at the pinned community revision. | Use `gruvbox-community/gruvbox`, which has an MIT `LICENSE`. `morhetz/gruvbox` states MIT/X11 in its README and has no `LICENSE` file. |
| Dracula | Dracula dark. A light variant is unverified. | `dracula/dracula-theme`, MIT. Exclude commercial Dracula PRO. |
| Rosé Pine | Main, Moon, Dawn | `rose-pine/palette`, MIT |
| Everforest | Dark and light, each in hard, medium, and soft | `sainnhe/everforest`, MIT |
| One Dark / One Light | One Dark, One Light | `atom/one-dark-syntax`, `atom/one-light-syntax`, MIT, both archived |
| Kanagawa | Wave, Dragon, Lotus | `rebelot/kanagawa.nvim`, MIT |
| Solarized | Dark, light | `altercation/solarized`, MIT |
| Optional Monochrome | Original dark | Original `niri-monochrome` palette (`DECISIONS.md` §1). The source project lacks a verified licence. Record provenance and confirm redistribution rights before packaging. |

The proposed Tokyo Night selection uses Folke as a single pinned source for a coherent four-variant family with a light option (Day). Enkia remains the separately licensed source for its Night, Storm, and Light. Document the selected upstream before packaging and attribute any files from each source actually shipped.

## Contrast and accessibility

Apply WCAG 2.x relative luminance to effective sRGB colours. Use at least **4.5:1 for text** and **3:1 for required UI boundaries, icons, and focus indicators** against adjacent colours. WCAG AA permits 3:1 for qualifying large text. JGT's design target retains 4.5:1 for text. Decorative borders may be subtler where another cue provides the required distinction.

For translucent surfaces the backdrop is unknown, because windows can sit behind the compositor blur. Evaluate the foreground over the composited surface against both a pure black and a pure white backdrop, and use the worse result. If either fails, the engine raises the surface's backing alpha, or switches to an opaque fill, until both pass, and reports `JGT-THEME-002` with the ratio, state and threshold in Studio. A wallpaper sample is never accepted as proof. Repeat the check for interaction states and style changes. This check is a design guard; accessibility conformance still needs component-level tests.

Provide keyboard-first operation, predictable focus order, Escape to dismiss or cancel, legible focus rings, scalable text with reflow, reduced motion, and a high-contrast option. Convey selection, state, and warnings with cues beyond colour. Test keyboard operation, mixed scales, localisation expansion and right-to-left text. Use gettext with English and Romanian initially. AT-SPI support remains open pending implementation and testing.

## Import, export, and local integration

Accept standalone JSON and an archive format with a fixed manifest and a small allowlist of declarative files and local raster previews. Proposed archive limits are 16 MiB compressed, 64 MiB total expanded, 64 entries, and at most 50:1 expansion per member and for the archive. Enforce counts and byte limits during streamed decoding, independent of declared sizes. Apply the 256 KiB per-theme limit and image limits of 16 MiB encoded, 8192 px per side, and 64 MiB decoded. Reject unsupported formats, nested archives, scripts, executables, shared libraries, arbitrary shaders, and assets that load external resources.

Resolve names below a private staging directory. Reject absolute paths, `..`, ambiguous separators, duplicate normalized paths, symlinks, hard links and special files. Use file creation that refuses symlinks and existing entries. Validate all content before activation. Show an import summary and resolve ID collisions through explicit rename or replacement with backup. Commit validated data atomically, leaving the selected theme unchanged until the user applies it. Offer self-contained exports that flatten inheritance, plus an export preserving parent references for consumers that have those parents. Include the relevant notices and omit machine-local paths and settings.

The installed gallery, editing, validation, previews, import and export work offline. Optional sync with Niri, GTK, Qt, terminals and editors is independently opt-in for each target. Show the planned changes, back up originals, apply only supported user-level settings, and record what was written. Rollback restores the backups and detects intervening edits before overwriting them. A failed target reports its own outcome. Theme preview never writes external settings.

## JGT Studio

- Open Studio on demand as a separate process. The gallery shows built-in and user themes, variants, provenance, style combinations, and contrast state. Offer create, duplicate, and edit, with built-ins duplicated into the user namespace for editing.
- Provide accessible colour pickers with hex entry, local typography controls, spacing and radius, border, transparency, blur, shadows, and animation controls. Show effective values when capabilities or profiles clamp a request. Provide representative previews of bar, dock, launcher, focus, and status states.
- Maintain undo and redo for the editing session. Offer reset per field, section, and theme. Support import and export (import is a dry run until confirmed) and show contrast warnings with affected roles and the failing backdrop.
- Live shell preview uses the same-UID `jgt.ipc.v1` socket and length-prefixed JSON. Stage larger candidates in the bounded private theme store and pass an opaque ID and revision over IPC so the 64 KiB request cap holds. The shell owns a single temporary preview transaction with a monotonic timeout and a rollback snapshot. Tag updates with a transaction ID and generation. Discard stale updates and revert on cancellation, Studio disconnect, or expiry. Keep the committed theme as the startup selection after a shell crash.
- Require explicit confirmation to commit a live preview and a further acknowledgment for an allowed contrast warning. Invalid candidates never become effective. Cancel, failed commit, and expiry restore the prior choices. Closing Studio removes temporary state. Studio retains a local editor and validation when the shell is unavailable.
