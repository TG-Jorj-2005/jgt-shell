"""Extract theme palettes from pinned upstream checkouts into one normalized JSON document.

Usage: python3 -I extract_palettes.py SRC_DIR REVS_FILE OUT_JSON
SRC_DIR holds one shallow checkout per repository, named owner_repo, at the revision in REVS_FILE
(lines "owner/repo <commit>"); see third_party/theme-palettes/README.md.
The upstream files are treated as data: only hex colour literals and their names are read.
"""

import colorsys
import hashlib
import json
import re
import sys
from pathlib import Path

HEX = re.compile(r"#[0-9a-fA-F]{6}\b")


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def norm(value):
    if not HEX.fullmatch(value):
        raise ValueError(f"not a hex colour: {value!r}")
    return value.lower()


def hsl_hex(h, s, l):
    r, g, b = colorsys.hls_to_rgb((h % 360) / 360, l / 100, s / 100)
    return "#" + "".join(f"{round(c * 255):02x}" for c in (r, g, b))


def hex_hsl(value):
    r, g, b = (int(value[i:i + 2], 16) / 255 for i in (1, 3, 5))
    h, l, s = colorsys.rgb_to_hls(r, g, b)
    return h * 360, s * 100, l * 100


def lighten(value, amount):
    h, s, l = hex_hsl(value)
    return hsl_hex(h, s, max(0.0, min(100.0, l + amount)))


class Extractor:
    def __init__(self, root, revs):
        self.root = root
        self.revs = revs
        self.variants = []

    def source(self, repo, path, licence, licence_file):
        directory = self.root / repo.replace("/", "_")
        file = directory / path
        return file, {"repo": f"https://github.com/{repo}", "revision": self.revs[repo], "path": path,
                      "sha256": sha256(file), "licence": licence, "licenceFile": licence_file,
                      "licenceSha256": sha256(directory / licence_file)}

    def add(self, family, variant, appearance, source, colors, **extra):
        colors = {name: norm(value) for name, value in colors.items()}
        for key in ("ui", "diag", "upstreamPalette"):
            if key in extra:
                extra[key] = {name: norm(value) for name, value in extra[key].items()}
        self.variants.append({"family": family, "variant": variant, "appearance": appearance,
                              "source": source, "colors": colors, **extra})

    def catppuccin(self):
        file, src = self.source("catppuccin/palette", "palette.json", "MIT", "LICENSE")
        data = json.loads(file.read_text())
        for key in ("latte", "frappe", "macchiato", "mocha"):
            flavour = data[key]
            self.add("Catppuccin", flavour["name"], "dark" if flavour["dark"] else "light", src,
                     {name: c["hex"] for name, c in flavour["colors"].items()})

    def tokyonight(self):
        for style, name, appearance in (("night", "Night", "dark"), ("storm", "Storm", "dark"),
                                        ("moon", "Moon", "dark"), ("day", "Day", "light")):
            file, src = self.source("folke/tokyonight.nvim", f"extras/lua/tokyonight_{style}.lua",
                                    "Apache-2.0", "LICENSE")
            text = file.read_text()
            body = text[text.index("local colors = {"):]
            body = body[:body.index("\n}")]
            colors = {}
            for line in body.splitlines():
                m = re.match(r'\s{2}([A-Za-z0-9_]+) = "(#[0-9a-fA-F]{6})",$', line)
                if m:
                    colors[m.group(1)] = m.group(2)
            self.add("Tokyo Night", name, appearance, src, colors)

    def nord(self):
        file, src = self.source("nordtheme/nord", "src/nord.css", "MIT", "license")
        colors = dict(re.findall(r"--(nord\d+):\s*(#[0-9a-fA-F]{6});", file.read_text()))
        if len(colors) != 16:
            raise SystemExit(f"nord: expected 16 colours, got {len(colors)}")
        self.add("Nord", "Nord", "dark", src, colors)

    def gruvbox(self):
        file, src = self.source("gruvbox-community/gruvbox", "colors/gruvbox.vim", "MIT", "LICENSE.md")
        raw = dict(re.findall(r"call s:Color\('([a-z0-9_]+)',\s*\['(#[0-9a-fA-F]{6})'", file.read_text()))
        for appearance, prefix_bg, prefix_fg, accent in (("dark", "dark", "light", "bright"),
                                                         ("light", "light", "dark", "faded")):
            colors = {"bg0_hard": raw[f"{prefix_bg}0_hard"], "bg0": raw[f"{prefix_bg}0"],
                      "bg0_soft": raw[f"{prefix_bg}0_soft"]}
            colors.update({f"bg{i}": raw[f"{prefix_bg}{i}"] for i in range(1, 5)})
            colors.update({f"fg{i}": raw[f"{prefix_fg}{i}"] for i in range(0, 5)})
            colors.update({hue: raw[f"{accent}_{hue}"] for hue in
                           ("red", "green", "yellow", "blue", "purple", "aqua", "orange")})
            colors.update({"gray": raw["gray_245" if appearance == "dark" else "gray_244"]})
            self.add("Gruvbox", appearance.title(), appearance, src, colors, upstreamPalette=raw)

    def dracula(self):
        file, src = self.source("dracula/dracula-theme", "README.md", "MIT", "LICENSE")
        text = file.read_text()
        alucard = text.index("### Alucard")
        for name, appearance, part in (("Dracula", "dark", text[:alucard]), ("Alucard", "light", text[alucard:])):
            colors = {}
            for label, value in re.findall(r"^\|\s*([A-Za-z ]+?)\s*\|\s*`(#[0-9a-fA-F]{6})`", part, re.M):
                key = label.lower().replace(" ", "_")
                colors.setdefault(key, value)
            if len(colors) != 12:
                raise SystemExit(f"dracula {name}: expected 12 colours, got {len(colors)}")
            self.add("Dracula", name, appearance, src, colors)

    def rosepine(self):
        file, src = self.source("rose-pine/palette", "palette.json", "MIT", "LICENSE")
        data = json.loads(file.read_text())
        for key, name, appearance in (("main", "Main", "dark"), ("moon", "Moon", "dark"), ("dawn", "Dawn", "light")):
            self.add("Rosé Pine", name, appearance, src, {c["role"]: "#" + c["hex"] for c in data[key]})

    def everforest(self):
        file, src = self.source("sainnhe/everforest", "autoload/everforest.vim", "MIT", "LICENSE")
        text = file.read_text()
        dicts = re.findall(r"let palette([12]) = \{(.*?)\}", text, re.S)
        def parse(body):
            return {k: v for k, v in re.findall(r"'([a-z0-9_]+)':\s*\['(#[0-9a-fA-F]{6})'", body)}
        backgrounds = [parse(body) for kind, body in dicts if kind == "1"]
        foregrounds = [parse(body) for kind, body in dicts if kind == "2"]
        if len(backgrounds) != 6 or len(foregrounds) != 2:
            raise SystemExit(f"everforest: unexpected structure {len(backgrounds)}/{len(foregrounds)}")
        index = 0
        for contrast in ("Hard", "Medium", "Soft"):
            for appearance, fg in (("dark", foregrounds[0]), ("light", foregrounds[1])):
                self.add("Everforest", f"{appearance.title()} {contrast}", appearance, src,
                         {**backgrounds[index], **fg})
                index += 1

    def one(self, repo, name, appearance):
        file, src = self.source(repo, "styles/colors.less", "MIT", "LICENSE.md")
        text = file.read_text()
        config = {k: float(v) for k, v in re.findall(r"@syntax-(hue|saturation|brightness):\s*([\d.]+)%?;", text)}
        def resolve(expr):
            m = re.fullmatch(r"hsl\(\s*(@syntax-hue|[\d.]+)\s*,\s*(@syntax-saturation|[\d.]+)%?\s*,"
                             r"\s*(@syntax-brightness|[\d.]+)%?\s*\)", expr.strip())
            if not m:
                raise SystemExit(f"{repo}: unsupported expression {expr!r}")
            vals = [config[v[8:]] if v.startswith("@syntax-") else float(v) for v in m.groups()]
            return hsl_hex(*vals)
        colors = {}
        for key, expr in re.findall(r"^@((?:mono|hue)-[\d-]+):\s*(hsl\([^)]*\))", text, re.M):
            colors[key] = resolve(expr)
        colors["syntax-bg"] = resolve(re.search(r"@syntax-bg:\s*(hsl\([^)]*\))", text).group(1))
        colors["syntax-fg"] = colors["mono-1"]
        colors["syntax-accent"] = resolve(re.search(r"@syntax-accent:\s*(hsl\([^)]*\))", text).group(1))
        # syntax-variables.less: selection = lighten(background, 10%) in One Dark.
        variables = (file.parent / "syntax-variables.less").read_text()
        m = re.search(r"@syntax-selection-color:\s*(lighten|darken)\(@syntax-background-color,\s*(\d+)%\)", variables)
        if m:
            colors["syntax-selection"] = lighten(colors["syntax-bg"], float(m.group(2)) * (1 if m.group(1) == "lighten" else -1))
        src["derivedFrom"] = ["styles/colors.less", "styles/syntax-variables.less"]
        self.add("One", name, appearance, src, colors,
                 note="HSL expressions evaluated with standard HSL to sRGB conversion, rounded per channel")

    def kanagawa(self):
        file, src = self.source("rebelot/kanagawa.nvim", "lua/kanagawa/colors.lua", "MIT", "LICENSE")
        palette = {k: v for k, v in re.findall(r'^\s*([A-Za-z0-9]+)\s*=\s*"(#[0-9a-fA-F]{6})"', file.read_text(), re.M)}
        themes_file = file.parent / "themes.lua"
        themes = themes_file.read_text()
        src["themesPath"] = "lua/kanagawa/themes.lua"
        src["themesSha256"] = sha256(themes_file)
        for name, appearance in (("wave", "dark"), ("dragon", "dark"), ("lotus", "light")):
            start = themes.index(f"    {name} = function(palette)")
            end = themes.find("\n    end,", start)
            block = themes[start:end]
            ui = {}
            ui_block = block[block.index("ui = {"):]
            depth, nested = 0, None
            for line in ui_block.splitlines()[1:]:
                if re.match(r"\s*\},?\s*$", line):
                    if nested:
                        nested = None
                        continue
                    break
                m = re.match(r"\s*([a-z_0-9]+)\s*=\s*\{", line)
                if m:
                    nested = m.group(1)
                    continue
                m = re.match(r"\s*([a-z_0-9]+)\s*=\s*palette\.([A-Za-z0-9]+)", line)
                if m:
                    ui[f"{nested}.{m.group(1)}" if nested else m.group(1)] = palette[m.group(2)]
            diag = {k: palette[v] for k, v in
                    re.findall(r"(error|ok|warning|info|hint)\s*=\s*palette\.([A-Za-z0-9]+)", block[block.index("diag = {"):][:600])}
            self.add("Kanagawa", name.title(), appearance, src, palette, ui=ui, diag=diag)

    def solarized(self):
        file, src = self.source("altercation/solarized", "README.md", "MIT", "LICENSE")
        colors = dict(re.findall(r"^\s+\$([a-z0-9]+):\s+(#[0-9a-fA-F]{6});", file.read_text(), re.M))
        if len(colors) != 16:
            raise SystemExit(f"solarized: expected 16 colours, got {len(colors)}")
        self.add("Solarized", "Dark", "dark", src, colors)
        self.add("Solarized", "Light", "light", src, colors)


def main():
    root, revs_file, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    revs = dict(line.split() for line in revs_file.read_text().splitlines() if line.strip())
    x = Extractor(root, revs)
    x.catppuccin(); x.tokyonight(); x.nord(); x.gruvbox(); x.dracula(); x.rosepine()
    x.everforest()
    x.one("atom/one-dark-syntax", "One Dark", "dark")
    x.one("atom/one-light-syntax", "One Light", "light")
    x.kanagawa(); x.solarized()
    notice = ("Generated by scripts/themes/extract_palettes.py from the pinned upstream files named in each "
              "variant's source. This file is a modified, reformatted derivative of those files: colour values are "
              "copied unchanged, except One Dark and One Light, whose HSL expressions are evaluated to hex. "
              "Licences and attributions: third_party/theme-palettes/README.md.")
    out.write_text(json.dumps({"schema": "jgt.palette-sources.v1", "notice": notice, "variants": x.variants}, indent=1,
                              ensure_ascii=False) + "\n")
    for v in x.variants:
        print(f"{v['family']:12} {v['variant']:16} {v['appearance']:5} {len(v['colors']):3} colours")


if __name__ == "__main__":
    main()
