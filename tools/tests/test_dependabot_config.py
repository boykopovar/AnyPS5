import re
import unittest
from pathlib import Path

CONFIG = Path(__file__).resolve().parents[2] / ".github/dependabot.yml"


class DependabotConfigTests(unittest.TestCase):
    def test_submodule_updates_are_enabled_at_the_repository_root(self):
        config = CONFIG.read_text(encoding="utf-8")
        _, heading, updates = config.partition("\nupdates:\n")
        self.assertTrue(heading, "Expected Dependabot updates")
        entries = re.split(r"(?m)^  - ", updates)
        submodules = [entry for entry in entries if entry.splitlines()[:1] == ["package-ecosystem: gitsubmodule"]]

        self.assertEqual(len(submodules), 1, "Expected one Git submodule update entry")
        self.assertRegex(submodules[0], r"(?m)^    directory: /$")
        self.assertRegex(submodules[0], r"(?m)^    schedule:\n      interval: (daily|weekly|monthly)$")
        self.assertRegex(submodules[0], r"(?m)^    open-pull-requests-limit: [1-9][0-9]*$")


if __name__ == "__main__":
    unittest.main()
