import re
import unittest
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
KEY = re.compile(r"^\s*key: (ffmpeg-.*?)\s*$", re.M)
STEPS = re.compile(r"(?ms)^      - .*?(?=^      - |\Z)")


class FfmpegCacheKeyTests(unittest.TestCase):
    def cache_pair(self, text):
        steps = STEPS.findall(text)
        restore = next((step for step in steps if re.search(r"^      - id: ffmpeg-cache\s*$", step, re.M)), None)
        save = next((step for step in steps if "actions/cache/save@" in step and "ffmpeg-cache.outputs.cache-hit" in step), None)
        self.assertIsNotNone(restore, "FFmpeg cache restore step is missing")
        self.assertIsNotNone(save, "FFmpeg cache save step is missing")
        return restore, save

    def assert_matching_save(self, text):
        restore, save = self.cache_pair(text)
        restore_path = re.search(r"^          path: (.+)$", restore, re.M)
        save_path = re.search(r"^          path: (.+)$", save, re.M)
        restore_id = re.search(r"^      - id: (\S+)$", restore, re.M)
        save_key = re.search(r"^          key: (.+)$", save, re.M)
        save_condition = re.search(r"^      - if: (.+)$", save, re.M)
        for field, value in (("restore path", restore_path), ("save path", save_path), ("restore ID", restore_id),
                             ("save key", save_key), ("save condition", save_condition)):
            self.assertIsNotNone(value, f"FFmpeg cache {field} is missing")
        self.assertEqual(save_path[1], restore_path[1])
        self.assertEqual(save_key[1], f"${{{{ steps.{restore_id[1]}.outputs.cache-primary-key }}}}")
        missed = f"steps.{restore_id[1]}.outputs.cache-hit != 'true'"
        self.assertIn(save_condition[1], (missed, f"{missed} && (github.event_name == 'push' || github.event_name == 'pull_request')"))

    def keys(self, name):
        text = (REPOSITORY / ".github/workflows" / name).read_text(encoding="utf-8")
        return KEY.findall(text)

    def test_the_winlibs_build_names_its_toolchain_in_the_ffmpeg_key(self):
        keys = self.keys("build.yml")
        self.assertEqual(len(keys), 1)
        self.assertIn("-winlibs-${{ env.WINLIBS_ZIP }}-", keys[0])

    def test_the_msys2_build_names_its_toolchain_in_the_ffmpeg_key(self):
        keys = self.keys("windows-msys2.yml")
        self.assertEqual(len(keys), 1)
        self.assertIn("-msys2-", keys[0])

    def test_the_two_toolchains_never_share_an_ffmpeg_cache_entry(self):
        self.assertNotEqual(self.keys("build.yml")[0], self.keys("windows-msys2.yml")[0])

    def test_each_ffmpeg_cache_save_matches_its_restore(self):
        for name in ("build.yml", "windows-msys2.yml"):
            with self.subTest(workflow=name):
                self.assert_matching_save((REPOSITORY / ".github/workflows" / name).read_text(encoding="utf-8"))

    def test_mismatched_save_path_key_and_condition_are_rejected(self):
        for name in ("build.yml", "windows-msys2.yml"):
            text = (REPOSITORY / ".github/workflows" / name).read_text(encoding="utf-8")
            _, save = self.cache_pair(text)
            mutations = {
                "save path": save.replace("path: build/externals", "path: build/other", 1),
                "restore key reference": save.replace(
                    "steps.ffmpeg-cache.outputs.cache-primary-key",
                    "steps.seed-cache.outputs.cache-primary-key",
                    1,
                ),
                "cache-hit condition": save.replace("cache-hit != 'true'", "cache-hit == 'true'", 1),
                "event condition": re.sub(
                    r"cache-hit != 'true'.*",
                    "cache-hit != 'true' && (github.event_name == 'push' || github.event_name == 'workflow_dispatch')",
                    save,
                    count=1,
                ),
            }
            for mutation, changed_save in mutations.items():
                with self.subTest(workflow=name, mutation=mutation):
                    self.assertNotEqual(changed_save, save)
                    changed = text.replace(save, changed_save, 1)
                    with self.assertRaises(AssertionError):
                        self.assert_matching_save(changed)


class CcacheKeyTests(unittest.TestCase):
    def test_the_msys2_ccache_is_outside_the_windows_restore_prefix(self):
        text = (REPOSITORY / ".github/workflows/windows-msys2.yml").read_text(encoding="utf-8")
        key = re.search(r"ccache-action@\S+\s+with:\s+key: (\S+)", text)
        self.assertIsNotNone(key)
        self.assertFalse(key.group(1).startswith("windows"), key.group(1))


if __name__ == "__main__":
    unittest.main()
