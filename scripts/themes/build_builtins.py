#!/usr/bin/env python3
"""Build the checked-in JGT themes from their local, pinned palette data."""

import argparse
from colorsys import rgb_to_hls
from itertools import combinations, product
import json
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[2]
BUILTINS = ROOT / "themes/builtin"
DEFAULT_GROUPS = ("typography", "spacing", "geometry", "border", "opacity",
                  "effects", "motion", "interaction")
SURFACES = ("background", "surface", "raised")
STATUSES = ("info", "success", "warning", "danger")
TEXT = ("text", "textMuted")
UI = ("border", "focus", "accent", "selection", *STATUSES)
MIX_STEPS = 50
MAX_HUE_SHIFT = 15
MIN_STATUS_SEPARATION = 20
NEUTRAL = {"black": "#000000", "white": "#ffffff"}


class Mix(NamedTuple):
    step: int
    value: str
    channels: tuple
    target: str


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def rgb(hex_colour):
    return tuple(int(hex_colour[i:i + 2], 16) / 255 for i in (1, 3, 5))


def over(foreground, background, opacity):
    return tuple(fg * opacity + bg * (1 - opacity) for fg, bg in zip(foreground, background))


def luminance(colour):
    r, g, b = (ch / 12.92 if ch <= 0.04045 else ((ch + 0.055) / 1.055) ** 2.4
               for ch in colour)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(foreground, background, opacity=1):
    a = luminance(over(foreground, background, opacity))
    b = luminance(background)
    return (max(a, b) + 0.05) / (min(a, b) + 0.05)


def panel_fills(theme, surfaces):
    alpha = theme["opacity"]["panel"]
    return tuple(dict.fromkeys(over(surface, backdrop, alpha)
                               for surface in surfaces for backdrop in ((0, 0, 0), (1, 1, 1))))


def state_fills(theme, fills, accent):
    return (*fills, *(over(accent, fill, theme["interaction"][state])
                      for fill in fills for state in ("hover", "pressed", "selected")))


def passes(colour, fills, threshold, opacity=1):
    return all(contrast(colour, fill, opacity) >= threshold for fill in fills)


def failures(theme):
    """Match theme.cpp's contrast checks, including compositing and interaction states."""
    colours = {role: rgb(value) for role, value in theme["colour"].items()}
    fills = panel_fills(theme, (colours[role] for role in SURFACES))
    effective = state_fills(theme, fills, colours["accent"])
    failed = {role for role in (*TEXT, *UI)
              if not passes(colours[role], effective, 4.5 if role in TEXT else 3)}
    if not passes(colours["textDisabled"], fills, 4.5, theme["opacity"]["disabled"]):
        failed.add("textDisabled")
    for fill, ink in (("accent", "onAccent"), ("selection", "onSelection")):
        if contrast(colours[ink], colours[fill]) < 4.5:
            failed.add(ink)
    return failed


def hue(colour):
    angle, _, saturation = rgb_to_hls(*colour)
    return angle * 360 if saturation else None


def hue_distance(a, b):
    return abs((a - b + 180) % 360 - 180)


def keeps_hue(source, result):
    return source is None or (result is not None and hue_distance(source, result) <= MAX_HUE_SHIFT)


def mix(colour, target, step, steps=MIX_STEPS):
    source = (int(colour[i:i + 2], 16) for i in (1, 3, 5))
    destination = (int(target[i:i + 2], 16) for i in (1, 3, 5))
    # Integer arithmetic rounds sRGB channels half up, even at exact ties.
    return "#" + "".join(f"{(a * (steps - step) + b * step + steps // 2) // steps:02x}"
                         for a, b in zip(source, destination))


def candidates(source, targets):
    """Prefer the mapped text or background to a neutral endpoint."""
    original_hue = hue(rgb(source))
    seen = set()
    for name, target in targets:
        for step in range(MIX_STEPS + 1):
            value = mix(source, target, step)
            if value in seen:
                continue
            seen.add(value)
            channels = rgb(value)
            if keeps_hue(original_hue, hue(channels)):
                yield Mix(step, value, channels, name)


def strict_order(levels, ascending):
    return all((a < b if ascending else a > b) for a, b in zip(levels, levels[1:]))


def check_roles(colours, ascending, *, monochrome=False):
    if colours["accent"] == colours["text"]:
        raise ValueError("accent equals text")
    if colours["textMuted"] == colours["text"]:
        raise ValueError("textMuted equals text")
    background, ink, muted = (rgb(colours[role]) for role in ("background", *TEXT))
    if contrast(muted, background) >= contrast(ink, background):
        raise ValueError("textMuted must have lower contrast than text")
    if not strict_order([luminance(rgb(colours[role])) for role in SURFACES], ascending):
        raise ValueError("elevation must retain three strictly ordered luminance levels")
    if not monochrome:
        angles = {role: hue(rgb(colours[role])) for role in STATUSES}
        for a, b in combinations(STATUSES, 2):
            if (angles[a] is None or angles[b] is None
                    or hue_distance(angles[a], angles[b]) < MIN_STATUS_SEPARATION):
                raise ValueError(f"{a}/{b}: status hues must differ by at least 20 degrees")


def check_defaults(theme, defaults):
    different = [group for group, values in defaults.items() if theme[group] != values]
    if different:
        raise ValueError(f"differs from shared JGT Dark tokens in {', '.join(different)}")


def apply_adjustments(theme, original, roles, chosen):
    for role, candidate in chosen.items():
        theme["colour"][role] = candidate.value
        if candidate.step:
            target = candidate.target
            target_colour = (original | NEUTRAL)[target]
            if candidate.value != mix(original[role], target_colour, candidate.step):
                raise ValueError(f"{role}: colour does not match its mapped source and mix")
            theme["attribution"]["adjustments"].append({
                "role": role, "upstreamName": roles[role], "mixTarget": target,
                "ratio": candidate.step / MIX_STEPS,
            })
        elif candidate.value != original[role]:
            raise ValueError(f"{role}: unrecorded difference from mapped source")


def fit_foregrounds(theme, options, fills, background):
    def first(role, backgrounds, threshold, condition=lambda _: True):
        for candidate in options[role]:
            channels = candidate.channels
            if condition(channels) and passes(channels, backgrounds, threshold):
                return candidate
        raise ValueError(f"{role}: no passing 0.02 mix within 15 degrees of the upstream hue")

    def passing_pairs(fill, label, backgrounds):
        for candidate in options[fill]:
            channels = candidate.channels
            effective = state_fills(theme, backgrounds, channels) if fill == "accent" else backgrounds
            if not passes(channels, effective, 3):
                continue
            for foreground in options[label]:
                if contrast(foreground.channels, channels) >= 4.5:
                    yield candidate, foreground, effective
                    break

    first_failure = None
    # The accent changes every interaction fill, so a valid accent and label pair
    # still needs to leave room for the rest of the foreground palette.
    for accent, on_accent, effective in passing_pairs("accent", "onAccent", fills):
        try:
            primary = secondary = None
            for candidate in options["text"]:
                if candidate.channels == accent.channels or not passes(candidate.channels, effective, 4.5):
                    continue
                ink_contrast = contrast(candidate.channels, background)
                try:
                    secondary = first("textMuted", effective, 4.5,
                                      lambda colour: contrast(colour, background) < ink_contrast)
                except ValueError:
                    continue
                primary = candidate
                break
            if primary is None:
                raise ValueError("text/textMuted: no passing contrast-ordered pair")
            chosen = {"accent": accent, "onAccent": on_accent, "text": primary, "textMuted": secondary}
            for role in ("border", "focus"):
                chosen[role] = first(role, effective, 3)
            chosen.update(fit_statuses(options, effective))
            selection = next(passing_pairs("selection", "onSelection", effective), None)
            if selection is None:
                raise ValueError("selection/onSelection: no passing 0.02 mix within 15 degrees of the upstream hues")
            chosen["selection"], chosen["onSelection"], _ = selection
            return chosen
        except ValueError as error:
            first_failure = first_failure or str(error)
    raise ValueError(first_failure or "accent/onAccent: no passing 0.02 mix within 15 degrees of the upstream hues")


def fit_statuses(options, fills):
    passing = {}
    for role in STATUSES:
        passing[role] = [(candidate, angle) for candidate in options[role]
                         if (angle := hue(candidate.channels)) is not None and passes(candidate.channels, fills, 3)]
        if not passing[role]:
            raise ValueError(f"{role}: no passing 0.02 mix within 15 degrees of the upstream hue")

    def search(index, previous):
        if index == len(STATUSES):
            return {}
        role = STATUSES[index]
        for candidate, angle in passing[role]:
            if all(hue_distance(earlier, angle) >= MIN_STATUS_SEPARATION for earlier in previous):
                if (rest := search(index + 1, (*previous, angle))) is not None:
                    return {role: candidate, **rest}
        return None

    result = search(0, ())
    if result is None:
        raise ValueError("status hues lack pairwise separation of at least 20 degrees")
    return result


def adjust(theme, roles, *, allow_neutral=False):
    original = theme["colour"].copy()
    levels = [luminance(rgb(original[role])) for role in SURFACES]
    ascending = levels[0] < levels[-1]
    if not strict_order(levels, ascending):
        raise ValueError("mapped upstream elevation lacks three strictly ordered levels")

    background = rgb(original["background"])
    disabled = theme["opacity"]["disabled"]
    neutral = "black" if theme["appearance"] == "light" else "white"
    options = {}
    for role, colour in original.items():
        target = "background" if role in SURFACES else "text"
        targets = [(target, original[target])]
        if allow_neutral and role in (*TEXT, *UI, "textDisabled", "onAccent", "onSelection"):
            endpoint = "white" if neutral == "black" else "black"
            if role not in ("onAccent", "onSelection"):
                endpoint = neutral
            targets.append((endpoint, NEUTRAL[endpoint]))
        options[role] = list(candidates(colour, targets))
    background_fills = panel_fills(theme, (background,))
    disabled_options = [option for option in options["textDisabled"]
                        if passes(option.channels, background_fills, 4.5, disabled)]
    if not disabled_options:
        best = max(min(contrast(option.channels, fill, disabled) for fill in background_fills)
                   for option in options["textDisabled"])
        raise ValueError(f"textDisabled: {best:.2f}:1 best attainable on the background at opacity {disabled}")

    # Keep the upstream ramp if possible, then try the smallest combined movement
    # of surface and raised toward background.
    elevations = sorted(product(options["surface"], options["raised"]),
                        key=lambda pair: pair[0].step + pair[1].step)
    first_failure = None
    for surface, raised in elevations:
        surfaces = (background, surface.channels, raised.channels)
        if not strict_order([luminance(level) for level in surfaces], ascending):
            continue
        fills = panel_fills(theme, surfaces)
        disabled_ink = next((option for option in disabled_options
                             if passes(option.channels, fills, 4.5, disabled)), None)
        if disabled_ink is None:
            continue

        try:
            chosen = fit_foregrounds(theme, options, fills, background)
            chosen.update(surface=surface, raised=raised, textDisabled=disabled_ink)
            check_roles({**original, **{role: option.value for role, option in chosen.items()}}, ascending)
        except ValueError as error:
            first_failure = first_failure or str(error)
            continue

        apply_adjustments(theme, original, roles, chosen)
        return
    raise ValueError(first_failure or "textDisabled: fails 4.5:1 over every ordered elevation ramp")


def validate_contrast(theme):
    if failed := failures(theme):
        raise ValueError(f"failing contrast roles: {', '.join(sorted(failed))}")


def validate_monochrome(theme):
    design = (ROOT / "DESIGN_SYSTEM.md").read_text(encoding="utf-8")
    examples = (json.loads(block.split("\n```", 1)[0]) for block in design.split("```json\n")[1:])
    example = next((entry for entry in examples if entry.get("id") == "builtin:monochrome"), None)
    if example is None:
        raise ValueError("missing the pinned Monochrome palette in DESIGN_SYSTEM.md")
    expected = example["colour"].copy()
    seen = set()
    for adjustment in theme["attribution"]["adjustments"]:
        role = adjustment["role"]
        if role in seen or adjustment["upstreamName"] != role or adjustment["mixTarget"] != "text":
            raise ValueError(f"{role}: invalid Monochrome attribution")
        seen.add(role)
        ratio = adjustment["ratio"]
        step = round(ratio * 20)
        if not 0 < step <= 20 or step / 20 != ratio:
            raise ValueError(f"{role}: invalid attribution ratio for the frozen Monochrome file")
        expected[role] = mix(expected[role], example["colour"]["text"], step, steps=20)
        if not keeps_hue(hue(rgb(example["colour"][role])), hue(rgb(expected[role]))):
            raise ValueError(f"{role}: Monochrome hue changed by more than 15 degrees")
    if theme["colour"] != expected:
        raise ValueError("Monochrome colours differ from the pinned palette and recorded mixes")
    check_roles(theme["colour"], ascending=True, monochrome=True)


def documents(selected):
    stock = {name: (BUILTINS / f"{name}.json").read_bytes()
             for name in ("jgt-dark", "jgt-light", "monochrome")}
    dark = json.loads(stock["jgt-dark"])
    defaults = {group: dark[group] for group in DEFAULT_GROUPS}
    sources = read_json(ROOT / "third_party/theme-palettes/palette-sources.json")
    variants = {(item["family"], item["variant"]): item for item in sources["variants"]}
    mapping = read_json(Path(__file__).with_name("role_mapping.json"))
    names = stock.keys() | mapping.keys()
    if unknown := set(selected) - names:
        raise ValueError(f"unknown theme IDs: {', '.join(sorted(unknown))}")

    output = {}
    errors = []

    for name in sorted(names):
        if selected and name not in selected:
            continue
        try:
            if name in stock:
                theme = json.loads(stock[name])
                validate_contrast(theme)
                if name == "monochrome":
                    validate_monochrome(theme)
                elif name == "jgt-dark":
                    check_roles(theme["colour"], ascending=True)
                    check_defaults(theme, defaults)
                output[name] = stock[name]
                continue
            entry = mapping[name]
            if entry.keys() != {"family", "variant", "roles"}:
                raise ValueError("mapping may only contain family, variant and colour roles")
            family, variant = entry["family"], entry["variant"]
            source = variants.pop((family, variant))
            roles = entry["roles"]
            if roles.keys() != dark["colour"].keys():
                raise ValueError("mapping must assign every colour role")
            if roles["accent"] != roles["focus"]:
                raise ValueError("accent and focus must use the same signature upstream colour")
            palette = source.get("upstreamPalette", source["colors"])
            theme = {
                "schemaVersion": 1, "id": f"builtin:{name}",
                "name": variant if variant == family or variant.startswith(family + " ") else f"{family} {variant}",
                "appearance": source["appearance"],
                "attribution": {
                    "family": family, "variant": variant,
                    **{key: source["source"][key] for key in ("repo", "revision", "licence")},
                    "adjustments": [],
                },
                "colour": {role: palette[roles[role]] for role in dark["colour"]},
                **defaults,
            }
            try:
                adjust(theme, roles)
            except ValueError:
                adjust(theme, roles, allow_neutral=True)
            validate_contrast(theme)
            check_defaults(theme, defaults)
            output[name] = encode(theme)
        except (KeyError, ValueError) as error:
            errors.append(f"{name}: {error}")
    if not selected and variants:
        errors.append(f"unmapped palette variants: {', '.join(' / '.join(v) for v in sorted(variants))}")
    if errors:
        raise ValueError("\n".join(errors))
    return output


def encode(theme):
    return (json.dumps(theme, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, default=BUILTINS)
    parser.add_argument("--theme", action="append", default=[], metavar="ID",
                        help="regenerate only the specified built-in ID (without the builtin: prefix)")
    args = parser.parse_args()
    try:
        output = documents(args.theme)
    except ValueError as error:
        parser.exit(1, f"{error}\n")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for name, data in output.items():
        path = args.output_dir / f"{name}.json"
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)


if __name__ == "__main__":
    main()
