"""Check reproducibility and colour provenance for the shipped theme documents."""

import json
import re
import subprocess
import sys
import tempfile
import unittest
from colorsys import rgb_to_hls
from decimal import Decimal, ROUND_HALF_UP
from hashlib import sha256
from itertools import combinations
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILTINS = ROOT / "themes/builtin"
SCRIPTS = ROOT / "scripts/themes"
SURFACES = ("background", "surface", "raised")
STATUSES = ("info", "success", "warning", "danger")
NEUTRAL = {"black": "#000000", "white": "#ffffff"}
FROZEN_HASHES = {
    "jgt-dark": "149f1cfdb68d761def3f948e0d90a129a83de97f9b1ec1418205c2a38121611f",
    "jgt-light": "29ac15e0fe2a66321385de51457eb9e2efb8cc60675bbb94086bb0f19893832f",
    "monochrome": "c7c747429b4d28a38c82d1d922f791397cfff831836f3effb429c0924398f085",
}


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def adjusted_colour(source, target, ratio):
    channels = []
    for offset in (1, 3, 5):
        start = int(source[offset:offset + 2], 16)
        end = int(target[offset:offset + 2], 16)
        value = (start + (end - start) * ratio).to_integral_value(rounding=ROUND_HALF_UP)
        channels.append(f"{int(value):02x}")
    return "#" + "".join(channels)


def channels(value):
    return tuple(bytes.fromhex(value[1:]))


def hue(value):
    angle, _, saturation = rgb_to_hls(*(channel / 255 for channel in channels(value)))
    return angle * 360 if saturation else None


def hue_difference(first, second):
    difference = abs(first - second)
    return min(difference, 360 - difference)


def luminance_rgb(rgb):
    linear = [r / 3294.6 if r <= 10.31475 else ((r + 14.025) / 269.025) ** 2.4 for r in rgb]
    return sum(weight * channel for weight, channel in zip((0.2126, 0.7152, 0.0722), linear))


def luminance(value):
    return luminance_rgb(channels(value))


def blend(front, back, alpha):
    return tuple(base + alpha * (top - base) for top, base in zip(front, back))


def ratio(luminance_a, luminance_b):
    darker, lighter = sorted((luminance_a, luminance_b))
    return (lighter + 0.05) / (darker + 0.05)


def contrast(foreground, background):
    return ratio(luminance(foreground), luminance(background))


def mix_targets(theme, role):
    if role in SURFACES:
        return ("background",)
    if role in ("scrim", "shadow"):
        return ("text",)
    light = theme["appearance"] == "light"
    if role in ("onAccent", "onSelection"):
        light = not light
    return ("text", "black" if light else "white")


def target_colour(target, roles, palette):
    return NEUTRAL[target] if target in NEUTRAL else palette[roles[target]]


def valid_candidate(theme, colours, decreasing):
    levels = [luminance(colours[role]) for role in SURFACES]
    if len(set(levels)) != 3 or levels != sorted(levels, reverse=decreasing):
        return False
    ink, muted, accent = (colours[role] for role in ("text", "textMuted", "accent"))
    if accent == ink or contrast(muted, colours["background"]) >= contrast(ink, colours["background"]):
        return False
    status_hues = [hue(colours[role]) for role in STATUSES]
    if None in status_hues or any(hue_difference(a, b) < 20 for a, b in combinations(status_hues, 2)):
        return False
    if min(contrast(colours["onAccent"], accent),
           contrast(colours["onSelection"], colours["selection"])) < 4.5:
        return False
    accent_rgb = channels(accent)
    ui = [luminance(colours[role]) for role in ("border", "focus", "accent", "selection", *STATUSES)]
    text = [luminance(colours[role]) for role in ("text", "textMuted")]
    disabled = channels(colours["textDisabled"])
    for role in SURFACES:
        for backdrop in ((0, 0, 0), (255, 255, 255)):
            fill = blend(channels(colours[role]), backdrop, theme["opacity"]["panel"])
            disabled_ink = blend(disabled, fill, theme["opacity"]["disabled"])
            if ratio(luminance_rgb(disabled_ink), luminance_rgb(fill)) < 4.5:
                return False
            for strength in (0, *theme["interaction"].values()):
                effective = luminance_rgb(blend(accent_rgb, fill, strength))
                if any(ratio(value, effective) < 4.5 for value in text):
                    return False
                if any(ratio(value, effective) < 3 for value in ui):
                    return False
    return True


def upstream_themes():
    source = load(ROOT / "third_party/theme-palettes/palette-sources.json")
    variants = {(entry["family"], entry["variant"]): entry for entry in source["variants"]}
    mapping = load(SCRIPTS / "role_mapping.json")
    for name, entry in mapping.items():
        upstream = variants.pop((entry["family"], entry["variant"]))
        yield name, load(BUILTINS / f"{name}.json"), entry, upstream
    if variants:
        raise AssertionError(f"unmapped upstream variants: {', '.join('/'.join(key) for key in variants)}")


def monochrome_source():
    design = (ROOT / "DESIGN_SYSTEM.md").read_text(encoding="utf-8")
    examples = (json.loads(block) for block in re.findall(r"```json\n(.*?)\n```", design, re.S))
    return next(example for example in examples if example.get("id") == "builtin:monochrome")["colour"]


class BuiltinTests(unittest.TestCase):
    def test_frozen_bytes(self):
        for name, digest in FROZEN_HASHES.items():
            with self.subTest(theme=name):
                self.assertEqual(sha256((BUILTINS / f"{name}.json").read_bytes()).hexdigest(), digest)

    def test_deterministic(self):
        with tempfile.TemporaryDirectory(prefix="jgt-builtins-") as temporary:
            outputs = [Path(temporary) / run for run in ("first", "second")]
            results = [subprocess.run([sys.executable, "-I", str(SCRIPTS / "build_builtins.py"),
                                       "--output-dir", str(output)], capture_output=True, text=True)
                       for output in outputs]
            for result in results:
                self.assertEqual(result.returncode, 0, result.stderr)
            expected = {path.name for path in BUILTINS.glob("*.json")}
            for output in outputs:
                self.assertEqual({path.name for path in output.iterdir()}, expected)
            for name in sorted(expected):
                with self.subTest(theme=name):
                    first, second = ((output / name).read_bytes() for output in outputs)
                    self.assertEqual(first, second, "generator output differs across runs")
                    self.assertEqual(first, (BUILTINS / name).read_bytes(),
                                     "built-in differs from regenerated bytes")

    def check_colours(self, theme, roles, palette, step=Decimal("0.02")):
        adjustments = {}
        self.assertEqual(theme["colour"].keys(), roles.keys())
        for adjustment in theme["attribution"]["adjustments"]:
            role = adjustment["role"]
            self.assertNotIn(role, adjustments)
            self.assertEqual(adjustment["upstreamName"], roles[role])
            target = adjustment["mixTarget"]
            self.assertIn(target, mix_targets(theme, role))
            fraction = Decimal(str(adjustment["ratio"]))
            self.assertGreater(fraction, 0)
            self.assertLessEqual(fraction, 1)
            self.assertEqual(fraction % step, 0)
            independently_mixed = adjusted_colour(palette[roles[role]],
                                                  target_colour(target, roles, palette), fraction)
            self.assertNotEqual(independently_mixed, palette[roles[role]])
            original_hue = hue(palette[roles[role]])
            if original_hue is not None:
                adjusted_hue = hue(independently_mixed)
                self.assertIsNotNone(adjusted_hue, role)
                self.assertLessEqual(hue_difference(original_hue, adjusted_hue), 15, role)
            adjustments[role] = independently_mixed
        for role, name in roles.items():
            self.assertEqual(theme["colour"][role], adjustments.get(role, palette[name]), role)

    def check_minimal_mixes(self, theme, roles, palette):
        decreasing = luminance(palette[roles["raised"]]) < luminance(palette[roles["background"]])
        step = Decimal("0.02")
        for adjustment in theme["attribution"]["adjustments"]:
            role = adjustment["role"]
            original = palette[roles[role]]
            target = target_colour(adjustment["mixTarget"], roles, palette)
            original_hue = hue(original)
            for count in range(int(Decimal(str(adjustment["ratio"])) / step)):
                smaller = adjusted_colour(original, target, step * count)
                candidate_hue = hue(smaller)
                if original_hue is not None and (candidate_hue is None or
                                                 hue_difference(original_hue, candidate_hue) > 15):
                    continue
                self.assertFalse(valid_candidate(theme, {**theme["colour"], role: smaller}, decreasing),
                                 f"{role} already passes at {step * count}")

    def test_provenance(self):
        mapping = load(SCRIPTS / "role_mapping.json")
        self.assertEqual(len(mapping), 29)
        self.assertEqual(set(mapping) | FROZEN_HASHES.keys(),
                         {path.stem for path in BUILTINS.glob("*.json")})
        for name, theme, entry, upstream in upstream_themes():
            with self.subTest(theme=name):
                family, variant = entry["family"], entry["variant"]
                self.assertEqual(entry.keys(), {"family", "variant", "roles"})
                self.assertEqual(theme["id"], f"builtin:{name}")
                self.assertEqual(theme["appearance"], upstream["appearance"])
                self.assertEqual(theme["attribution"]["family"], family)
                self.assertEqual(theme["attribution"]["variant"], variant)
                for key in ("repo", "revision", "licence"):
                    self.assertEqual(theme["attribution"][key], upstream["source"][key])
                roles = entry["roles"]
                self.assertEqual(roles["accent"], roles["focus"])
                palette = upstream.get("upstreamPalette", upstream["colors"])
                self.check_colours(theme, roles, palette)
                self.check_minimal_mixes(theme, roles, palette)
        palette = monochrome_source()
        shipped = load(BUILTINS / "monochrome.json")
        self.assertEqual(shipped["attribution"]["repo"], "niri-monochrome")
        # Verify the historical attribution using the original recipe.
        self.check_colours(shipped, {role: role for role in palette}, palette, step=Decimal("0.05"))

    def check_invariants(self, name, theme, decreasing):
        defaults = load(BUILTINS / "jgt-dark.json")
        for group in ("typography", "spacing", "geometry", "border", "opacity",
                      "effects", "motion", "interaction"):
            if name == "monochrome" and group in ("opacity", "interaction"):
                continue  # These two groups retain their original stock values.
            with self.subTest(theme=name, tokens=group):
                self.assertEqual(theme[group], defaults[group])

        colour = theme["colour"]
        with self.subTest(theme=name, roles="primary and secondary text"):
            self.assertNotEqual(colour["accent"], colour["text"])
            self.assertNotEqual(colour["textMuted"], colour["text"])
            self.assertLess(contrast(colour["textMuted"], colour["background"]),
                            contrast(colour["text"], colour["background"]))

        with self.subTest(theme=name, roles="elevation"):
            levels = tuple(luminance(colour[role]) for role in SURFACES)
            self.assertEqual(len(set(levels)), 3)
            if name != "jgt-light":
                self.assertEqual(levels, tuple(sorted(levels, reverse=decreasing)))

        if name != "monochrome":
            for first, second in combinations(STATUSES, 2):
                with self.subTest(theme=name, roles=(first, second)):
                    self.assertNotEqual(colour[first], colour[second])
                    self.assertIsNotNone(first_hue := hue(colour[first]))
                    self.assertIsNotNone(second_hue := hue(colour[second]))
                    self.assertGreaterEqual(hue_difference(first_hue, second_hue), 20)
        for adjustment in theme["attribution"].get("adjustments", ()):
            with self.subTest(theme=name, adjustment=adjustment["role"]):
                step = Decimal("0.05" if name == "monochrome" else "0.02")
                self.assertEqual(Decimal(str(adjustment["ratio"])) % step, 0)

    def test_invariants(self):
        for name, theme, entry, upstream in upstream_themes():
            with self.subTest(theme=name):
                palette = upstream.get("upstreamPalette", upstream["colors"])
                levels = tuple(luminance(palette[entry["roles"][role]]) for role in SURFACES)
                decreasing = levels[0] > levels[-1]
                self.assertEqual(len(set(levels)), 3)
                self.assertEqual(levels, tuple(sorted(levels, reverse=decreasing)))
                self.check_invariants(name, theme, decreasing)
                self.assertTrue(valid_candidate(theme, theme["colour"], decreasing))

        for name in FROZEN_HASHES:
            self.check_invariants(name, load(BUILTINS / f"{name}.json"),
                                  decreasing=name == "jgt-light")


if __name__ == "__main__":
    unittest.main()
