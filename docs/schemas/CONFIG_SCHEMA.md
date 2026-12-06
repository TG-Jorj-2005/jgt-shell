# JGT Shell configuration schema v1

**Status:** the original schema is a proposal. Runtime behavior for implemented settings is described below; the theme schema `jgt.theme.v1` is in [DESIGN_SYSTEM.md](../../DESIGN_SYSTEM.md) and [ADR-0018](../adr/0018-theming.md).

This is a Draft 2020-12 proposal for the schema shipped at `config/schemas/config-v1.schema.json`. The runtime file is `config.json`. `schemaVersion` is required. All other fields are optional. `default` is an annotation for tooling. The loader validates the sparse document, applies defaults in code, merges monitor overrides, then validates the effective result. Definitions reused by monitor overrides keep absent members absent during the merge. Arrays replace whole arrays, including an explicit empty array.

## JSON Schema

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "title": "JGT Shell config.json v1",
  "type": "object",
  "required": ["schemaVersion"],
  "additionalProperties": false,
  "properties": {
    "schemaVersion": {"const": 1, "type": "integer"},
    "general": {"$ref": "#/$defs/general"},
    "profiles": {"$ref": "#/$defs/profiles"},
    "graphics": {"$ref": "#/$defs/graphics"},
    "render": {"$ref": "#/$defs/render"},
    "bar": {"$ref": "#/$defs/bar"},
    "dock": {"$ref": "#/$defs/dock"},
    "launcher": {"$ref": "#/$defs/launcher"},
    "controlCenter": {"$ref": "#/$defs/controlCenter"},
    "notifications": {"$ref": "#/$defs/notifications"},
    "media": {"$ref": "#/$defs/media"},
    "wallpaper": {"$ref": "#/$defs/wallpaper"},
    "osd": {"$ref": "#/$defs/osd"},
    "lockBridge": {"$ref": "#/$defs/lockBridge"},
    "clipboard": {"$ref": "#/$defs/clipboard"},
    "shortcuts": {"$ref": "#/$defs/shortcuts"},
    "monitors": {"$ref": "#/$defs/monitors"},
    "accessibility": {"$ref": "#/$defs/accessibility"},
    "diagnostics": {"$ref": "#/$defs/diagnostics"},
    "extensions": {"$ref": "#/$defs/extensions"}
  },
  "$defs": {
    "id": {"type": "string", "pattern": "^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$"},
    "themeId": {"type": "string", "maxLength": 80, "pattern": "^(builtin|user):[a-z0-9]+([.-][a-z0-9]+)*$"},
    "text": {"type": "string", "minLength": 1, "maxLength": 128},
    "path": {"type": "string", "minLength": 1, "maxLength": 4096},
    "argv": {
      "type": "array", "minItems": 1, "maxItems": 32,
      "prefixItems": [{"type": "string", "minLength": 1, "maxLength": 4096}],
      "items": {"type": "string", "maxLength": 4096}
    },
    "on": {"type": "boolean", "default": true},
    "off": {"type": "boolean", "default": false},
    "edge": {"enum": ["top", "bottom", "left", "right"]},
    "color": {"type": "string", "pattern": "^#[0-9a-fA-F]{6}$"},
    "level": {"enum": ["trace", "debug", "info", "warn", "error"]},
    "energy": {"enum": ["eco", "balanced", "performance"]},
    "general": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "theme": {"$ref": "#/$defs/themeId", "default": "builtin:jgt-dark"},
        "style": {"enum": ["glass", "solid", "flat", "minimal", "rounded"], "default": "glass"},
        "accentColor": {"anyOf": [{"$ref": "#/$defs/color"}, {"type": "null"}], "default": null},
        "grayscaleAppIcons": {"$ref": "#/$defs/off"},
        "grayscaleWallpaper": {"$ref": "#/$defs/off"},
        "grayscaleArtwork": {"$ref": "#/$defs/off"},
        "panelOpacity": {"type": "number", "minimum": 0.82, "maximum": 1, "default": 0.92},
        "panelRadius": {"type": "number", "minimum": 0, "maximum": 24, "default": 12},
        "shadowStrength": {"type": "number", "minimum": 0, "maximum": 0.65, "default": 0.35},
        "animationIntensity": {"type": "number", "minimum": 0, "maximum": 1.5, "default": 1},
        "locale": {"type": "string", "enum": ["system", "en", "ro"], "default": "system"},
        "batteryWarnings": {"$ref": "#/$defs/on"},
        "batteryLowPercent": {"type": "number", "minimum": 1, "maximum": 50, "default": 15},
        "batteryCriticalPercent": {"type": "number", "minimum": 1, "maximum": 30, "default": 5},
        "desktopWidgets": {
          "type": "array", "maxItems": 16, "default": [],
          "items": {
            "type": "object", "additionalProperties": false,
            "required": ["id", "kind", "anchor"],
            "properties": {
              "id": {"$ref": "#/$defs/id"},
              "kind": {"enum": ["clock", "calendar", "systemMonitor"]},
              "anchor": {"enum": ["topLeft", "topRight", "bottomLeft", "bottomRight", "center"]},
              "output": {"$ref": "#/$defs/monitorKey"},
              "offsetX": {"type": "integer", "minimum": -8192, "maximum": 8192, "default": 0},
              "offsetY": {"type": "integer", "minimum": -8192, "maximum": 8192, "default": 0},
              "enabled": {"$ref": "#/$defs/on"}
            }
          }
        }
      }
    },
    "profiles": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "graphics": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "mode": {"enum": ["auto", "lite", "balanced", "ultra", "custom"], "default": "auto"},
            "custom": {
              "type": "object", "additionalProperties": false,
              "properties": {
                "blur": {"$ref": "#/$defs/on"},
                "wallpaperTransitions": {"$ref": "#/$defs/on"},
                "dynamicPalettes": {"$ref": "#/$defs/off"},
                "textureCacheMiB": {"type": "integer", "minimum": 16, "maximum": 64, "default": 32},
                "r8AtlasMiB": {"type": "integer", "minimum": 1, "maximum": 4, "default": 2},
                "rgbaAtlasMiB": {"type": "integer", "minimum": 2, "maximum": 8, "default": 4},
                "inFlightDecodeMiB": {"type": "integer", "minimum": 24, "maximum": 96, "default": 48},
                "workers": {"type": "integer", "minimum": 2, "maximum": 4, "default": 3},
                "visualizerMaxFps": {"type": "integer", "minimum": 1, "maximum": 144, "default": 60}
              }
            }
          }
        },
        "energy": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "mode": {"$ref": "#/$defs/energy", "default": "balanced"},
            "autoSwitch": {"$ref": "#/$defs/on"},
            "onAc": {"$ref": "#/$defs/energy", "default": "balanced"},
            "onBattery": {"$ref": "#/$defs/energy", "default": "eco"}
          }
        }
      }
    },
    "graphics": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "softwareRendering": {"enum": ["notify", "refuse", "allow"], "default": "notify"},
        "eglVendor": {"enum": ["auto", "system", "mesa"], "default": "auto"}
      }
    },
    "render": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "partialRedraw": {"$ref": "#/$defs/off"}
      }
    },
    "bar": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/on"},
        "position": {"$ref": "#/$defs/edge", "default": "bottom"},
        "height": {"type": "number", "minimum": 32, "maximum": 96, "default": 40},
        "widthPercent": {"type": "number", "minimum": 30, "maximum": 100, "default": 92},
        "marginX": {"type": "number", "minimum": 0, "maximum": 400, "default": 24},
        "edgeMargin": {"type": "number", "minimum": 0, "maximum": 200, "default": 12},
        "maxWidth": {"type": "number", "minimum": 400, "maximum": 7680, "default": 1760},
        "radius": {"type": "number", "minimum": 0, "maximum": 24, "default": 9},
        "reserveSpace": {"$ref": "#/$defs/on"},
        "shadow": {"$ref": "#/$defs/on"},
        "showBranding": {"$ref": "#/$defs/on"},
        "showTray": {"$ref": "#/$defs/on"},
        "showDate": {"$ref": "#/$defs/on"},
        "showSeconds": {"$ref": "#/$defs/off"},
        "clockFormat": {"$ref": "#/$defs/text", "default": "HH:mm"},
        "dateFormat": {"$ref": "#/$defs/text", "default": "ddd d MMM"},
        "titleMaxChars": {"type": "integer", "minimum": 10, "maximum": 200, "default": 64},
        "showAppName": {"$ref": "#/$defs/on"},
        "widgetOrder": {
          "type": "array", "uniqueItems": true, "maxItems": 12,
          "items": {"enum": ["branding", "workspaces", "focusedApp", "media", "tray", "network", "bluetooth", "audio", "battery", "clock", "notifications", "power", "privacy"]},
          "default": ["branding", "workspaces", "focusedApp", "media", "tray", "network", "bluetooth", "audio", "battery", "clock", "notifications", "power"]
        }
      }
    },
    "dock": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/on"},
        "position": {"$ref": "#/$defs/edge", "default": "bottom"},
        "autoHide": {"$ref": "#/$defs/on"},
        "iconSize": {"type": "number", "minimum": 24, "maximum": 96, "default": 40},
        "hideDelayMs": {"type": "integer", "minimum": 0, "maximum": 5000, "default": 350},
        "triggerSize": {"type": "number", "minimum": 1, "maximum": 20, "default": 2},
        "showRunning": {"$ref": "#/$defs/on"},
        "groupWindows": {"$ref": "#/$defs/on"},
        "pinnedApps": {
          "type": "array", "maxItems": 128, "uniqueItems": true, "default": [],
          "items": {"type": "string", "minLength": 1, "maxLength": 255}
        }
      }
    },
    "provider": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/on"},
        "maxResults": {"type": "integer", "minimum": 1, "maximum": 20, "default": 8},
        "timeoutMs": {"type": "integer", "minimum": 10, "maximum": 2000, "default": 250}
      }
    },
    "launcher": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "width": {"type": "number", "minimum": 360, "maximum": 1200, "default": 600},
        "maxResults": {"type": "integer", "minimum": 3, "maximum": 20, "default": 8},
        "showDescriptions": {"$ref": "#/$defs/on"},
        "rememberRecent": {"$ref": "#/$defs/on"},
        "recentLimit": {"type": "integer", "minimum": 0, "maximum": 50, "default": 12},
        "terminal": {"anyOf": [{"$ref": "#/$defs/path"}, {"$ref": "#/$defs/argv"}, {"type": "null"}], "default": null},
        "providers": {
          "type": "object", "additionalProperties": false,
          "properties": {
            "applications": {"$ref": "#/$defs/provider"},
            "windows": {"$ref": "#/$defs/provider"},
            "calculator": {"$ref": "#/$defs/provider"},
            "qalc": {"$ref": "#/$defs/provider", "default": {"enabled": false}},
            "clipboard": {"$ref": "#/$defs/provider"},
            "emoji": {"$ref": "#/$defs/provider"},
            "settings": {"$ref": "#/$defs/provider"},
            "systemActions": {"$ref": "#/$defs/provider"},
            "wallpapers": {"$ref": "#/$defs/provider"}
          }
        }
      }
    },
    "nightLight": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/off"},
        "latitude": {"type": ["number", "null"], "minimum": -90, "maximum": 90, "default": null},
        "longitude": {"type": ["number", "null"], "minimum": -180, "maximum": 180, "default": null},
        "tempLowK": {"type": "integer", "minimum": 1000, "maximum": 10000, "default": 4000},
        "tempHighK": {"type": "integer", "minimum": 1000, "maximum": 10000, "default": 6500}
      }
    },
    "controlCenter": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "width": {"type": "number", "minimum": 300, "maximum": 600, "default": 380},
        "showBrightness": {"$ref": "#/$defs/on"},
        "showPowerProfile": {"$ref": "#/$defs/on"},
        "confirmPower": {"$ref": "#/$defs/on"},
        "brightnessDevice": {"anyOf": [{"$ref": "#/$defs/id"}, {"type": "null"}], "default": null},
        "quickActions": {
          "type": "array", "maxItems": 10, "uniqueItems": true,
          "items": {"enum": ["wifi", "bluetooth", "audio", "nightLight", "dnd", "lock", "suspend", "powerMenu", "shortcuts", "screenshot"]},
          "default": ["wifi", "bluetooth", "audio", "nightLight", "lock", "powerMenu"]
        },
        "nightLight": {"$ref": "#/$defs/nightLight"},
        "powerCommands": {
          "type": "object", "additionalProperties": false, "default": {},
          "properties": {
            "suspend": {"$ref": "#/$defs/argv"},
            "reboot": {"$ref": "#/$defs/argv"},
            "shutdown": {"$ref": "#/$defs/argv"},
            "logout": {"$ref": "#/$defs/argv"}
          }
        }
      }
    },
    "notifications": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "mode": {"enum": ["bridge", "server", "disabled"], "default": "bridge"},
        "output": {"type": ["string", "null"], "minLength": 1, "maxLength": 255, "default": null},
        "toasts": {"$ref": "#/$defs/on"},
        "toastTimeoutMs": {"type": "integer", "minimum": 1000, "maximum": 60000, "default": 6000},
        "criticalTimeoutMs": {"type": "integer", "minimum": 0, "maximum": 600000, "default": 0},
        "maxToasts": {"type": "integer", "minimum": 1, "maximum": 10, "default": 4},
        "doNotDisturb": {"$ref": "#/$defs/off"},
        "historyEnabled": {"$ref": "#/$defs/on"},
        "historyRetentionDays": {"type": "number", "minimum": 0, "maximum": 365, "default": 7},
        "historyMax": {"type": "integer", "minimum": 10, "maximum": 2000, "default": 200},
        "storeBodies": {"$ref": "#/$defs/off"}
      }
    },
    "media": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "showIndicator": {"$ref": "#/$defs/on"},
        "visualizerEnabled": {"$ref": "#/$defs/on"},
        "visualizerStyle": {"enum": ["history", "meter"], "default": "history"},
        "visualizerBarCount": {"type": "integer", "minimum": 16, "maximum": 32, "default": 24}
      }
    },
    "wallpaper": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/on"},
        "directory": {"anyOf": [{"$ref": "#/$defs/path"}, {"type": "null"}], "default": null},
        "path": {"anyOf": [{"$ref": "#/$defs/path"}, {"type": "null"}], "default": null},
        "intervalMinutes": {"type": "integer", "minimum": 0, "maximum": 1440, "default": 0},
        "shuffle": {"$ref": "#/$defs/on"},
        "fadeMs": {"type": "integer", "minimum": 0, "maximum": 5000, "default": 900},
        "fillMode": {"enum": ["crop", "fit"], "default": "crop"},
        "backgroundColor": {"$ref": "#/$defs/color", "default": "#080808"},
        "dynamicPalette": {"$ref": "#/$defs/off"},
        "collectionId": {"anyOf": [{"$ref": "#/$defs/id"}, {"type": "null"}], "default": null}
      }
    },
    "osd": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/off"},
        "timeoutMs": {"type": "integer", "minimum": 500, "maximum": 10000, "default": 1500},
        "width": {"type": "number", "minimum": 160, "maximum": 600, "default": 280}
      }
    },
    "lockBridge": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "command": {"$ref": "#/$defs/argv", "default": ["swaylock"]}
      }
    },
    "clipboard": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/off"},
        "persist": {"$ref": "#/$defs/off"},
        "images": {"$ref": "#/$defs/off"},
        "maxEntries": {"type": "integer", "minimum": 1, "maximum": 100, "default": 100},
        "maxTextBytes": {"type": "integer", "minimum": 1, "maximum": 1048576, "default": 1048576},
        "maxImageBytes": {"type": "integer", "minimum": 1, "maximum": 8388608, "default": 8388608},
        "maxTotalBytes": {"type": "integer", "minimum": 1, "maximum": 67108864, "default": 16777216}
      }
    },
    "chord": {
      "type": "string", "maxLength": 128,
      "pattern": "^(?:|(?:(?:Mod|Super|Ctrl|Alt|Shift|ISO_Level3_Shift|ISO_Level5_Shift)\\+)*[A-Za-z0-9_]+)$"
    },
    "shortcuts": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "launcher": {"$ref": "#/$defs/chord", "default": "Mod+D"},
        "dock": {"$ref": "#/$defs/chord", "default": "Mod+A"},
        "notifications": {"$ref": "#/$defs/chord", "default": ""},
        "doNotDisturb": {"$ref": "#/$defs/chord", "default": ""},
        "controlCenter": {"$ref": "#/$defs/chord", "default": "Mod+Shift+A"},
        "clipboard": {"$ref": "#/$defs/chord", "default": ""},
        "emoji": {"$ref": "#/$defs/chord", "default": ""},
        "studio": {"$ref": "#/$defs/chord", "default": ""},
        "powerMenu": {"$ref": "#/$defs/chord", "default": "Mod+X"},
        "settings": {"$ref": "#/$defs/chord", "default": "Mod+Comma"},
        "lock": {"$ref": "#/$defs/chord", "default": ""},
        "overview": {"$ref": "#/$defs/chord", "default": ""},
        "wallpaperNext": {"$ref": "#/$defs/chord", "default": "Mod+Shift+W"},
        "writeNiriInclude": {"$ref": "#/$defs/off"}
      }
    },
    "monitorKey": {"type": "string", "minLength": 1, "maxLength": 512},
    "monitors": {
      "type": "object", "maxProperties": 64, "default": {},
      "propertyNames": {"$ref": "#/$defs/monitorKey"},
      "additionalProperties": {
        "type": "object", "additionalProperties": false,
        "properties": {
          "bar": {"$ref": "#/$defs/bar"},
          "dock": {"$ref": "#/$defs/dock"},
          "wallpaper": {"$ref": "#/$defs/wallpaper"}
        }
      }
    },
    "accessibility": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "animations": {"$ref": "#/$defs/on"},
        "reduceMotion": {"$ref": "#/$defs/off"},
        "textScale": {"type": "number", "minimum": 0.75, "maximum": 2, "default": 1},
        "highContrast": {"$ref": "#/$defs/off"}
      }
    },
    "diagnostics": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "logLevel": {"$ref": "#/$defs/level", "default": "info"},
        "moduleLevels": {
          "type": "object", "maxProperties": 32, "default": {},
          "propertyNames": {"$ref": "#/$defs/id"},
          "additionalProperties": {"$ref": "#/$defs/level"}
        }
      }
    },
    "extensions": {
      "type": "object", "additionalProperties": false,
      "properties": {
        "enabled": {"$ref": "#/$defs/on"},
        "declarativePacks": {
          "type": "array", "uniqueItems": true, "maxItems": 32,
          "items": {"$ref": "#/$defs/id"}, "default": []
        },
        "launcherActions": {
          "type": "array", "maxItems": 32, "default": [],
          "items": {
            "type": "object", "additionalProperties": false,
            "required": ["id", "label", "argv"],
            "properties": {
              "id": {"$ref": "#/$defs/id"},
              "label": {"$ref": "#/$defs/text"},
              "argv": {"$ref": "#/$defs/argv"}
            }
          }
        }
      }
    }
  }
}
```

## Defaults, limits, and runtime validation

T6a parses and validates `bar.enabled`, `position`, `height`, `widthPercent`, `marginX`, `edgeMargin`, `maxWidth`, `radius`, `reserveSpace`, `showDate`, `showSeconds` and `widgetOrder`. The shell applies enabled state, top/bottom position, height, reservation and widget settings. Floating width, margins and radius are reserved for later layout work. The bar displays the capture indicator when `privacy` appears in `widgetOrder`.

T6a parses and validates `dock.enabled`, `position`, `autoHide`, `iconSize`, `hideDelayMs`, `triggerSize`, `showRunning`, `groupWindows` and `pinnedApps`. T6c uses `autoHide`, `hideDelayMs` and `triggerSize` for the per-output reveal zone. The dock uses enabled state, position, pins and `showRunning`. Each `monitors` entry accepts sparse overrides of the supported bar, dock and wallpaper members. Each key is 1–512 UTF-8 bytes and the map permits 64 entries. Arrays replace as a unit, including an explicit empty array. An explicit null wallpaper path clears an inherited static image. The static wallpaper renderer accepts `backgroundColor` as an alias for `color`.

T6c uses `wallpaper.path` for a static image and `wallpaper.directory` for an absolute local gallery root. Rotation is off at `intervalMinutes: 0`. Positive values schedule independent rotation per output. Run `jgtctl wallpaper gallery`, `jgtctl wallpaper next` or `jgtctl wallpaper set PATH` for the focused output. `PATH` accepts a file name or an absolute path directly within that output's gallery. `wallpaper set` acknowledges queuing after lexical validation. The worker checks file type, size and symlink restrictions before decoding. Status reports `wallpaper_selection` and the opaque `wallpaper_id`, which advances after a successful commit. Selections last for the shell session.

T6c uses `notifications.output` as the connector for native toasts, or the focused output when unset. `notifications.toasts` enables native toasts and `notifications.doNotDisturb` sets initial server DND. Critical toasts bypass DND. Native toasts stack up to four and timed cards disappear within four seconds or at the earlier client deadline. Sticky cards remain until the notification is closed or acted on. The bar widget or `jgtctl notifications toggle` opens the center. The bridge exposes dismissal when supported and indicates when local history is unavailable.

- Theme IDs use `builtin:<id>` or `user:<id>`. The default is `builtin:jgt-dark`. Native starts with the fields' annotated defaults except where a runtime default is specified here. An omitted object is equivalent to an empty object, including monitor subobjects before inheritance. `qalc` starts disabled even if its provider object only sets a timeout. Other implemented built-in providers are enabled by default subject to backend availability. The clipboard provider requires enabled history and a supported backend.
- With a software renderer, `graphics.softwareRendering = notify` runs in forced Lite and reports JGT-GPU-005 with an indicator. `refuse` exits with an actionable report. `allow` is for tests and CI.
- `graphics.eglVendor` defaults to `auto`, which pins Mesa when the compositor's linux-dmabuf v4+ main device maps to an allowlisted Mesa driver. `mesa` permits other identified drivers except proprietary NVIDIA drivers. Either policy leaves EGL selection to the system if the driver cannot be identified, the Mesa vendor manifest is unavailable, or the user's environment sets a vendor or PRIME override. `system` always uses EGL's system selection. Product children inherit no Mesa pin. [ADR-0016](../adr/0016-gpu-selection.md)
- `render.partialRedraw` stays off until Phase 3 shows pixel equivalence and a measured benefit. [ADR-0004](../adr/0004-renderer.md)
- Profile budgets must match [PERFORMANCE.md](../../PERFORMANCE.md): Lite/Balanced/Ultra textures 16/32/64 MiB, atlas 1+2 / 2+4 / 4+8 MiB, in-flight decode 24/48/96 MiB, worker caps 2/3/4, clipboard total 16/32/64 MiB. `custom` values are clamped to the Ultra caps.
- Writes: every JGT writer holds `flock` on `<config dir>/.lock`, commits only if the on-disk hash equals its base hash, and otherwise fails with JGT-CONFIG-004. A version becomes last-known-good only after it validated, applied and the shell stayed healthy for 10 s.
- Config is limited to 1 MiB prior to parsing. Proposed SAX nesting limit is 32 for arrays and objects. Require UTF-8 JSON with unique member names, finite representable numbers, and no NUL inside strings. Reject unknown core keys with JSON pointer and diagnostic code. Future schema versions require a supported reader and are preserved unchanged. Reject unrecognized extension structures and validate referenced packs separately under their versioned schemas.
- `bar.height` is thickness. `widthPercent`, `marginX`, and `maxWidth` apply along the bar axis. Geometry uses Wayland logical units. Top/bottom are available in v1 and sides in Phase 6 layouts. Before the side layout is supported, report the capability limitation and use bottom without rewriting the requested edge. `widgetOrder` enumerates displayed widgets and `show*`/capabilities may suppress them. The 12-widget limit supports a customizable choice among 13 types.
- `graphics.mode=auto` uses Lite when MemTotal is below 6 GiB, the renderer is software, or max texture size is below 4096. Otherwise it uses Balanced. Explicit profile selection never overrides hard resource limits. Custom settings are used in Custom mode, using Balanced defaults for omitted values. ADR profiles retain the 16/32/64 MiB texture caches, 1+2/2+4/4+8 MiB R8/RGBA atlases, and 2/3/4 workers. Lite uses no blur or wallpaper transitions and caps animation duration at 150 ms and visualizer at 30 fps. Balanced allows blur, SDF shadows and crossfades. Ultra permits dynamic palettes. No new timers are needed for hidden content.
- Energy follows AC/Battery when `autoSwitch` and the power source is known. Otherwise use `mode`. Eco suppresses visualizer and clock seconds by default, reduces motion, applies a 60 fps animation cap and multiplies background refresh intervals by four. Performance is display-paced. Reduced-motion requests and graphics/backend limits win when more restrictive. These are shell policies. Only an explicit Control Center action changes the system power profile.
- Use the documented subset of Qt-style clock tokens (`H`, `HH`, `h`, `hh`, `m`, `mm`, `s`, `ss`, `AP`, `ap`; date `d`, `dd`, `ddd`, `dddd`, `M`, `MM`, `MMM`, `MMMM`, `yy`, `yyyy`, plus single-quoted literals and separators). Reject invalid or unsupported syntax with its pointer. `showSeconds` adds seconds to the stock format, and energy policy suppresses seconds in the effective rendering even with a custom format. `general.locale=system` resolves through locale environment with English fallback. Visible focus is always provided.
- A null `wallpaper.directory` leaves the T6c gallery unconfigured. The planned collection model uses the resolved home-relative `Pictures/Wallpapers` directory for parity, with named collections and favorites in JGT data. An unreadable gallery retains the current background and reports unavailable. Statically rendered wallpapers use the ADR shm path. A zero fade disables planned transitions.
- `notifications.mode=server` requires explicit consent during a native settings operation or explicit review of imported config. Acquisition uses `DO_NOT_QUEUE` and never uses `REPLACE_EXISTING`. Default bridge follows mako for DND when supported; the configured DND value is the JGT preference for a native backend. `historyRetentionDays=0` disables time pruning while retaining the count bound. Zero critical timeout is sticky. A timed normal toast with client timeout above zero uses at least 1500 ms and remains subject to a bounded native timer. Native default body persistence is off, and locked presentation is suppressed. An occupied name is a degraded state, with bridge capability if available.
- Verify battery critical ≤ low, night-light low ≤ high, and both coordinates present when night light is enabled. Missing night-light executable or unsupported gamma is a capability failure. No implicit geolocation. Clipboard persistence requires the clipboard manager enabled. Evict old entries by count and aggregate byte budget even when each entry fits its cap. Reject a single entry that exceeds either its type limit or the aggregate cap. Enforce the secret-MIME rule before buffering or indexing. `rememberRecent=false` disables future recent capture and use in ranking.
- Typed native session actions are used when no override is present. `lockBridge.command` defaults to `["swaylock"]`. JGT spawns it as its own child and appends `--ready-fd <n>`; `-f`/`--daemonize` is rejected, because readiness must come from the child (no readiness within 3 s or an early exit is JGT-SEC-002). The existing `niri-lock` helper can remain the binding during migration. The shell config cannot activate an independent locker. `confirmPower=false` preserves the old direct menu preference where supported. Destructive or privileged actions invoked through a launcher provider still require confirmation. Terminal `null` permits native terminal resolution or a clear unavailable error.
- Treat argv-bearing fields and terminal executables as executable configuration. Review explicitly at installation/import and before activating changed executable fields from an untrusted file. User-defined launcher actions require explicit activation and confirmation where their intent is unclassified, privileged or destructive. Use direct argv, validated executable resolution under the session account, and typed errors. No shell interpolation, no credential-bearing arguments in diagnostics, and no execution during validation, import preview, or config inspection. `--no-extensions` disables extension execution/config activation regardless of the document.
- Resolve niri keys by make/model/serial, replacing literal `|` in components with `_` and trimming leading and trailing separators for legacy compatibility. Use connector for no EDID and qualify missing serial or duplicate identity by connector. Remember ambiguous bases for the lifetime of the running shell. Use literal dictionary keys, including dots. An exact connected key inherits base values with its own overrides. Preserve disconnected keys in configuration. Wayland is authoritative for connected outputs. Shell status exposes the connector and key kind only.
- Validate shortcut syntax against the typed registry and compositor's effective modifier/key semantics. Reject repeated modifiers and canonical duplicate JGT bindings at generation time, and report conflicts with existing bindings before activation. Empty keeps the existing compositor binding. `writeNiriInclude` is off until explicitly enabled after review. Stage a JGT-owned include and never rewrite the main niri file or legacy include. Validate unique IDs for widget instances and launcher actions, and reject reserved or unknown actions. Keep explicit unsupported/future capabilities inactive with diagnostics.
- Diagnostic pointers escape members per JSON Pointer. Report schema and semantic errors with a stable `JGT-CONFIG-*` code and redacted descriptions. Window titles, clipboard content, notification summaries and bodies, and credentials never enter logs, exports or support bundles at any level; there is no setting that enables them ([ADR-0011](../adr/0011-diagnostics.md)). State and config permissions should be private to the session user.

## Complete example

The example uses a sparse override for a fictional monitor key. It demonstrates a complete document with every top-level section. Paths and IDs are illustrative.

```json
{
  "schemaVersion": 1,
  "general": {
    "theme": "builtin:catppuccin-mocha",
    "style": "glass",
    "accentColor": null,
    "grayscaleAppIcons": false,
    "grayscaleWallpaper": false,
    "grayscaleArtwork": false,
    "panelOpacity": 0.92,
    "panelRadius": 12,
    "shadowStrength": 0.35,
    "animationIntensity": 1,
    "locale": "system",
    "batteryWarnings": true,
    "batteryLowPercent": 15,
    "batteryCriticalPercent": 5,
    "desktopWidgets": []
  },
  "profiles": {
    "graphics": {
      "mode": "auto",
      "custom": {
        "blur": true,
        "wallpaperTransitions": true,
        "dynamicPalettes": false,
        "textureCacheMiB": 32,
        "r8AtlasMiB": 2,
        "rgbaAtlasMiB": 4,
        "inFlightDecodeMiB": 48,
        "workers": 3,
        "visualizerMaxFps": 60
      }
    },
    "energy": {"mode": "balanced", "autoSwitch": true, "onAc": "balanced", "onBattery": "eco"}
  },
  "graphics": {"softwareRendering": "notify", "eglVendor": "auto"},
  "render": {"partialRedraw": false},
  "bar": {
    "enabled": true,
    "position": "bottom",
    "height": 40,
    "widthPercent": 92,
    "marginX": 24,
    "edgeMargin": 12,
    "maxWidth": 1760,
    "radius": 9,
    "reserveSpace": true,
    "shadow": true,
    "showBranding": true,
    "showTray": true,
    "showDate": true,
    "showSeconds": false,
    "clockFormat": "HH:mm",
    "dateFormat": "ddd d MMM",
    "titleMaxChars": 64,
    "showAppName": true,
    "widgetOrder": ["branding", "workspaces", "focusedApp", "tray", "network", "audio", "battery", "clock", "notifications", "privacy", "power"]
  },
  "dock": {
    "enabled": true,
    "position": "bottom",
    "autoHide": true,
    "iconSize": 40,
    "hideDelayMs": 350,
    "triggerSize": 2,
    "showRunning": true,
    "groupWindows": true,
    "pinnedApps": ["org.gnome.Nautilus.desktop"]
  },
  "launcher": {
    "width": 600,
    "maxResults": 8,
    "showDescriptions": true,
    "rememberRecent": true,
    "recentLimit": 12,
    "terminal": null,
    "providers": {
      "applications": {"enabled": true, "maxResults": 8, "timeoutMs": 250},
      "windows": {"enabled": true},
      "calculator": {"enabled": true},
      "qalc": {"enabled": false},
      "clipboard": {"enabled": true},
      "emoji": {"enabled": true},
      "settings": {"enabled": true},
      "systemActions": {"enabled": true},
      "wallpapers": {"enabled": true}
    }
  },
  "controlCenter": {
    "width": 380,
    "showBrightness": true,
    "showPowerProfile": true,
    "confirmPower": true,
    "brightnessDevice": null,
    "quickActions": ["wifi", "bluetooth", "audio", "nightLight", "lock", "powerMenu"],
    "nightLight": {"enabled": false, "latitude": null, "longitude": null, "tempLowK": 4000, "tempHighK": 6500},
    "powerCommands": {}
  },
  "notifications": {
    "mode": "bridge",
    "toasts": true,
    "toastTimeoutMs": 6000,
    "criticalTimeoutMs": 0,
    "maxToasts": 4,
    "doNotDisturb": false,
    "historyEnabled": true,
    "historyRetentionDays": 7,
    "historyMax": 200,
    "storeBodies": false
  },
  "media": {"showIndicator": true, "visualizerEnabled": true, "visualizerStyle": "history", "visualizerBarCount": 24},
  "wallpaper": {
    "enabled": true,
    "directory": "~/Pictures/Wallpapers",
    "intervalMinutes": 30,
    "shuffle": true,
    "fadeMs": 900,
    "fillMode": "crop",
    "backgroundColor": "#080808",
    "dynamicPalette": false,
    "collectionId": null
  },
  "osd": {"enabled": false, "timeoutMs": 1500, "width": 280},
  "lockBridge": {"command": ["swaylock"]},
  "clipboard": {"enabled": false, "persist": false, "maxEntries": 100, "maxTextBytes": 1048576, "maxImageBytes": 8388608, "maxTotalBytes": 16777216},
  "shortcuts": {
    "launcher": "Mod+D",
    "dock": "Mod+A",
    "notifications": "",
    "doNotDisturb": "",
    "controlCenter": "Mod+Shift+A",
    "powerMenu": "Mod+X",
    "settings": "Mod+Comma",
    "lock": "",
    "overview": "",
    "wallpaperNext": "Mod+Shift+W",
    "writeNiriInclude": false
  },
  "monitors": {
    "Example|Display.v2|Serial-1": {
      "bar": {"position": "top", "height": 44, "widgetOrder": ["workspaces", "focusedApp", "clock", "privacy"]},
      "dock": {"autoHide": true},
      "wallpaper": {"shuffle": false}
    }
  },
  "accessibility": {"animations": true, "reduceMotion": false, "textScale": 1, "highContrast": false},
  "diagnostics": {"logLevel": "info", "moduleLevels": {}},
  "extensions": {"enabled": true, "declarativePacks": [], "launcherActions": []}
}
```

## XDG storage and durability

| Root | Fallback | Contents under `jgt-shell/` |
|---|---|---|
| `$XDG_CONFIG_HOME` | `~/.config` | `config.json`, optional explicit local policy and staged JGT include |
| `$XDG_STATE_HOME` | `~/.local/state` | `backups/` retaining five previous configs, last-known-good, invalid originals, logs, recent applications, wallpaper rotation, notification history and opt-in clipboard history |
| `$XDG_CACHE_HOME` | `~/.cache` | Rebuildable bounded thumbnails and caches |
| `$XDG_DATA_HOME` | `~/.local/share` | User themes, declarative packs, wallpaper collections and favorites |
| `$XDG_RUNTIME_DIR` | No insecure fallback | `ipc.sock` in the user-owned `0700` directory, socket `0600`; private transient files as needed |

Resolve unset, empty and non-absolute XDG path variables through standard fallbacks. If a valid private runtime directory is unavailable, report IPC unavailable and keep offline commands usable. An explicitly installed niri include is JGT-owned and distinct from the original includes. Schemas ship with the installation.

Validate candidates before activation. On a committed write, use an exclusive temp file in the same directory, `fsync` it, rename and `fsync` the directory. Serialize cooperating writers and compare the expected current revision before replacing; report a conflict if it changed after preview. Keep backups private and rotate them only after a committed transaction. If a directory sync fails after rename, report uncertain durability and reconcile against the current on-disk state before retrying. On external invalid input, keep the live last-known-good and preserve an exact copy under `config.json.invalid-<UTC>` in private state, subject to successful storage. Never destroy the only invalid original. On startup prefer a validated last-known-good, otherwise an explicit safe default state. Version migrations are pure functions and run only on a candidate until commit.

## Legacy migration

Authoritative legacy values are the defaults and normalization in `config/UserConfig.qml:18`, `config/UserConfig.qml:205`, effective profile merge in `config/MonitorProfiles.qml:19`, and path defaults in `config/Constants.qml:10`. The following table records every declared field. In the source-default column, `true`/`false` are Booleans and `""` is the empty string. Read the actual legacy configuration if present. Defaults fill missing or invalid values according to the legacy normalizer when building the candidate.

| Legacy key | QML default | Native target or result |
|---|---|---|
| `version` | `2` | Source format marker. Missing uses legacy defaults. Explicit unsupported versions fail with migration diagnostics. Output uses `schemaVersion: 1`. |
| `appearance.accentColor` | `#829DA3` | `general.accentColor` |
| `appearance.grayscaleAppIcons` | `true` | `general.grayscaleAppIcons` |
| `appearance.grayscaleWallpaper` | `true` | `general.grayscaleWallpaper` |
| `appearance.grayscaleArtwork` | `true` | `general.grayscaleArtwork` |
| `appearance.animations` | `true` | `accessibility.animations` |
| `appearance.reduceMotion` | `false` | `accessibility.reduceMotion` |
| `appearance.glassEnabled` | `true` | `general.style`, `glass` when true and `solid` when false |
| `appearance.panelOpacity` | `0.92` | `general.panelOpacity` |
| `appearance.panelRadius` | `12` | `general.panelRadius` |
| `appearance.shadowStrength` | `0.35` | `general.shadowStrength` |
| `appearance.animationIntensity` | `1.0` | `general.animationIntensity` |
| `appearance.barShadow` | `true` | `bar.shadow`, globally |
| `bar.enabled` | `true` | `bar.enabled` |
| `bar.height` | `40` | `bar.height` |
| `bar.widthPercent` | `92` | `bar.widthPercent` |
| `bar.marginX` | `24` | `bar.marginX` |
| `bar.marginBottom` | `12` | `bar.edgeMargin`, bottom position |
| `bar.maxWidth` | `1760` | `bar.maxWidth` |
| `bar.radius` | `9` | `bar.radius` |
| `bar.reserveSpace` | `true` | `bar.reserveSpace` |
| `bar.showBranding` | `true` | `bar.showBranding` |
| `bar.showTray` | `true` | `bar.showTray` |
| `bar.showDate` | `true` | `bar.showDate` |
| `bar.showSeconds` | `false` | `bar.showSeconds`, subject to energy policy |
| `bar.clockFormat` | `HH:mm` | `bar.clockFormat`. Report unsupported tokens and offer the native default for review. |
| `bar.dateFormat` | `ddd d MMM` | `bar.dateFormat`. Same validation as clock format. |
| `bar.titleMaxChars` | `64` | `bar.titleMaxChars` |
| `bar.showAppName` | `true` | `bar.showAppName` |
| `dock.enabled` | `true` | `dock.enabled` |
| `dock.autoHide` | `true` | `dock.autoHide` |
| `dock.iconSize` | `40` | `dock.iconSize` |
| `dock.hideDelay` | `350` ms | `dock.hideDelayMs` |
| `dock.triggerHeight` | `2` | `dock.triggerSize`, on bottom edge |
| `dock.showRunning` | `true` | `dock.showRunning` |
| `dock.favorites` | `Alacritty.desktop`, `org.gnome.Nautilus.desktop`, `org.mozilla.firefox.desktop`, `org.gnome.TextEditor.desktop`, `niri-monochrome-settings.desktop` | `dock.pinnedApps`, preserve IDs and order, dedupe exact duplicates with a report. Retain missing entries as unresolved. Replacing the legacy Settings pin with a JGT entry requires an explicit reviewed choice. |
| `launcher.width` | `600` | `launcher.width` |
| `launcher.maxResults` | `8` | `launcher.maxResults` |
| `launcher.showDescriptions` | `true` | `launcher.showDescriptions` |
| `launcher.rememberRecent` | `true` | `launcher.rememberRecent` |
| `launcher.recentLimit` | `12` | `launcher.recentLimit` |
| `launcher.terminal` | `alacritty` | `launcher.terminal` after executable review, or null until reviewed |
| `controlCenter.width` | `380` | `controlCenter.width` |
| `controlCenter.showBrightness` | `true` | `controlCenter.showBrightness` |
| `controlCenter.showPowerProfile` | `true` | `controlCenter.showPowerProfile` |
| `controlCenter.confirmPower` | `true` | `controlCenter.confirmPower`; launcher confirmation still applies |
| `notifications.server` | `true` | Report prior request. Candidate uses `notifications.mode=bridge`. |
| `notifications.shellServerApproved` | `false` | Report legacy consent as informational. Native server opt-in is separate. |
| `notifications.toasts` | `true` | `notifications.toasts` |
| `notifications.toastTimeout` | `6000` ms | `notifications.toastTimeoutMs` |
| `notifications.criticalTimeout` | `0` ms | `notifications.criticalTimeoutMs`, preserve sticky zero |
| `notifications.maxToasts` | `4` | `notifications.maxToasts` |
| `notifications.doNotDisturb` | `false` | `notifications.doNotDisturb`; no bridge mode mutation during import |
| `notifications.historyEnabled` | `true` | `notifications.historyEnabled`; existing history stays at source |
| `notifications.historyRetentionDays` | `7` | `notifications.historyRetentionDays`, retain zero semantics |
| `notifications.historyMax` | `200` | `notifications.historyMax` |
| `notifications.storeBodies` | `true` | `notifications.storeBodies`; preserve explicitly saved value after privacy review. Otherwise use native `false` and report. Exclude all existing bodies. |
| `wallpaper.enabled` | `true` | `wallpaper.enabled` |
| `wallpaper.directory` | resolved home + `/Pictures/Wallpapers` | `wallpaper.directory`. Encode the default as null; preserve a validated explicitly set local path. |
| `wallpaper.interval` | `30` min | `wallpaper.intervalMinutes` |
| `wallpaper.shuffle` | `true` | `wallpaper.shuffle` |
| `wallpaper.fade` | `900` ms | `wallpaper.fadeMs` |
| `wallpaper.fillMode` | `crop` | `wallpaper.fillMode` |
| `media.showIndicator` | `true` | `media.showIndicator` |
| `media.visualizerEnabled` | `true` | `media.visualizerEnabled`, subject to effective energy/graphics policy |
| `media.visualizerStyle` | `history` | `media.visualizerStyle` |
| `media.visualizerBarCount` | `24` | `media.visualizerBarCount` |
| `osd.enabled` | `false` | `osd.enabled`; enabling is independent of existing Fn bindings |
| `osd.timeout` | `1500` ms | `osd.timeoutMs` |
| `osd.width` | `280` | `osd.width` |
| `nightLight.enabled` | `false` | `controlCenter.nightLight.enabled`; defer a true value if parameters cannot validate |
| `nightLight.latitude` | `44.4` | `controlCenter.nightLight.latitude`. Import effective value for an enabled legacy feature or explicit coordinate. Otherwise use null. |
| `nightLight.longitude` | `26.1` | `controlCenter.nightLight.longitude`, same rule as latitude |
| `nightLight.tempLow` | `4000` K | `controlCenter.nightLight.tempLowK` |
| `nightLight.tempHigh` | `6500` K | `controlCenter.nightLight.tempHighK`; report reversed temperature pair |
| `shortcuts.launcher` | `Mod+D` | `shortcuts.launcher` |
| `shortcuts.dock` | `Mod+A` | `shortcuts.dock` |
| `shortcuts.notifications` | `""` | `shortcuts.notifications` |
| `shortcuts.doNotDisturb` | `""` | `shortcuts.doNotDisturb` |
| `shortcuts.controlCenter` | `Mod+Shift+A` | `shortcuts.controlCenter` |
| `shortcuts.powerMenu` | `Mod+X` | `shortcuts.powerMenu` |
| `shortcuts.settings` | `Mod+Comma` | `shortcuts.settings` |
| `shortcuts.lock` | `""` | `shortcuts.lock`, inactive until generated binding is approved |
| `shortcuts.overview` | `""` | `shortcuts.overview` |
| `shortcuts.wallpaperNext` | `Mod+Shift+W` | `shortcuts.wallpaperNext` |
| `shortcuts.writeNiriInclude` | `true` | Candidate keeps `shortcuts.writeNiriInclude=false`; report prior preference and explicit installation step |
| `security.useShellLock` | `false` | Report prior preference. Keep external lock through Phase 9 gate. |
| `security.systemLockCommand` | `["swaylock","-f"]` | `lockBridge.command` after argv review; `-f`/`--daemonize` is dropped and reported, because JGT uses `--ready-fd` |
| `security.lockClockFormat` | `HH:mm` | Report as deferred for a future native locker schema |
| `security.lockDateFormat` | `dddd, d MMMM yyyy` | Same deferred handling |
| `security.maxFailuresBeforeDelay` | `3` | Same deferred handling |
| `security.failureDelayMs` | `2000` ms | Same deferred handling |
| `security.showBattery` | `true` | Same deferred handling |
| `system.brightnessDevice` | `""` | `controlCenter.brightnessDevice`; empty → null for automatic selection |
| `system.logLevel` | `info` | `diagnostics.logLevel` |
| `system.batteryLowPercent` | `15` | `general.batteryLowPercent` |
| `system.batteryCriticalPercent` | `5` | `general.batteryCriticalPercent` after the legacy clamp to low threshold |
| `system.batteryWarnings` | `true` | `general.batteryWarnings` |
| `system.suspendCommand` | `["systemctl","suspend"]` | Known default → typed native action; nondefault candidate `controlCenter.powerCommands.suspend` requires argv review |
| `system.rebootCommand` | `["systemctl","reboot"]` | Known default → typed native action; nondefault candidate `controlCenter.powerCommands.reboot` requires argv review |
| `system.shutdownCommand` | `["systemctl","poweroff"]` | Known default → typed native action; nondefault candidate `controlCenter.powerCommands.shutdown` requires argv review |
| `system.logoutCommand` | `["niri","msg","action","quit","--skip-confirmation"]` | Known default → typed niri action after UI policy; nondefault candidate `controlCenter.powerCommands.logout` requires argv review |
| `monitors` | `{}` | `monitors`; preserve literal identity keys |
| `monitors.<key>.bar.*` | Inherits base | Apply each listed `bar` mapping to explicitly present override members only. |
| `monitors.<key>.dock.*` | Inherits base | Apply each listed `dock` mapping to explicitly present override members only. |
| `monitors.<key>.wallpaper.*` | Inherits base | Apply each listed `wallpaper` mapping to explicitly present override members only. |

Use the stock bottom positions for imported bar and dock. Offer Monochrome selection if installed. Warn when the optional theme is unavailable and keep the mapped appearance overrides. Unmapped fields use native defaults. Use presence tracking so a nested default never becomes an override. Compare each legacy effective monitor profile with the converted effective profile and report differences, including anomalous source data. For newly integer-only fields, round in-range nonnegative legacy fractions to the nearest integer, ties upward, and report the conversion. Preserve supported legacy numeric clamps and enum fallbacks in the adapter. If a valid legacy list or string exceeds native limits, report the affected pointer and require a reviewed resolution before commit. Unknown keys are reported by pointer without raw values and retained in the original file. Never pass an unknown key through to native settings or an extension.

## Task 3 settings and migration

`settingsSchema()` describes the settings currently loaded into `ConfigSnapshot`. `SettingsModel::get` reads the last committed value, including any override for the exact monitor key. `set` validates and stages an edit. `apply` validates the complete candidate and passes the original revision to `ConfigStore`; the immutable snapshot changes after a successful write. `revert` discards pending edits. An invalid active document requires recovery before opening a model. Unknown fields accepted by the runtime validator carry through on save.

`jgtctl shortcuts export` emits a standalone `binds` block to standard output. Save its output to a chosen file to include from niri. Empty strings omit bindings. The registry accepts a subset of XKB key names and detects case-insensitive duplicates, modifier order aliases, Mod/Super under the default Mod assignment, Ctrl+Alt virtual-terminal and recovery chords, and the default niri quit chord. Compositor-specific Mod assignments and conflicts with external bindings need separate review. The generated commands dispatch fixed IPC methods, whose owning shell modules must register handlers. Legacy `writeNiriInclude` does not enable writes.

`jgtctl migrate --from DIRECTORY [--apply]` reads only `DIRECTORY/config.json`. It accepts a missing version marker or integer version 2, up to 1 MiB, 32 levels and 16,384 JSON values. The format and source keys come from `config/UserConfig.qml:18,205,269` and `config/MonitorProfiles.qml:19`, as recorded in the [Task 1 audit](../reports/evidence/task-01/raw/peer-codex-qml-audit.md). Tests use synthetic fixtures.

The current mapping covers supported bar geometry and flags, dock behavior and pins, reduced motion, supported legacy shortcuts, and present bar and dock monitor overrides. The preview reports unmapped fields and conversions such as duplicate-pin removal and integer delay rounding. Monitor identities and raw values are omitted from the report. Wallpaper collections, executable settings and legacy consent require separate native configuration. Applying merges supported fields into a valid JGT document, retaining unrelated settings. Overlapping trees, shared configuration files and invalid candidates are rejected. Replacing an existing document creates a private `config.json.backup-<UTC timestamp>-<nanoseconds>` beside it before atomic replacement.

## Preview, apply, export and acceptance (release proposal)

1. `jgtctl config import --from niri-monochrome` (a dry run by default; `--dry-run` may be given explicitly) reads `$XDG_CONFIG_HOME/niri-monochrome/config.json` with the standard fallback, or a separately supplied source file. Reject malformed, oversized, duplicate-key, or unsupported-version input. If the default source file is missing, report that explicitly; generating a defaults-only candidate requires an explicit selection. Preview runs offline and writes nothing, including backups, includes, temporary files, or state. It must not probe executable commands by running them, initiate D-Bus ownership, or launch a shell.
2. Emit a redacted report with source format, candidate revision or digest, normalized pointers, defaults, unsupported or deferred fields, review-required executable fields, target diff, and capability assumptions. Print raw values only to an explicitly requested private config output, with no credentials or runtime history. Effective mode remains bridge, external lock remains selected, and automatic include writing stays disabled. On a target with existing settings, show collisions and the chosen import scope before apply.
3. Commit only via an explicit `--apply` to a JGT destination after resolving reported conflicts and marking reviewed opt-ins. Re-read and compare source and target revisions before applying the candidate to prevent stale previews. The importer never modifies `~/.config/quickshell/niri-monochrome`, the original niri-monochrome XDG config/state, the legacy niri includes or any theme asset. A separate explicit binding installation can write the JGT-owned include only.
4. `jgtctl config export` emits validated v1 JSON offline. Portable export by default reports machine-specific paths, monitor identities and executable fields it omits, then emits a valid document. A deliberately selected full settings export can preserve those config values at a private destination. Neither form exports runtime history, credentials, window titles, wallpaper image bytes or dependent theme/collection assets. The report identifies any referenced assets needed for an equivalent reimport.
5. Acceptance in private XDG directories covers the full example and minimal `{"schemaVersion":1}`, misspelled/duplicate keys, future version, depth and size caps, renderer disabled, malformed legacy input, all mapped defaults and nondefaults, empty array replacements, dotted and twin monitor keys, failed temp write or rename, and backup rollback. Assert that source hashes remain identical after dry-run and commit, that dry-run creates zero files, that import never grants server/locker/binding consent, and that eligible settings round-trip through a full export. Use independent Draft 2020-12 validation plus semantic fixtures before publishing the shipped schema.
