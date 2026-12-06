"""Verify the offline emoji generator using the pinned fixture inputs."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / "tests/unit/services/fixtures/emoji"


class TableTests(unittest.TestCase):
    def test_build(self):
        with tempfile.TemporaryDirectory() as work:
            outputs = [Path(work) / name for name in ("first.tsv", "second.tsv")]
            for output in outputs:
                subprocess.run([sys.executable, "-I", str(ROOT / "scripts/unicode/build_emoji_table.py"),
                                "--ucd", str(FIXTURE / "emoji-data.txt"), "--cldr", str(FIXTURE),
                                "--output", str(output)], check=True)
            self.assertEqual(outputs[0].read_bytes(), outputs[1].read_bytes())
            rows = {parts[0]: parts[1:] for line in outputs[0].read_text(encoding="utf-8").splitlines()
                    if (parts := line.split("\t"))}

        self.assertEqual(set(rows), {"31 FE0F 20E3", "1F44B", "1F44B 1F3FD", "1F468 200D 1F4BB",
                                     "1F1F7 1F1F4", "1F600"})
        self.assertEqual(rows["1F44B"], ["waving hand", "hello|wave", "mână fluturată", "mână|salut"])
        self.assertEqual(rows["1F1F7 1F1F4"][2], "steag: România")
        self.assertEqual(rows["1F600"][2], "grinning face")


if __name__ == "__main__":
    unittest.main()
