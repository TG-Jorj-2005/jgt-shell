# JGT Shell Design System

**Status** ThemeEngine implements token and style validation, transactional switching and preview, and state recovery. The shell includes the Studio theme catalogue and the Settings panel for live accessibility controls. The separate-process Studio editor is planned. [ADR-0018](docs/adr/0018-theming.md), [CONFIG_SCHEMA.md](docs/schemas/CONFIG_SCHEMA.md)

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
    "attribution": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "family": { "$ref": "#/$defs/attributionLabel" },
        "variant": { "$ref": "#/$defs/attributionLabel" },
        "repo": { "type": "string", "minLength": 1, "maxLength": 256, "pattern": "^[^\\u0000-\\u001f\\u007f]+$" },
        "revision": { "type": "string", "minLength": 1, "maxLength": 128, "pattern": "^[^\\u0000-\\u001f\\u007f]+$" },
        "author": { "$ref": "#/$defs/attributionLabel" },
        "licence": { "$ref": "#/$defs/attributionLabel" },
        "adjustments": {
          "type": "array", "maxItems": 18,
          "items": {
            "type": "object",
            "additionalProperties": false,
            "required": ["role", "upstreamName", "mixTarget", "ratio"],
            "properties": {
              "role": { "$ref": "#/$defs/colourRole" },
              "upstreamName": { "$ref": "#/$defs/attributionLabel" },
              "mixTarget": { "enum": ["text", "background", "black", "white"] },
              "ratio": { "type": "number", "exclusiveMinimum": 0, "maximum": 1 }
            }
          }
        }
      }
    },
    "colour": {
      "type": "object",
      "propertyNames": { "$ref": "#/$defs/colourRole" },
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
    },
    "styles": {
      "type": "object",
      "maxProperties": 64,
      "propertyNames": { "$ref": "#/$defs/styleName" },
      "additionalProperties": {
        "type": "object",
        "additionalProperties": false,
        "properties": {
          "inherits": { "$ref": "#/$defs/styleName" },
          "tokens": {
            "type": "object",
            "additionalProperties": false,
            "properties": {
              "background": { "enum": ["background", "surface", "raised"] },
              "foreground": { "enum": ["text", "textMuted"] },
              "typography": { "enum": ["caption", "body", "label", "title", "display"] },
              "padding": { "enum": ["xs", "sm", "md", "lg", "xl"] },
              "radius": { "enum": ["radius", "panelRadius"] },
              "duration": { "enum": ["enterMs", "exitMs", "stateMs"] },
              "opacity": { "const": "panel" }
            }
          }
        }
      }
    }
  },
  "$defs": {
    "styleName": { "type": "string", "maxLength": 40, "pattern": "^[a-z0-9]+([.-][a-z0-9]+)*$" },
    "id": {
      "type": "string", "maxLength": 80,
      "pattern": "^(builtin|user):[a-z0-9]+([.-][a-z0-9]+)*$"
    },
    "colourRole": {
      "enum": ["background", "surface", "raised", "text", "textMuted", "textDisabled",
               "border", "accent", "onAccent", "focus", "selection", "onSelection",
               "info", "success", "warning", "danger", "scrim", "shadow"]
    },
    "attributionLabel": { "type": "string", "minLength": 1, "maxLength": 80, "pattern": "^[^\\u0000-\\u001f\\u007f]+$" },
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

Built-in and user documents may include `attribution`. `repo` names the upstream repository, `revision` identifies the pinned source, `author` credits the theme creator, and `licence` records redistribution terms. `family` and `variant` label the catalogue. ThemeEngine applies the attribution string limits in UTF-8 bytes and allows at most one adjustment per colour role. Each adjustment identifies the mapped upstream name, the mix target, and the target's fraction of the mix. Curated generation tries mixes in 0.02 increments toward the mapped text for foregrounds and the mapped background for elevation. If those mixes cannot produce a valid palette, foregrounds may mix toward black in light themes or white in dark themes. Text on accent and selection fills uses the opposite endpoint. It keeps changes within 15 degrees of the source HSL hue and preserves at least 20 degrees between status hues. Achromatic source colours have undefined hue. Mixing uses sRGB channels rounded to the nearest byte, with ties rounded up. Frozen Monochrome retains its historical attribution.

Complete optional Monochrome example. The source values come from the owner's `niri-monochrome` palette. The generator records any contrast adjustments in the packaged document. The status foregrounds intentionally share a neutral colour.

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
  "interaction": { "hover": 0.08, "pressed": 0.16, "selected": 0.2 },
  "attribution": { "family": "Monochrome", "variant": "Original", "repo": "niri-monochrome", "adjustments": [] }
}
```

## Resolution and switching

- Resolve `inherits` by stable ID from the local registry. Allow one parent per document and at most four parent edges. Track visited IDs, including the starting ID, and reject self-reference, cycles, missing parents, namespace violations, and unsupported versions. Built-ins can inherit only from built-ins. An imported user theme cannot claim a built-in ID.
- Apply overrides root first. Merge token objects by key and replace arrays and scalars as units. Identity and attribution belong to each source document. The resolved theme must supply `appearance` and every catalogue leaf. Reject invalid side effects before publication, including inconsistent spacing order or non-finite quantities. Report errors with a stable code and JSON pointer.
- Parse UTF-8 locally through the bounded SAX parser. Cap each theme at 256 KiB, JSON nesting at 16 levels, and parsed nodes at 8192. Reject duplicate keys, unknown fields, malformed values, control characters in labels and family names, and external references. Keep the schema and all references local. Identity lookup never interprets IDs as paths.
- Build an immutable candidate, validate it, compute effective contrast, and stage any needed resources. Publish one generation at an event-loop boundary and retain the previous generation until successful activation. Diff effective tokens by dependency. Colours and opacity ordinarily invalidate paint. Font metrics, spacing, and hit geometry invalidate affected layout and input regions. Radius, shadows and blur invalidate affected paint, clips, damage bounds and compositor effect regions. Motion changes affect relevant timelines. Reuse unchanged textures and glyph pages. Coalesce invalidation per surface and discard stale asynchronous results.
- Package immutable themes under `themes/builtin`. ThemeEngine receives the user registry and active-selection state directories from its host. The shell passes `$XDG_DATA_HOME/jgt-shell/themes` as the user registry and a private `$XDG_STATE_HOME/jgt-shell/theme` directory (mode 0700) for the selection records. It subscribes to every token group and applies an effective change at its next loop iteration. A motion- or effects-only change refreshes scene resolvers and timelines. Any other change rebuilds the bar and dock and closes transient panels, which reopen with the new style. `desktop::Style` shares ownership of the snapshot it was built from, so views built before a switch stay valid until they are rebuilt.
- `ThemeEngine::catalogue()` returns up to 256 entries sorted by ID, including all built-ins and validated user documents. User discovery reads at most 512 directory entries and validates at most 256 candidate IDs. A theme can still be resolved directly by ID. `rollback()` restores the effective snapshot from before the last successful change and returns its invalidation diff. The snapshot can be restored once.

### ThemeEngine runtime

- The engine supplies `bar`, `panel`, `button`, `tooltip`, and `osd` styles for every palette. A theme may add styles or override individual slots. Theme inheritance merges style definitions before style inheritance resolves named parents, up to four edges. Missing parents, cycles, and unknown roles invalidate the candidate. Background, foreground, and opacity slots use roles covered by the theme's contrast checks.
- The engine publishes an immutable snapshot with a monotonically increasing revision for each effective change. Consumers subscribe by colours, typography, spacing, radii, motion, opacity, or effects. The diff also covers changes to resolved style slots. Interaction alpha belongs to opacity, border metrics and non-radius geometry belong to spacing, and shaders' blur and shadow settings belong to effects.
- With a private state directory supplied by the host, `theme-active.json` holds the selection and `theme-last-known-good.json` holds the previous committed selection. Each v1 record contains an ID and a lowercase SHA-256 over the compact, sorted JSON payload. User selections also embed the flattened document. The engine takes the directory lock, compares the active record to its read base, saves the recovery record, and atomically replaces the active record. Startup tries the active record, the recovery record, and JGT Dark in order. `startupDiagnostic()` returns the source and any `JGT-THEME-001` errors encountered on that path. An explicit switch can repair a damaged record after retaining its bytes in one of five invalid archives per record. Records still above the state limit of 256 KiB plus 512 bytes are archived up to that limit with a `-truncated` suffix. A competing valid active record causes a conflict.
- `importTheme()` validates a local JSON file up to 256 KiB and returns a candidate for inspection or preview. `installTheme()` installs a validated candidate under a vacant user ID. `exportTheme()` emits flattened, sorted JSON with attribution and a trailing newline. Preview updates the visible snapshot until commit or cancel. Committing a preview writes the selection. Rollback restores the previous committed snapshot once per switch.

## Curated families

The build embeds the JSON documents under `themes/builtin`. Regenerate them offline with `python3 -I scripts/themes/build_builtins.py`. The command validates all candidates before writing. Repeat `--theme ID` with the unqualified IDs to regenerate a subset. The table counts recorded colour adjustments and reports the maximum HSL hue change among those adjustments. Distribution must retain the pinned source information and applicable MIT and Apache-2.0 notices. [Palette sources and licences](third_party/theme-palettes/README.md)

| Built-in ID without `builtin:` | Adjustments | Max hue shift | Adjusted roles or stock exceptions |
|---|---:|---:|---|
| `catppuccin-frappe` | 2 | 0.43° | `border`, `raised` |
| `catppuccin-latte` | 7 | 9.37° | `text`, `textMuted`, `border`, `info`, `success`, `warning`, `textDisabled` |
| `catppuccin-macchiato` | 1 | 1.32° | `border` |
| `catppuccin-mocha` | 1 | 2.50° | `border` |
| `dracula` | 7 | 11.17° | `accent`, `textMuted`, `border`, `focus`, `danger`, `selection`, `raised` |
| `dracula-alucard` | 10 | 2.94° | `accent`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `raised` |
| `everforest-dark-hard` | 4 | 13.08° | `textMuted`, `border`, `surface`, `raised` |
| `everforest-dark-medium` | 4 | 13.08° | `textMuted`, `border`, `surface`, `raised` |
| `everforest-dark-soft` | 4 | 2.00° | `textMuted`, `border`, `danger`, `textDisabled` |
| `everforest-light-hard` | 13 | 10.13° | `accent`, `onAccent`, `text`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `onSelection`, `textDisabled` |
| `everforest-light-medium` | 13 | 10.13° | `accent`, `onAccent`, `text`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `onSelection`, `textDisabled` |
| `everforest-light-soft` | 13 | 14.83° | `accent`, `onAccent`, `text`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `onSelection`, `textDisabled` |
| `gruvbox-dark` | 5 | 13.64° | `textMuted`, `border`, `info`, `warning`, `danger` |
| `gruvbox-light` | 6 | 0.66° | `accent`, `border`, `focus`, `success`, `warning`, `selection` |
| `jgt-dark` | 0 | — | |
| `jgt-light` | 0 | — | Frozen elevation increases and then decreases |
| `kanagawa-dragon` | 1 | 10.00° | `border` |
| `kanagawa-lotus` | 11 | 6.80° | `accent`, `onAccent`, `text`, `textMuted`, `focus`, `success`, `warning`, `danger`, `selection`, `onSelection`, `textDisabled` |
| `kanagawa-wave` | 3 | 10.00° | `border`, `info`, `danger` |
| `monochrome` | 3 | Undefined | Frozen opacity, interaction and mix increments. Historical adjustments to `textMuted`, `textDisabled`, `border` |
| `nord` | 2 | 2.18° | `border`, `danger` |
| `one-dark` | 5 | 7.45° | `textMuted`, `border`, `danger`, `surface`, `raised` |
| `one-light` | 10 | 12.86° | `accent`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `selection`, `surface`, `raised` |
| `rose-pine-dawn` | 9 | 14.49° | `accent`, `textMuted`, `border`, `info`, `success`, `warning`, `selection`, `surface`, `raised` |
| `rose-pine-main` | 3 | 12.18° | `textMuted`, `border`, `success` |
| `rose-pine-moon` | 3 | 12.63° | `textMuted`, `border`, `success` |
| `solarized-dark` | 7 | 14.48° | `accent`, `textMuted`, `border`, `danger`, `selection`, `surface`, `raised` |
| `solarized-light` | 10 | 11.54° | `accent`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `textDisabled` |
| `tokyo-night-day` | 13 | 6.94° | `accent`, `onAccent`, `text`, `textMuted`, `border`, `focus`, `info`, `success`, `warning`, `danger`, `selection`, `onSelection`, `textDisabled` |
| `tokyo-night-moon` | 2 | 10.31° | `textMuted`, `danger` |
| `tokyo-night-night` | 1 | 4.14° | `danger` |
| `tokyo-night-storm` | 1 | 4.14° | `danger` |

The mapped dark ramps increase in relative luminance from background to surface to raised. Light ramps decrease in that order. Rosé Pine Dawn starts at upstream `surface` then uses `base` and `overlay`. Dracula Dark, One and Solarized draw their third level from the palette's neutral ramp. If contrast requires compressing an elevation ramp toward its background, generation retains its strict luminance order.

The curated variants use JGT Dark's non-colour defaults, including 0.75 disabled opacity and 0.04, 0.08 and 0.12 hover, pressed and selected strength. All shipped themes pass the engine contrast checks. The user authorized two stock exceptions to preserve the original palettes byte-for-byte. The JGT Light ramp has relative luminances of 0.9290, 1.0000 and 0.8442 in role order. Monochrome shares a status colour and retains its historical 0.05 mix increments, 0.65 disabled opacity and 0.08, 0.16 and 0.20 interaction strengths.

## Contrast and accessibility

Apply WCAG 2.x relative luminance to effective sRGB colours. Use at least **4.5:1 for text** and **3:1 for required UI boundaries, icons, and focus indicators** against adjacent colours. WCAG AA permits 3:1 for qualifying large text. JGT's design target retains 4.5:1 for text. Decorative borders may be subtler where another cue provides the required distinction.

For translucent surfaces the backdrop is unknown, because windows can sit behind the compositor blur. Evaluate the foreground over the composited surface against both a pure black and a pure white backdrop, and use the worse result. If either fails, the engine raises the surface's backing alpha, or switches to an opaque fill, until both pass, and reports `JGT-THEME-002`. The in-shell Studio summarizes affected roles. Detailed ratio, state and threshold displays are planned for the separate-process editor. A wallpaper sample is never accepted as proof. Repeat the check for interaction states and style changes. This check is a design guard; accessibility conformance still needs component-level tests.

Provide keyboard-first operation, predictable focus order, Escape to dismiss or cancel, legible focus rings, scalable text with reflow, reduced motion, and a high-contrast option. Convey selection, state, and warnings with cues beyond colour. Test keyboard operation, mixed scales, localisation expansion and right-to-left text. Use gettext with English and Romanian initially. AT-SPI support remains open pending implementation and testing.

`accessibility.textScale` (0.75 to 2.0, default 1) multiplies every typography role size in `desktop::Style`; geometry tokens are unchanged, so labels ellipsize instead of overflowing. `accessibility.highContrast` draws `textMuted` and `border` in the `text` colour and `textDisabled` in the `textMuted` colour. It also makes panels opaque, sets border width to at least 2 and focus-ring width to at least 3 logical pixels, and keeps accent and status colours. `accessibility.reduceMotion` disables scene animations. The shell reads all three at startup and applies their Settings edits live. Other settings exposed in the panel take effect after restart.

## Import, export, and local integration

Accept standalone JSON and an archive format with a fixed manifest and a small allowlist of declarative files and local raster previews. Proposed archive limits are 16 MiB compressed, 64 MiB total expanded, 64 entries, and at most 50:1 expansion per member and for the archive. Enforce counts and byte limits during streamed decoding, independent of declared sizes. Apply the 256 KiB per-theme limit and image limits of 16 MiB encoded, 8192 px per side, and 64 MiB decoded. Reject unsupported formats, nested archives, scripts, executables, shared libraries, arbitrary shaders, and assets that load external resources.

Resolve names below a private staging directory. Reject absolute paths, `..`, ambiguous separators, duplicate normalized paths, symlinks, hard links and special files. Use file creation that refuses symlinks and existing entries. Validate all content before activation. Show an import summary and resolve ID collisions through explicit rename or replacement with backup. Commit validated data atomically, leaving the selected theme unchanged until the user applies it. Offer self-contained exports that flatten inheritance, plus an export preserving parent references for consumers that have those parents. Include the relevant notices and omit machine-local paths and settings.

The installed gallery, editing, validation, previews, import and export work offline. Optional sync with Niri, GTK, Qt, terminals and editors is independently opt-in for each target. Show the planned changes, back up originals, apply only supported user-level settings, and record what was written. Rollback restores the backups and detects intervening edits before overwriting them. A failed target reports its own outcome. Theme preview never writes external settings.

## JGT Studio

The in-shell Studio panel (`jgtctl studio toggle`) lists validated built-in and installed themes with family, variant and appearance. Moving selection previews a theme and shows the contrast warning count and affected roles. Enter applies the preview, C cancels it, R rolls back the last applied theme, and Escape closes the panel and cancels any preview. Apply and rollback also save `general.theme`. A stale config revision surfaces `JGT-CONFIG-004` while the engine retains its applied theme.

Same-UID IPC accepts one Studio file action at a time and returns its request number immediately. Poll `studio.file_action` in shell status for the result. `studio.import` validates JSON at an explicit absolute path and reports the theme ID. Pass `install: true` to install under a new user ID. Installation is refused once the themes directory contains 256 regular JSON files or the quota scan reaches its 512-entry limit. `studio.export` writes validated JSON to the private XDG exports directory, retaining the namespace in filenames such as `builtin-nord.json` and `user-custom.json`. Safe Mode uses the built-in theme without user theme state and disables the Studio and Settings IPC actions.

### Planned separate-process editor

- Open Studio on demand as a separate process. The gallery shows built-in and user themes, variants, provenance, style combinations, and contrast state. Offer create, duplicate, and edit, with built-ins duplicated into the user namespace for editing.
- Implement colour-token editing with accessible colour pickers and hex entry, local typography controls, spacing and radius, border, transparency, blur, shadows, and animation controls. Show effective values when capabilities or profiles clamp a request. Provide representative previews of bar, dock, launcher, focus, and status states.
- Maintain undo and redo for the editing session. Offer reset per field, section, and theme. Support import and export (import is a dry run until confirmed) and show contrast warnings with affected roles and the failing backdrop.
- Live shell preview uses the same-UID `jgt.ipc.v1` socket and length-prefixed JSON. Stage larger candidates in the bounded private theme store and pass an opaque ID and revision over IPC so the 64 KiB request cap holds. The shell owns a single temporary preview transaction with a monotonic timeout and a rollback snapshot. Tag updates with a transaction ID and generation. Discard stale updates and revert on cancellation, Studio disconnect, or expiry. Keep the committed theme as the startup selection after a shell crash.
- Require explicit confirmation to commit a live preview and a further acknowledgment for an allowed contrast warning. Invalid candidates never become effective. Cancel, failed commit, and expiry restore the prior choices. Closing Studio removes temporary state. Studio retains a local editor and validation when the shell is unavailable.
