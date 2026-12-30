import argparse
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
MODULE = REPOSITORY / "cmake/FfmpegPackage.cmake"
CMAKE = "cmake"


class FfmpegPackageTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.package = b"an FFmpeg package" * 100
        self.sha256 = hashlib.sha256(self.package).hexdigest()
        self.changed = bytes([self.package[0] ^ 1]) + self.package[1:]
        self.release = self.root / "release.zip"
        self.archive = self.root / "externals/package.zip"
        self.archive.parent.mkdir()
        self.unpacked = self.archive.parent / "ffmpeg"

    def call(self, function, *arguments):
        if not shutil.which(CMAKE):
            self.skipTest("CMake is unavailable")
        script = self.root / "call.cmake"
        quoted = " ".join(f"[==[{argument}]==]" for argument in arguments)
        script.write_text(f"include([==[{MODULE.as_posix()}]==])\n{function}({quoted})\n", encoding="utf-8")
        result = subprocess.run([CMAKE, "-P", str(script)], capture_output=True, text=True, encoding="utf-8", errors="replace")
        return result.returncode, " ".join((result.stdout + result.stderr).split())

    def fetch(self):
        return self.call("anyps5_fetch_ffmpeg_package", self.release.as_uri(), self.archive.as_posix(), self.sha256, self.unpacked.as_posix())

    def test_the_expected_download_is_kept(self):
        self.release.write_bytes(self.package)
        status, output = self.fetch()
        self.assertEqual(status, 0, output)
        self.assertEqual(self.archive.read_bytes(), self.package)
        self.assertEqual(list(self.archive.parent.iterdir()), [self.archive])

    def test_a_download_with_a_changed_byte_stops_and_is_removed(self):
        self.release.write_bytes(self.changed)
        status, output = self.fetch()
        self.assertNotEqual(status, 0)
        self.assertIn(f"expected {self.sha256}", output)
        self.assertEqual(list(self.archive.parent.iterdir()), [])

    def test_a_failed_download_stops_and_leaves_nothing(self):
        status, output = self.fetch()
        self.assertNotEqual(status, 0)
        self.assertIn("Could not download the FFmpeg package", output)
        self.assertEqual(list(self.archive.parent.iterdir()), [])

    def test_a_package_that_is_already_there_is_used_without_a_download(self):
        self.archive.write_bytes(self.package)
        status, output = self.fetch()
        self.assertEqual(status, 0, output)
        self.assertNotIn("Downloading", output)

    def test_a_changed_byte_in_a_package_that_is_already_there_stops(self):
        self.release.write_bytes(self.package)
        self.archive.write_bytes(self.changed)
        status, output = self.fetch()
        self.assertNotEqual(status, 0)
        self.assertIn(f"expected {self.sha256}", output)
        self.assertEqual(self.archive.read_bytes(), self.changed)

    def test_files_unpacked_earlier_are_removed_so_a_changed_one_is_not_used(self):
        self.archive.write_bytes(self.package)
        library = self.unpacked / "lib/libavutil.a"
        library.parent.mkdir(parents=True)
        library.write_bytes(b"changed library")
        status, output = self.fetch()
        self.assertEqual(status, 0, output)
        self.assertFalse(self.unpacked.exists())
        self.assertEqual(self.archive.read_bytes(), self.package)

    def test_every_platform_has_its_own_sha256(self):
        values = dict(re.findall(r"^set\(ANYPS5_FFMPEG_SHA256_(\S+) ([0-9a-f]{64})\)$", MODULE.read_text(encoding="utf-8"), re.M))
        self.assertEqual(set(values), {"linux-x64", "mingw-x64", "macos-x64"})
        self.assertEqual(len(set(values.values())), len(values))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cmake", default=CMAKE)
    options, remaining = parser.parse_known_args()
    CMAKE = options.cmake
    unittest.main(argv=sys.argv[:1] + remaining)
