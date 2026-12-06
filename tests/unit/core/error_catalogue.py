"""Verify that the troubleshooting catalogue table lists each stable ID once."""

from collections import Counter
import json
from pathlib import Path
import re
import sys


catalogue, troubleshooting = map(Path, sys.argv[1:])
expected = Counter(entry["id"] for entry in json.loads(catalogue.read_text(encoding="utf-8"))["errors"])
document = troubleshooting.read_text(encoding="utf-8")
section = document.split("\n## Error catalogue\n", 1)[1].split("\n## ", 1)[0]
table = re.search(r"^\| Code \|[^\n]*\n(?:^\|[^\n]*\n)+", section, re.MULTILINE)
if table is None:
    sys.exit("Missing error catalogue table")
actual = Counter()
for row in table[0].splitlines()[2:]:
    cell = row.split("|", 2)[1].strip()
    match = re.fullmatch(r"`(JGT-[A-Z]+-\d{3})`", cell)
    if match is None:
        sys.exit(f"Invalid catalogue table code: {cell}")
    actual[match[1]] += 1
missing = sorted(expected.keys() - actual.keys())
unexpected = sorted(actual.keys() - expected.keys())
duplicates = sorted(code for code, count in actual.items() if count > 1)
if missing or unexpected or duplicates:
    sys.exit(f"Missing IDs: {missing}\nUnexpected IDs: {unexpected}\nDuplicate IDs: {duplicates}")
