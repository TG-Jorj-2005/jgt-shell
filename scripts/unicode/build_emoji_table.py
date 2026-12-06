#!/usr/bin/env python3
"""Build the launcher's offline emoji table from UCD and CLDR annotations."""

import argparse
from pathlib import Path
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[2]
PROPERTIES = {"Emoji_Presentation", "Extended_Pictographic"}
TONES = range(0x1F3FB, 0x1F400)
FLAG_LETTERS = range(0x1F1E6, 0x1F200)
KEYCAP_BASES = {ord(ch) for ch in "#*0123456789"}
JOINER, EMOJI_STYLE, KEYCAP = 0x200D, 0xFE0F, 0x20E3
MAX_ROWS = 5000


def emoji_properties(path):
    properties = {name: set() for name in PROPERTIES}
    for line in path.read_text(encoding="utf-8").splitlines():
        fields = line.partition("#")[0].split(";")
        if len(fields) != 2 or (name := fields[1].strip()) not in properties:
            continue
        first, _, last = fields[0].strip().partition("..")
        properties[name].update(range(int(first, 16), int(last or first, 16) + 1))
    return properties


def term(text):
    # TSV and keyword delimiters never enter names or individual keywords.
    return " ".join(text.replace("|", " ").split())


def annotations(cldr_path, language):
    found = {}
    for directory in ("annotationsDerived", "annotations"):
        root = ET.parse(cldr_path / directory / f"{language}.xml")
        for node in root.iterfind("./annotations/annotation"):
            if not node.text or node.get("alt") or node.get("draft") not in (None, "approved"):
                continue
            codepoints = tuple(map(ord, node.attrib["cp"]))
            key = identity(codepoints)
            if node.text.strip() in {"↑↑↑", "∅∅∅"}:
                continue
            record = found.setdefault(key, {})
            if node.get("type") == "tts":
                record["name"] = term(node.text)
                record["codepoints"] = codepoints
            else:
                terms = {term(keyword) for keyword in node.text.split("|")}
                record["keywords"] = sorted(terms - {""})
    return found


def identity(sequence, *, remove_tones=False):
    return tuple(cp for cp in sequence if cp != EMOJI_STYLE and (not remove_tones or cp not in TONES))


def eligible(sequence, pictographs):
    if not sequence:
        return False
    if len(sequence) == 1:
        return sequence[0] in pictographs or sequence[0] in TONES
    if len(sequence) == 2 and (all(cp in FLAG_LETTERS for cp in sequence) or
                               sequence[0] in KEYCAP_BASES and sequence[1] == KEYCAP):
        return True
    if sequence[0] == 0x1F3F4 and sequence[-1] == 0xE007F:
        return all(0xE0061 <= cp <= 0xE007A for cp in sequence[1:-1])
    return ((JOINER in sequence or any(cp in TONES for cp in sequence)) and
            sequence[0] in pictographs and sequence[-1] != JOINER and
            all(cp in pictographs or cp == JOINER or cp in TONES for cp in sequence))


def display_points(points, presentation):
    if len(points) == 1 and points[0] not in presentation and points[0] not in TONES:
        return (*points, EMOJI_STYLE)
    if len(points) == 2 and points[-1] == KEYCAP:
        return (points[0], EMOJI_STYLE, KEYCAP)
    return points


def table(ucd_path, cldr_path):
    properties = emoji_properties(ucd_path)
    presentation = properties["Emoji_Presentation"]
    pictographs = presentation | properties["Extended_Pictographic"]
    english, romanian = (annotations(cldr_path, language) for language in ("en", "ro"))
    accepted = {key for key, entry in english.items() if "name" in entry and eligible(key, pictographs)}
    rows = []
    for key in sorted(accepted):
        base = identity(key, remove_tones=True)
        if len(key) > 1 and key != base and base not in accepted:
            continue
        en, ro = english[key], romanian.get(key, {})
        points = display_points(en["codepoints"], presentation)
        name_ro = ro.get("name", en["name"])
        keywords_ro = ro.get("keywords") or en.get("keywords") or (name_ro,)
        rows.append("\t".join((" ".join(f"{cp:X}" for cp in points),
                               en["name"], "|".join(en.get("keywords", ())),
                               name_ro, "|".join(keywords_ro))))
    if not rows or len(rows) > MAX_ROWS:
        raise ValueError(f"emoji table contains {len(rows)} rows, expected 1 to {MAX_ROWS}")
    return "\n".join(rows) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ucd", type=Path, default=Path("/usr/share/unicode/ucd/emoji/emoji-data.txt"))
    parser.add_argument("--cldr", type=Path, default=Path("/usr/share/unicode/cldr/common"))
    parser.add_argument("--output", type=Path, default=ROOT / "third_party/unicode-emoji/emoji-table.tsv")
    args = parser.parse_args()
    result = table(args.ucd, args.cldr)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(result, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
