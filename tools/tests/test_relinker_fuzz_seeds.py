import contextlib
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest import mock
import unittest
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import relinker_fuzz_seeds
import unwrap_self


class RelinkerFuzzSeedsTests(unittest.TestCase):
    def test_without_arguments_accepts_only_optional_parameters(self):
        cases = (
            ("no parameters", lambda: None, True),
            ("positional only", lambda required, /: None, False),
            ("positional or keyword", lambda required: None, False),
            ("keyword only", lambda *, required: None, False),
            ("mixed required keyword", lambda optional=1, *, required: None, False),
            ("positional default", lambda optional=1, /: None, True),
            ("keyword default", lambda *, optional=1: None, True),
            ("variadic", lambda *args, **kwargs: None, True),
            ("variadic with required keyword", lambda *args, required, **kwargs: None, False),
        )
        for name, function, expected in cases:
            with self.subTest(name=name):
                self.assertEqual(relinker_fuzz_seeds.without_arguments(function), expected)

    def test_required_keyword_builder_is_skipped_without_warning(self):
        builders = SimpleNamespace(
            fixture=lambda *, size: bytes(size),
            image=lambda *, size=64: bytes(size),
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "test_keyword_builders.py").touch()
            output = root / "seeds"
            with patch.object(relinker_fuzz_seeds, "TESTS", root), \
                    patch.object(relinker_fuzz_seeds.importlib, "import_module", return_value=builders):
                code, stdout, stderr = self.run_main(output)
            self.assertEqual(code, 0)
            self.assertEqual(stderr, "")
            self.assertIn("4 seeds written to", stdout)
            self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, {
                f"test_keyword_builders-image-{selector}": bytes([selector]) + bytes(64)
                for selector in relinker_fuzz_seeds.SELECTORS
            })

    def run_main(self, *arguments):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            try:
                code = relinker_fuzz_seeds.main([str(arg) for arg in arguments])
            except SystemExit as error:
                code = error.code
        return code, stdout.getvalue(), stderr.getvalue()

    def test_replacing_linked_seed_preserves_original_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "seeds"
            output.mkdir()
            original = root / "original"
            original.write_bytes(b"preserve this file")
            target = output / "fixture-0"
            os.link(original, target)
            with mock.patch.object(relinker_fuzz_seeds, "images", return_value=[("fixture", b"A" * 64)]):
                for _ in range(2):
                    code, stdout, stderr = self.run_main(output)
                    self.assertEqual(code, 0, stderr)
                    self.assertEqual(original.read_bytes(), b"preserve this file")
                    self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()},
                                     {f"fixture-{selector}": bytes([selector]) + b"A" * 64
                                      for selector in relinker_fuzz_seeds.SELECTORS})

    def test_failed_seed_replacement_preserves_existing_seed_and_cleans_temporary(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            target = output / "fixture-0"
            target.write_bytes(b"previous seed")
            with mock.patch.object(relinker_fuzz_seeds, "images", return_value=[("fixture", b"A" * 64)]), \
                    mock.patch.object(Path, "replace", side_effect=OSError("replacement failed")):
                code, stdout, stderr = self.run_main(output)
            self.assertEqual(code, 2)
            self.assertIn("replacement failed", stderr)
            self.assertNotIn("Traceback", stderr)
            self.assertEqual(stdout, "")
            self.assertEqual(list(output.iterdir()), [target])
            self.assertEqual(target.read_bytes(), b"previous seed")

    def test_seeds_written_to_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "seeds"
            code, stdout, stderr = self.run_main(output)
            self.assertEqual(code, 0)
            self.assertEqual(stderr, "")
            self.assertIn("seeds written to", stdout)
            files = list(output.iterdir())
            self.assertGreater(len(files), 0)
            for path in files:
                data = path.read_bytes()
                self.assertIn(data[0], relinker_fuzz_seeds.SELECTORS)
                self.assertGreaterEqual(len(data), 65)

    def test_guest_module_seeds_cover_every_module_and_configuration(self):
        builders = relinker_fuzz_seeds.MODULE_BUILDERS
        images = dict(relinker_fuzz_seeds.images(builders))
        self.assertTrue(images)
        selectors = relinker_fuzz_seeds.configurations(relinker_fuzz_seeds.guest_module_configuration)
        self.assertEqual(len(selectors), 24)
        self.assertEqual(len({(selector % 3, selector & 4, selector & 8, selector & 16) for selector in selectors}), 24)
        self.assertEqual(dict(relinker_fuzz_seeds.selected_seeds(builders, selectors)),
                         {f"{name}-{selector}": bytes([selector]) + image for name, image in images.items() for selector in selectors})

    def test_guest_module_seeds_are_written_for_the_chosen_configurations(self):
        selectors = relinker_fuzz_seeds.configurations(relinker_fuzz_seeds.guest_module_configuration)
        for arguments, expected in (((), relinker_fuzz_seeds.SELECTORS), (("--all-configurations",), selectors)):
            with self.subTest(arguments=arguments), tempfile.TemporaryDirectory() as directory, \
                    mock.patch.object(relinker_fuzz_seeds, "images", return_value=[("module", b"A" * 64)]) as images:
                output = Path(directory) / "seeds"
                code, _, stderr = self.run_main(output, "--fuzzer", "guest-module", *arguments)
                self.assertEqual((code, stderr), (0, ""))
                images.assert_called_once_with(relinker_fuzz_seeds.MODULE_BUILDERS)
                self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()},
                                 {f"module-{selector}": bytes([selector]) + b"A" * 64 for selector in expected})

    @staticmethod
    def segment_contents(image):
        table, = struct.unpack_from("<Q", image, 32)
        count, = struct.unpack_from("<H", image, 56)
        headers = [struct.unpack_from("<IIQQQQ", image, table + index * 56) for index in range(count)]
        return [(kind, address, image[offset:offset + size]) for kind, _, offset, address, _, size in headers if kind]

    def test_self_reader_seeds_unwrap_to_their_image(self):
        images = dict(relinker_fuzz_seeds.images(relinker_fuzz_seeds.BUILDERS + relinker_fuzz_seeds.MODULE_BUILDERS))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "seeds"
            code, _, stderr = self.run_main(output, "--fuzzer", "self-reader")
            self.assertEqual((code, stderr), (0, ""))
            self.assertEqual(len(list(output.iterdir())), len(images) * 2)
            for name, image in images.items():
                for magic in (unwrap_self.SELF_MAGIC, unwrap_self.SELF_MAGIC_KERNEL):
                    with self.subTest(name=name, magic=magic):
                        seed = output / f"{name}-{magic:08x}"
                        self.assertEqual(seed.read_bytes()[:4], magic.to_bytes(4, "little"))
                        unwrap_self.unwrap(seed, root / "module")
                        self.assertEqual(self.segment_contents((root / "module").read_bytes()), self.segment_contents(image))

    def test_self_reader_seeds_refuse_configurations(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "seeds"
            code, stdout, stderr = self.run_main(output, "--fuzzer", "self-reader", "--all-configurations")
            self.assertEqual((code, stdout), (2, ""))
            self.assertIn("self-reader seeds have no selector", stderr)
            self.assertFalse(output.exists())

    def test_creates_nested_parent_directories_and_writes_seeds(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "nested" / "deep" / "seeds"
            code, stdout, stderr = self.run_main(output)
            self.assertEqual(code, 0)
            self.assertEqual(stderr, "")
            self.assertTrue(output.is_dir())
            self.assertGreater(len(list(output.iterdir())), 0)

    def test_rejects_existing_file_output(self):
        with tempfile.TemporaryDirectory() as directory:
            existing = Path(directory) / "existing.bin"
            existing.write_bytes(b"data")
            code, stdout, stderr = self.run_main(existing)
            self.assertEqual(code, 2)
            self.assertIn("is an existing file, not a directory", stderr)
            self.assertNotIn("Traceback", stderr)
            self.assertEqual(stdout, "")
            self.assertEqual(existing.read_bytes(), b"data")

    def test_rejects_uncreatable_directory_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            file_barrier = Path(directory) / "file.txt"
            file_barrier.write_text("blocked", encoding="utf-8")
            invalid_path = file_barrier / "child_dir"
            code, stdout, stderr = self.run_main(invalid_path)
            self.assertEqual(code, 2)
            self.assertNotIn("Traceback", stderr)
            self.assertEqual(stdout, "")

    def test_rejects_unwritable_seed_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "seeds"
            name, _ = next(relinker_fuzz_seeds.images())
            (output / f"{name}-{relinker_fuzz_seeds.SELECTORS[0]}").mkdir(parents=True)
            code, stdout, stderr = self.run_main(output)
            self.assertEqual(code, 2)
            self.assertNotIn("Traceback", stderr)
            self.assertEqual(stdout, "")

    def test_cli_subprocess_invocation(self):
        with tempfile.TemporaryDirectory() as directory:
            existing = Path(directory) / "file.txt"
            existing.write_bytes(b"content")
            result = subprocess.run([
                sys.executable, relinker_fuzz_seeds.__file__, str(existing)
            ], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertIn("is an existing file, not a directory", result.stderr)
            self.assertNotIn("Traceback", result.stderr)

    def test_cli_names_a_non_ascii_output_on_a_cp1252_console(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "日本"
            env = {**os.environ, "PYTHONIOENCODING": "cp1252", "PYTHONUTF8": "0"}
            result = subprocess.run([sys.executable, "-X", "utf8=0", relinker_fuzz_seeds.__file__, str(output)],
                                    env=env, capture_output=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", errors="replace"))
            self.assertIn(f"seeds written to {output}", result.stdout.decode("utf-8"))


class WithoutArgumentsTests(unittest.TestCase):
    def test_without_arguments_needs_no_required_positional_parameter(self):
        def required(a):
            return a
        def optional(a=1):
            return a
        def variadic(*args):
            return args
        self.assertFalse(relinker_fuzz_seeds.without_arguments(required))
        self.assertTrue(relinker_fuzz_seeds.without_arguments(optional))
        self.assertTrue(relinker_fuzz_seeds.without_arguments(variadic))


if __name__ == "__main__":
    unittest.main()
