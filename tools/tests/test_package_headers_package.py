import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package_headers


class PackageTests(unittest.TestCase):
    def test_package_refuses_a_release_tag_unusable_in_asset_names(self):
        with tempfile.TemporaryDirectory() as directory:
            root, output = Path(directory), Path(directory) / "out"
            for version in ("1.0", "v1.", "v"):
                with self.subTest(version=version), self.assertRaisesRegex(ValueError, "Invalid release tag"):
                    package_headers.package(root, output, version)


    def test_package_refuses_a_tree_without_library_headers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "core" / "libs" / "prx").mkdir(parents=True)
            (root / "LICENSE").write_text("license\n", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "No public library headers found"):
                package_headers.package(root, root / "out", "v1.0")


class ClosedPipeTests(unittest.TestCase):
    def tree(self, root):
        (root / "core/libs/prx/libSample").mkdir(parents=True)
        (root / "LICENSE").write_bytes(b"Sample License 1.0\n")
        (root / "core/libs/prx/libSample/libSample.hpp").write_bytes(b'#include "Api.hpp"\n')
        (root / "core/libs/prx/libSample/Api.hpp").write_bytes(b"#include <cstdint>\n")

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            source.mkdir()
            self.tree(source)
            output = root / "output"
            code = ("import sys\n"
                    "from pathlib import Path\n"
                    f"sys.path.insert(0, {str(Path(package_headers.__file__).resolve().parent)!r})\n"
                    "import package_headers\n"
                    "package_headers.package(Path(sys.argv[1]), Path(sys.argv[2]), 'v1.0.0')\n")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, "-c", code, str(source), str(output)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=60)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")
            self.assertTrue((output / "prx-headers-v1.0.0.zip").is_file())
            self.assertTrue((output / "prx-headers-v1.0.0.tar.gz").is_file())

    def test_write_stdout_ignores_absent_stdout(self):
        original = package_headers.sys.stdout
        try:
            package_headers.sys.stdout = None
            package_headers.write_stdout("output")
        finally:
            package_headers.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = package_headers.sys.stdout
        try:
            broken = BrokenPipe()
            package_headers.sys.stdout = broken
            with patch.object(package_headers.os, "open", side_effect=OSError(24, "too many open files")):
                package_headers.write_stdout("output")
            self.assertIsNot(package_headers.sys.stdout, broken)
            package_headers.sys.stdout.flush()
        finally:
            package_headers.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = package_headers.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            package_headers.sys.stdout = broken
            with patch.object(package_headers.os, "open", return_value=devnull), \
                    patch.object(package_headers.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                package_headers.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(package_headers.sys.stdout, broken)
            package_headers.sys.stdout.flush()
        finally:
            package_headers.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
