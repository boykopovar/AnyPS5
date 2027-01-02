import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import tomllib
from types import SimpleNamespace
import unittest
import errno
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import suggest_patches

VERIFIED = "Verified 1 patches: 1 ok, 0 not-checked, 0 mismatch\n"


class PatchAdvisorTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="patch advisor-")
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        self.catalog = self.root / "catalog"
        self.catalog.mkdir()
        self.input = self.root / "eboot.bin"
        self.input.write_bytes(b"main executable")
        self.module = self.root / "Media" / "Modules" / "module.prx"
        self.module.parent.mkdir(parents=True)
        self.module.write_bytes(b"module version one")
        self.param = self.root / "param.json"
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "01.000.000"}))
        self.relinker = self.root / "relinker"
        self.relinker.write_bytes(b"fixture")
        (self.catalog / "patch.toml").write_text('format = 1\n[[patch]]\ntarget = "Media/Modules/module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry = {"titleId": "TEST00001", "contentVersion": "01.000.000", "patch": "patch.toml",
                      "targets": {"Media/Modules/module.prx": hashlib.sha256(self.module.read_bytes()).hexdigest()}}
        self.write_index()

    def write_index(self, entries=None):
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": entries if entries is not None else [self.entry]}))

    def advise(self, *extra):
        return suggest_patches.main(["--catalog", str(self.catalog), "--param-json", str(self.param),
                                     "--input", str(self.input), "--relinker", str(self.relinker),
                                     "--module-dir", "Media/Modules", *extra])

    def additional_executable(self):
        executable = self.root / "picker" / "picker.bin"
        executable.parent.mkdir()
        executable.write_bytes(b"secondary executable")
        (self.catalog / "patch.toml").write_text('format = 1\n[[patch]]\ntarget = "picker/picker.bin"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry["targets"] = {"picker/picker.bin": hashlib.sha256(executable.read_bytes()).hexdigest()}
        self.write_index()
        return executable

    @patch.object(suggest_patches.subprocess, "run")
    def test_verified_match_requires_explicit_application(self, run):
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        self.assertEqual(self.advise(), 0)
        self.assertEqual(run.call_args.args[0], [str(self.relinker), "--verify-patches",
                                                 str(self.catalog / "patch.toml"), "--module-dir", "Media/Modules",
                                                 str(self.input)])
        self.assertFalse((self.root / "relinker-patches.toml").exists())

    def test_relinker_output_is_utf8_independent_of_host_encoding(self):
        actual_run = subprocess.run
        for diagnostic in ("caf\u00e9 \u65e5\u672c\u8a9e".encode(), b"invalid byte \xff"):
            for status in (0, 2):
                with self.subTest(diagnostic=diagnostic, status=status):
                    stdout = VERIFIED.encode() + diagnostic + b"\n"
                    stderr = diagnostic + b"\n"
                    captured = []
                    output, errors = io.StringIO(), io.StringIO()

                    def verify(command, **options):
                        script = f"import os; os.write(1, {stdout!r}); os.write(2, {stderr!r}); raise SystemExit({status})"
                        options.setdefault("encoding", "ascii")
                        result = actual_run([sys.executable, "-c", script], **options)
                        captured.append(result)
                        return result

                    with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors), \
                            patch.object(suggest_patches.subprocess, "run", side_effect=verify):
                        self.assertEqual(self.advise(), status)
                    self.assertEqual(captured[0].stdout, stdout.decode("utf-8", errors="replace"))
                    self.assertEqual(captured[0].stderr, stderr.decode("utf-8", errors="replace"))
                    if status == 2:
                        self.assertIn("relinker error (exit 2)", output.getvalue())
                        self.assertIn((stdout + stderr).decode("utf-8", errors="replace").strip(), output.getvalue())
                        self.assertIn("No recommendation: relinker errors occurred", errors.getvalue())

    @patch.object(suggest_patches.subprocess, "run")
    def test_output_streams_use_utf8(self, run):
        catalog = self.root / "caf\u00e9"
        self.catalog.rename(catalog)
        self.catalog = catalog
        self.param = self.root / "caf\u00e9.json"
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "01.000.000"}))
        stdout = io.TextIOWrapper(io.BytesIO(), encoding="ascii")
        stderr = io.TextIOWrapper(io.BytesIO(), encoding="ascii")
        self.addCleanup(stdout.close)
        self.addCleanup(stderr.close)
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        with patch.object(suggest_patches.sys, "stdout", stdout), patch.object(suggest_patches.sys, "stderr", stderr):
            self.assertEqual(self.advise(), 0)
            stdout.flush()
            self.assertIn(b"Recommended:", stdout.buffer.getvalue())
            self.assertIn(str(self.catalog).encode("utf-8"), stdout.buffer.getvalue())
            self.param.unlink()
            self.assertEqual(self.advise(), 2)
            stderr.flush()
            self.assertIn(self.param.name.encode("utf-8"), stderr.buffer.getvalue())
            for stream in (stdout, stderr):
                self.assertEqual(stream.encoding, "utf-8")
                self.assertEqual(stream.errors, "backslashreplace")

    @patch.object(suggest_patches.subprocess, "run")
    def test_changed_module_is_not_sent_to_relinker(self, run):
        self.module.write_bytes(b"module version two")
        self.assertEqual(self.advise(), 1)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_same_target_is_hashed_once_per_run(self, run):
        self.write_index([self.entry, self.entry])
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        with patch.object(suggest_patches, "sha256", wraps=suggest_patches.sha256) as hashing:
            self.assertEqual(self.advise("--list-verified"), 0)
            self.assertEqual(hashing.call_count, 1)
            self.assertEqual(self.advise("--list-verified"), 0)
            self.assertEqual(hashing.call_count, 2)
        self.assertEqual(run.call_count, 4)

    def test_changed_target_invalidates_cached_hash(self):
        cache = {}
        first = suggest_patches.cached_sha256(self.module, cache)
        stamp = self.module.stat().st_mtime_ns
        self.module.write_bytes(b"module version two")
        os.utime(self.module, ns=(stamp + 1000000000, stamp + 1000000000))
        second = suggest_patches.cached_sha256(self.module, cache)
        self.assertNotEqual(first, second)
        self.assertEqual(second, hashlib.sha256(self.module.read_bytes()).hexdigest())

    def test_target_changed_during_hash_is_rejected(self):
        def changing_hash(path):
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            stamp = path.stat().st_mtime_ns
            path.write_bytes(b"module version two")
            os.utime(path, ns=(stamp + 1000000000, stamp + 1000000000))
            return digest

        with patch.object(suggest_patches, "sha256", side_effect=changing_hash):
            with self.assertRaisesRegex(ValueError, "file changed during hashing"):
                suggest_patches.cached_sha256(self.module, {})

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_rejection_is_not_a_recommendation(self, run):
        run.return_value.returncode = 1
        run.return_value.stdout = "Mismatch: patch\nVerified 1 patches: 0 ok, 0 not-checked, 1 mismatch\n"
        run.return_value.stderr = ""
        self.assertEqual(self.advise(), 1)

    def test_input_errors_name_the_paths(self):
        self.param.write_text("{not json", encoding="utf-8")
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            self.assertEqual(self.advise(), 2)
        self.assertIn(str(self.param), stderr.getvalue())
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "01.000.000"}), encoding="utf-8")
        (self.catalog / "index.json").write_text("{not json", encoding="utf-8")
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            self.assertEqual(self.advise(), 2)
        self.assertIn(str(self.catalog / "index.json"), stderr.getvalue())
        self.write_index()
        self.input = self.root / "missing.bin"
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            self.assertEqual(self.advise(), 2)
        self.assertIn(str(self.input), stderr.getvalue())
        self.input.write_bytes(b"main executable")
        not_directory = self.root / "not-a-directory"
        not_directory.write_bytes(b"x")
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            self.assertEqual(self.advise("--sce-module-path", str(not_directory)), 2)
        self.assertIn(str(not_directory), stderr.getvalue())

    @patch.object(suggest_patches.subprocess, "run")
    def test_excessively_nested_json_is_a_usage_error(self, run):
        depth = sys.getrecursionlimit() + 64
        for _ in range(8):
            try:
                json.loads("[" * depth + "]" * depth)
            except RecursionError:
                break
            depth *= 2
        else:
            self.fail("JSON decoder accepted every bounded nesting probe")
        nested = "[" * (depth + 128) + "]" * (depth + 128)
        for target in (self.param, self.catalog / "index.json"):
            with self.subTest(target=target.name):
                original = target.read_text(encoding="utf-8")
                try:
                    target.write_text(nested, encoding="utf-8")
                    stderr = io.StringIO()
                    with contextlib.redirect_stderr(stderr):
                        self.assertEqual(self.advise(), 2)
                    self.assertTrue(stderr.getvalue().startswith("Patch advisor: "), stderr.getvalue())
                    self.assertNotIn("param.json must be an object", stderr.getvalue())
                    self.assertNotIn("catalog must have format 1", stderr.getvalue())
                    run.assert_not_called()
                finally:
                    target.write_text(original, encoding="utf-8")

    @patch.object(suggest_patches.subprocess, "run")
    def test_excessively_nested_patch_file_rejects_only_its_entry(self, run):
        depth = sys.getrecursionlimit() + 64
        for _ in range(8):
            try:
                tomllib.loads("a = " + "[" * depth + "]" * depth)
            except RecursionError:
                break
            depth *= 2
        else:
            self.fail("TOML decoder accepted every bounded nesting probe")
        (self.catalog / "deep.toml").write_text("a = " + "[" * (depth + 128) + "]" * (depth + 128), encoding="utf-8")
        deep = dict(self.entry, patch="deep.toml")
        self.write_index([deep, self.entry])
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            self.assertEqual(self.advise(), 0)
        self.assertIn("Catalog entry 1 ('deep.toml'): rejected: ", stdout.getvalue())
        self.assertIn("Recommended: " + str(self.catalog / "patch.toml"), stdout.getvalue())
        self.assertEqual(stderr.getvalue(), "")
        self.assertEqual(run.call_args.args[0][2], str(self.catalog / "patch.toml"))

    @patch.object(suggest_patches.subprocess, "run")
    def test_catalog_cannot_escape_directory(self, run):
        self.entry["patch"] = "../outside.toml"
        self.write_index()
        self.assertEqual(self.advise(), 1)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_hashes_cover_all_patch_targets(self, run):
        self.entry["targets"] = {"eboot.bin": hashlib.sha256(self.input.read_bytes()).hexdigest()}
        self.write_index()
        self.assertEqual(self.advise(), 1)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_additional_executable_is_hashed_and_verified(self, run):
        self.additional_executable()
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        self.assertEqual(self.advise("--executable", "picker/picker.bin"), 0)
        self.assertEqual(run.call_args.args[0], [str(self.relinker), "--verify-patches",
                                                 str(self.catalog / "patch.toml"), "--module-dir", "Media/Modules",
                                                 "--executable", "picker/picker.bin", str(self.input)])

    @patch.object(suggest_patches.subprocess, "run")
    def test_changed_additional_executable_is_not_verified(self, run):
        executable = self.additional_executable()
        executable.write_bytes(b"different executable")
        self.assertEqual(self.advise("--executable", "picker/picker.bin"), 1)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_additional_executable_cannot_escape_module_parent(self, run):
        self.assertEqual(self.advise("--executable", "../outside.bin"), 2)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_unrelated_malformed_patch_does_not_block_recommendation(self, run):
        bad = {"titleId": "OTHER0001", "contentVersion": "01.000.000", "patch": "missing.toml", "targets": {}}
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": [bad, self.entry]}))
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        self.assertEqual(self.advise(), 0)
        run.assert_called_once()

    @patch.object(suggest_patches.subprocess, "run")
    def test_duplicate_catalog_keys_cannot_produce_a_recommendation(self, run):
        entry = json.dumps(self.entry)
        duplicate_patch = entry.replace('"patch": "patch.toml"',
                                        '"patch": "missing.toml", "patch": "patch.toml"')
        catalogs = (
            '{"format": 0, "format": 1, "entries": [' + entry + ']}',
            '{"format": 1, "entries": [' + duplicate_patch + ']}',
        )
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        for catalog in catalogs:
            with self.subTest(catalog=catalog):
                run.reset_mock()
                (self.catalog / "index.json").write_text(catalog, encoding="utf-8")
                output, errors = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                    self.assertEqual(self.advise(), 2)
                self.assertEqual(output.getvalue(), "")
                self.assertIn("duplicate JSON key", errors.getvalue())
                run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_duplicate_param_keys_cannot_produce_a_recommendation(self, run):
        params = (
            '{"titleId": "OTHER0001", "titleId": "TEST00001", "contentVersion": "01.000.000"}',
            '{"titleId": "TEST00001", "contentVersion": "00.000.000", "contentVersion": "01.000.000"}',
        )
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        for metadata in params:
            with self.subTest(metadata=metadata):
                run.reset_mock()
                self.param.write_text(metadata, encoding="utf-8")
                output, errors = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                    self.assertEqual(self.advise(), 2)
                self.assertEqual(output.getvalue(), "")
                self.assertIn("duplicate JSON key", errors.getvalue())
                run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_byte_order_mark_is_accepted_in_param_json(self, run):
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        self.param.write_text('{"titleId": "TEST00001", "contentVersion": "01.000.000"}', encoding="utf-8-sig")
        self.assertEqual(self.advise(), 0)

    @patch.object(suggest_patches.subprocess, "run")
    def test_byte_order_mark_is_accepted_in_catalog_index(self, run):
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": [self.entry]}), encoding="utf-8-sig")
        self.assertEqual(self.advise(), 0)

    @patch.object(suggest_patches.subprocess, "run")
    def test_byte_order_mark_is_accepted_in_patch_file(self, run):
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        (self.catalog / "patch.toml").write_text('format = 1\n[[patch]]\ntarget = "Media/Modules/module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n', encoding="utf-8-sig")
        self.assertEqual(self.advise(), 0)

    @patch.object(suggest_patches.subprocess, "run")
    def test_matching_malformed_patch_is_rejected(self, run):
        self.entry["patch"] = "missing.toml"
        self.write_index()
        self.assertEqual(self.advise(), 1)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_patch_symlink_loop_is_rejected_without_blocking_valid_entry(self, run):
        try:
            (self.catalog / "loop.toml").symlink_to("loop.toml")
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        bad = dict(self.entry, patch="loop.toml")
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        for entries, expected, calls in (([bad], 1, 0), ([bad, self.entry], 0, 1)):
            with self.subTest(entries=len(entries)):
                run.reset_mock()
                self.write_index(entries)
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(self.advise(), expected)
                self.assertIn("Catalog entry 1 ('loop.toml'): rejected", output.getvalue())
                self.assertEqual(run.call_count, calls)

    @patch.object(suggest_patches.subprocess, "run")
    def test_target_symlink_loop_does_not_block_valid_entry(self, run):
        try:
            (self.root / "loop.prx").symlink_to("loop.prx")
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        (self.catalog / "loop-target.toml").write_text('format = 1\n[[patch]]\ntarget = "loop.prx"\n')
        bad = dict(self.entry, patch="loop-target.toml", targets={"loop.prx": "0" * 64})
        self.write_index([bad, self.entry])
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 0)
        self.assertIn("Catalog entry 1 ('loop-target.toml'): rejected", output.getvalue())
        run.assert_called_once()

    def test_resolve_path_reports_symlink_loops(self):
        first, second = self.root / "loop-first", self.root / "loop-second"
        try:
            first.symlink_to(second)
            second.symlink_to(first)
        except (OSError, NotImplementedError) as error:
            self.skipTest(str(error))
        with self.assertRaises(ValueError) as error:
            suggest_patches.resolve_path(first)
        self.assertRegex(str(error.exception), r"Symlink loop|Too many levels of symbolic links")

    def test_resolve_path_reports_windows_symlink_loops(self):
        unresolvable = OSError(22, "The name of the file cannot be resolved by the system", "loop")
        unresolvable.winerror = 1921
        missing = OSError(2, "No such file or directory", "missing")
        for failure, expected in ((unresolvable, True), (missing, False)):
            with self.subTest(winerror=getattr(failure, "winerror", None)), \
                    patch.object(suggest_patches.Path, "resolve", side_effect=failure):
                with self.assertRaises(ValueError) as error:
                    suggest_patches.resolve_path(self.root / "loop")
                self.assertEqual("Symlink loop" in str(error.exception), expected, str(error.exception))

    def test_cli_path_symlink_loops_are_reported_without_traceback(self):
        first, second = self.root / "loop-first", self.root / "loop-second"
        try:
            first.symlink_to(second)
            second.symlink_to(first)
        except (OSError, NotImplementedError) as error:
            self.skipTest(str(error))
        tool = Path(suggest_patches.__file__)
        env = {**os.environ, "PYTHONPATH": str(Path(__file__).resolve().parents[1])}
        cases = (
            ("catalog", ["--catalog", str(first), "--relinker", str(self.relinker)]),
            ("module parent", ["--catalog", str(self.catalog), "--sce-module-path", str(first), "--relinker", str(self.relinker)]),
        )
        for label, arguments in cases:
            with self.subTest(label=label):
                result = subprocess.run(
                    [sys.executable, str(tool), *arguments, "--param-json", str(self.param), "--input", str(self.input),
                     "--module-dir", "Media/Modules"],
                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30, env=env)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertRegex(result.stderr, r"Symlink loop|Too many levels of symbolic links")

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_timeout_is_not_a_recommendation(self, run):
        run.side_effect = subprocess.TimeoutExpired([str(self.relinker)], 7)
        self.assertEqual(self.advise("--timeout-seconds", "7"), 1)
        self.assertEqual(run.call_args.kwargs["timeout"], 7)

    @patch.object(suggest_patches.subprocess, "run")
    def test_broken_matching_entry_does_not_block_valid_entry(self, run):
        bad = dict(self.entry, patch="broken.toml")
        (self.catalog / "broken.toml").write_text("format = @")
        self.write_index([bad, self.entry])
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 0)
        self.assertIn("Catalog entry 1 ('broken.toml'): rejected", output.getvalue())
        self.assertIn("Recommended:", output.getvalue())
        run.assert_called_once()

    @patch.object(suggest_patches.subprocess, "run")
    def test_timeout_does_not_block_valid_entry(self, run):
        self.write_index([self.entry, self.entry])
        run.side_effect = [subprocess.TimeoutExpired([str(self.relinker)], 7), subprocess.CompletedProcess([], 0, VERIFIED, "")]
        self.assertEqual(self.advise("--timeout-seconds", "7"), 0)
        self.assertEqual(run.call_count, 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_error_without_verified_entries_exits_two(self, run):
        run.return_value.returncode = 2
        run.return_value.stdout = ""
        run.return_value.stderr = "FAIL: broken input"
        self.assertEqual(self.advise(), 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_error_does_not_block_verified_entry(self, run):
        self.write_index([self.entry, self.entry])
        run.side_effect = [subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch"),
                           subprocess.CompletedProcess([], 0, VERIFIED, "")]
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 0)
        self.assertIn("Catalog entry 1 ('patch.toml'): relinker error (exit 2)", output.getvalue())
        self.assertIn("Recommended:", output.getvalue())
        self.assertEqual(run.call_count, 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_error_and_mismatch_exit_two(self, run):
        self.write_index([self.entry, self.entry])
        run.side_effect = [subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch"),
                           subprocess.CompletedProcess([], 1, "Verified 1 patches: 0 ok, 0 not-checked, 1 mismatch\n", "")]
        self.assertEqual(self.advise(), 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_multiple_verified_entries_are_ambiguous(self, run):
        self.write_index([self.entry, self.entry])
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 1)
        self.assertIn("multiple verified catalog entries match; use --list-verified to see them.", output.getvalue())
        self.assertEqual(run.call_count, 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_list_verified_shows_each_match_and_quoted_patch_path(self, run):
        second = self.catalog / "second patch.toml"
        second.write_bytes((self.catalog / "patch.toml").read_bytes())
        self.write_index([self.entry, dict(self.entry, patch=second.name)])
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 0)
        self.assertIn("Verified catalog entries: 2", output.getvalue())
        self.assertIn("Choose one patch file; listed entries are not combined.", output.getvalue())
        self.assertIn(f"Catalog entry 1: {self.catalog / 'patch.toml'}", output.getvalue())
        self.assertIn(f"Catalog entry 2: {second}", output.getvalue())
        quoted = f'"{second}"' if os.name == "nt" else f"'{second}'"
        self.assertIn(f"--patches {quoted} --module-dir Media/Modules", output.getvalue())
        self.assertEqual(output.getvalue().count("SHA-256"), 2)
        self.assertNotIn("Recommended:", output.getvalue())
        self.assertEqual(run.call_count, 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_list_verified_single_match_preserves_conversion_options(self, run):
        self.additional_executable()
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified", "--executable", "picker/picker.bin",
                                         "--sce-module-path", str(self.root)), 0)
        expected = suggest_patches.command_line(["--patches", str(self.catalog / "patch.toml"),
                                                  "--sce-module-path", str(self.root), "--module-dir",
                                                  "Media/Modules", "--executable", "picker/picker.bin"])
        self.assertIn(expected, output.getvalue())
        self.assertIn("Verified catalog entries: 1", output.getvalue())
        self.assertIn("Choose one patch file; listed entries are not combined.", output.getvalue())
        self.assertNotIn("Recommended:", output.getvalue())

    @patch.object(suggest_patches.subprocess, "run")
    def test_optional_catalog_metadata_is_displayed_after_verification(self, run):
        self.entry.update({"id": "missing_module_fix", "name": "Missing module fix", "category": "compatibility",
                           "description": "Removes an unused dependency", "notes": "Review before converting",
                           "contributors": ["Ada", "Ben"], "source": "https://example.org/patches/test00001",
                           "revision": 2, "tested": [{"stage": "verification", "result": "passed",
                                                     "evidence": "One synthetic patch verified", "environment": "Linux",
                                                     "date": "2026-10-26"},
                                                    {"stage": "launch", "result": "partial",
                                                     "evidence": "Reached the title screen"}]})
        self.write_index()
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        for options, heading in (((), "Recommended:"), (("--list-verified",), "Verified catalog entries: 1")):
            with self.subTest(options=options):
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(self.advise(*options), 0)
                self.assertIn(heading, output.getvalue())
                for detail in ("ID: missing_module_fix", "Name: Missing module fix", "Category: compatibility",
                               "Description: Removes an unused dependency", "Notes: Review before converting",
                               "Contributor: Ada", "Contributor: Ben", "Source: https://example.org/patches/test00001",
                               "Revision: 2", "Tested: verification passed on Linux (2026-10-26): One synthetic patch verified",
                               "Tested: launch partial: Reached the title screen"):
                    self.assertIn(detail, output.getvalue())
        self.assertEqual(run.call_count, 2)
        self.module.write_bytes(b"different module")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 1)
        self.assertNotIn("Name: Missing module fix", output.getvalue())
        self.assertEqual(run.call_count, 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_invalid_optional_metadata_does_not_hide_valid_entry(self, run):
        invalid = (("id", "Bad ID", "id must match"), ("name", "line\nbreak", "name must be"),
                   ("category", ["fps"], "invalid category"), ("description", 7, "description must be"),
                   ("tested", [{"stage": "gameplay", "result": "passed"}], "tested[0].evidence: invalid tested record fields"),
                   ("tested", [{"stage": "gameplay", "result": "passed", "evidence": "ran", "date": "2026-02-30"}], "tested[0].date: tested date must be a valid calendar date"),
                   ("notes", "", "notes must be"), ("contributors", ["Ada", "ada"], "duplicate contributor"),
                   ("contributors", ["Alice", " alice "], "duplicate contributor"),
                   ("source", "file:///tmp/patch", "source must be an HTTPS URL"),
                   ("revision", True, "revision must be a positive integer"),
                   ("unexpected", "value", "invalid fields"))
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        for field, value, error in invalid:
            with self.subTest(field=field, value=value):
                bad = dict(self.entry, **{field: value})
                self.write_index([bad, self.entry])
                run.reset_mock()
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(self.advise("--list-verified"), 0)
                self.assertIn(f"Catalog entry 1 ('patch.toml'): rejected: {error}", output.getvalue())
                self.assertIn("Verified catalog entries: 1", output.getvalue())
                self.assertIn(f"Catalog entry 2: {self.catalog / 'patch.toml'}", output.getvalue())
                run.assert_called_once()

    @patch.object(suggest_patches.subprocess, "run")
    def test_advisor_identifies_the_invalid_test_record_and_keeps_neighbor(self, run):
        invalid = dict(self.entry, tested=[
            {"stage": "launch", "result": "passed", "evidence": "Reached title screen"},
            {"stage": "gameplay", "result": "passed", "evidence": "Saved", "date": "2026-02-30"},
        ])
        self.write_index([invalid, self.entry])
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 0)
        rendered = output.getvalue()
        self.assertIn("Catalog entry 1 ('patch.toml'): rejected: tested[1].date: tested date must be a valid calendar date", rendered)
        self.assertIn("Verified catalog entries: 1", rendered)
        run.assert_called_once()

    @patch.object(suggest_patches.subprocess, "run")
    def test_duplicate_verified_ids_are_rejected_without_blocking_other_ids(self, run):
        first = dict(self.entry, id="shared")
        second = dict(self.entry, id="shared")
        third = dict(self.entry, id="other")
        self.write_index([first, second, third])
        run.return_value = subprocess.CompletedProcess([], 0, VERIFIED, "")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 0)
        self.assertIn("Catalog entry 1 ('patch.toml'): rejected: duplicate verified id 'shared'", output.getvalue())
        self.assertIn("Catalog entry 2 ('patch.toml'): rejected: duplicate verified id 'shared'", output.getvalue())
        self.assertIn("Verified catalog entries: 1", output.getvalue())
        self.assertIn(f"Catalog entry 3: {self.catalog / 'patch.toml'}", output.getvalue())
        self.assertNotIn(f"Catalog entry 1: {self.catalog / 'patch.toml'}", output.getvalue())
        self.assertEqual(run.call_count, 3)
        other_version = dict(second, contentVersion="02.000.000")
        self.write_index([first, other_version])
        run.reset_mock()
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 0)
        self.assertIn("ID: shared", output.getvalue())
        run.assert_called_once()

    def test_duplicate_id_filter_visits_each_report_record_once(self):
        class CountingRecords(dict):
            lookups = 0
            iterations = 0

            def __getitem__(self, key):
                self.lookups += 1
                return super().__getitem__(key)

            def __iter__(self):
                self.iterations += 1
                return super().__iter__()

        duplicate_count = 1000
        records = CountingRecords({number: {"number": number, "status": "verified",
                                             "conversion_options": ["--patches"]}
                                   for number in range(1, duplicate_count + 2)})
        duplicates = [(number, {"patch": "patch.toml"}, Path("patch.toml"), {}, {"id": "shared"})
                      for number in range(1, duplicate_count + 1)]
        unique = (duplicate_count + 1, {"patch": "other.toml"}, Path("other.toml"), {}, {"id": "unique"})
        messages = []
        result = suggest_patches.filter_duplicate_verified_ids(duplicates + [unique], records, messages.append)
        self.assertEqual(result, [unique])
        self.assertEqual(records.lookups, duplicate_count)
        self.assertEqual(records.iterations, 0)
        self.assertEqual(len(messages), duplicate_count)
        self.assertEqual(records[1]["reason"], "duplicate verified id 'shared'")
        self.assertNotIn("conversion_options", records[1])

    @patch.object(suggest_patches.subprocess, "run")
    def test_list_verified_skips_individual_errors(self, run):
        bad = dict(self.entry, patch="missing.toml")
        wrong_hash = dict(self.entry, targets={"Media/Modules/module.prx": "0" * 64})
        self.write_index([bad, wrong_hash, self.entry, self.entry, self.entry])
        run.side_effect = [subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch"),
                           subprocess.CompletedProcess([], 1, "Verified 1 patches: 0 ok, 0 not-checked, 1 mismatch\n", ""),
                           subprocess.CompletedProcess([], 0, VERIFIED, "")]
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 0)
        self.assertIn("Catalog entry 1 ('missing.toml'): rejected", output.getvalue())
        self.assertIn("Catalog entry 2 ('patch.toml'): rejected: Media/Modules/module.prx: SHA-256 mismatch", output.getvalue())
        self.assertIn("Catalog entry 3 ('patch.toml'): relinker error (exit 2)", output.getvalue())
        self.assertIn("Catalog entry 4 ('patch.toml'): rejected by relinker", output.getvalue())
        self.assertIn("Verified catalog entries: 1", output.getvalue())
        self.assertIn(f"Catalog entry 5: {self.catalog / 'patch.toml'}", output.getvalue())
        self.assertEqual(run.call_count, 3)

    @patch.object(suggest_patches.subprocess, "run")
    def test_list_verified_no_match_keeps_exit_statuses(self, run):
        self.write_index([])
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--list-verified"), 1)
        self.assertIn("No verified catalog entries: no catalog entry", output.getvalue())
        run.assert_not_called()
        self.write_index()
        run.return_value = subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertEqual(self.advise("--list-verified"), 2)
        self.assertIn("No verified catalog entries: relinker errors occurred", errors.getvalue())

    @patch.object(suggest_patches.subprocess, "run")
    def test_not_checked_patch_is_not_recommended(self, run):
        run.return_value.returncode = 0
        run.return_value.stdout = "Verified 1 patches: 0 ok, 1 not-checked, 0 mismatch\n"
        self.assertEqual(self.advise(), 1)

    @patch.object(suggest_patches.subprocess, "run")
    def test_success_without_verification_summary_is_an_error(self, run):
        run.return_value.returncode = 0
        run.return_value.stdout = "unrecognized verifier"
        self.assertEqual(self.advise(), 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_relinker_argument_error_is_not_a_patch_rejection(self, run):
        run.return_value.returncode = 1
        run.return_value.stdout = ""
        run.return_value.stderr = "FAIL: invalid option"
        self.assertEqual(self.advise(), 2)

    @patch.object(suggest_patches.subprocess, "run")
    def test_conflicting_module_options_are_rejected_before_relinker(self, run):
        self.assertEqual(self.advise("--skip-sce-module", "--sce-module-path", str(self.root)), 2)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_skip_module_conflicts_are_rejected_before_catalog_lookup(self, run):
        conflicts = (
            ("--module-dir", "Media/Modules"),
            ("--executable", "eboot.bin"),
        )
        for catalog_entries in ([], [self.entry]):
            self.write_index(catalog_entries)
            for option, value in conflicts:
                for args in (("--skip-sce-module", option, value), (option, value, "--skip-sce-module")):
                    with self.subTest(catalog=bool(catalog_entries), args=args):
                        errors = io.StringIO()
                        run.reset_mock()
                        with contextlib.redirect_stderr(errors):
                            result = suggest_patches.main([
                                "--catalog", str(self.catalog), "--param-json", str(self.param),
                                "--input", str(self.input), "--relinker", str(self.relinker), *args,
                            ])
                        self.assertEqual(result, 2)
                        self.assertIn(f"--skip-sce-module conflicts with {option}", errors.getvalue())
                        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_uppercase_digest_and_conversion_options(self, run):
        self.additional_executable()
        self.entry["targets"]["picker/picker.bin"] = self.entry["targets"]["picker/picker.bin"].upper()
        self.write_index()
        run.return_value.returncode = 0
        run.return_value.stdout = VERIFIED
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--executable", "picker/picker.bin", "--sce-module-path", str(self.root)), 0)
        self.assertIn("--patches", output.getvalue())
        self.assertIn("--module-dir Media/Modules", output.getvalue())
        self.assertIn("--executable picker/picker.bin", output.getvalue())
        self.assertIn(suggest_patches.command_line(["--sce-module-path", str(self.root)]), output.getvalue())

    @patch.object(suggest_patches.subprocess, "run")
    def test_no_entries_for_title_is_distinct(self, run):
        self.write_index([])
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 1)
        self.assertIn("no catalog entry for TEST00001 01.000.000", output.getvalue())
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_version_miss_lists_distinct_unverified_versions_for_title(self, run):
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "03.000.000"}))
        first = dict(self.entry, contentVersion="02.000.000")
        duplicate = dict(self.entry, contentVersion="01.000.000")
        other_title = dict(self.entry, titleId="OTHER00001", contentVersion="99.000.000")
        self.write_index([first, duplicate, first, other_title])
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 1)
        rendered = output.getvalue()
        self.assertIn("Available content versions for TEST00001 (unverified): 01.000.000, 02.000.000", rendered)
        self.assertNotIn("99.000.000", rendered)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_version_hint_is_capped_and_unknown_titles_get_no_hint(self, run):
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "12.000.000"}))
        entries = [dict(self.entry, contentVersion=f"{number:02d}.000.000") for number in range(12)]
        self.write_index(entries)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 1)
        self.assertIn("Available content versions for TEST00001 (unverified): 00.000.000, 01.000.000, 02.000.000, 03.000.000, 04.000.000, 05.000.000, 06.000.000, 07.000.000, 08.000.000, 09.000.000 (+2 more)", output.getvalue())
        self.param.write_text(json.dumps({"titleId": "UNKNOWN01", "contentVersion": "01.000.000"}))
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise(), 1)
        self.assertNotIn("Available content versions", output.getvalue())
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_version_hint_does_not_change_json_contract(self, run):
        self.write_index([dict(self.entry, contentVersion="02.000.000")])
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--json"), 1)
        report = json.loads(output.getvalue())
        self.assertEqual(set(report), {"schemaVersion", "status", "entries"})
        self.assertNotIn("Available content versions", output.getvalue())
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_invalid_timeout_is_rejected_before_relinker(self, run):
        self.assertEqual(self.advise("--timeout-seconds", "0"), 2)
        run.assert_not_called()

    @patch.object(suggest_patches.subprocess, "run")
    def test_timeout_above_platform_limit_is_rejected_before_relinker(self, run):
        self.assertEqual(self.advise("--timeout-seconds", str(int(threading.TIMEOUT_MAX) + 1024)), 2)
        run.assert_not_called()


    def test_relative_path_rejects_unsafe_names(self):
        self.assertEqual(suggest_patches.relative_path("a/b.txt"), Path("a", "b.txt"))
        for name in ("", "/abs/x", "../x", "a/../x", "a\\b", "C:/x", None, "a\x00b"):
            with self.assertRaises(ValueError, msg=repr(name)):
                suggest_patches.relative_path(name)


    def test_unique_json_keys_rejects_duplicate_keys(self):
        self.assertEqual(suggest_patches.unique_json_keys([("a", 1), ("b", 2)]), {"a": 1, "b": 2})
        with self.assertRaises(ValueError):
            suggest_patches.unique_json_keys([("a", 1), ("a", 2)])


    def test_confined_keeps_files_under_the_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            (root / "inside.txt").write_text("x", encoding="utf-8")
            self.assertEqual(suggest_patches.confined(root, "inside.txt"), root / "inside.txt")
            with self.assertRaises(ValueError):
                suggest_patches.confined(root, "../outside.txt")

class PathErrorTests(unittest.TestCase):
    def test_symlink_loop_error_names_the_path(self):
        error = suggest_patches.path_error("a/b", OSError(errno.ELOOP, "too many levels"))
        self.assertIsInstance(error, ValueError)
        self.assertTrue(str(error).startswith("Symlink loop from 'a/b': "))

    def test_other_errors_keep_their_own_text(self):
        original = OSError(errno.ENOENT, "missing file")
        error = suggest_patches.path_error("a/b", original)
        self.assertIsInstance(error, ValueError)
        self.assertEqual(str(error), str(original))

    def test_windows_symlink_loop_code_is_a_loop(self):
        original = OSError(errno.EINVAL, "loop")
        original.winerror = 1921
        self.assertTrue(str(suggest_patches.path_error("p", original)).startswith("Symlink loop from 'p'"))


class ConversionArgumentsTests(unittest.TestCase):
    def test_minimal_arguments_only_name_the_patch_file(self):
        args = SimpleNamespace(skip_sce_module=False, sce_module_path=None, module_dir=[], executable=[])
        self.assertEqual(suggest_patches.conversion_arguments(args, Path("p.toml")), ["--patches", "p.toml"])

    def test_every_option_is_forwarded_in_order(self):
        args = SimpleNamespace(skip_sce_module=True, sce_module_path=Path("sce"), module_dir=["m1", "m2"], executable=["e1"])
        self.assertEqual(suggest_patches.conversion_arguments(args, Path("p.toml")), [
            "--patches", "p.toml", "--skip-sce-module", "--sce-module-path", "sce",
            "--module-dir", "m1", "--module-dir", "m2", "--executable", "e1"])


class ReadCatalogTests(unittest.TestCase):
    def write(self, directory, text):
        (Path(directory) / "index.json").write_text(text, encoding="utf-8")
        return Path(directory)

    def test_returns_the_entries_of_a_format_one_catalog(self):
        with tempfile.TemporaryDirectory() as directory:
            root = self.write(directory, '{"format": 1, "entries": [{"a": 1}]}')
            self.assertEqual(suggest_patches.read_catalog(root), [{"a": 1}])

    def test_wrong_shape_or_format_is_refused(self):
        for text in ("[]", '{"format": 1}', '{"format": 2, "entries": []}', '{"format": true, "entries": []}',
                     '{"format": 1, "entries": {}}', '{"format": 1, "entries": [], "extra": 1}'):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as directory:
                with self.assertRaisesRegex(ValueError, "format 1 and an entries array"):
                    suggest_patches.read_catalog(self.write(directory, text))

    def test_strict_numbers_refuse_non_finite_constants(self):
        text = '{"format": 1, "entries": [{"x": NaN}]}'
        with tempfile.TemporaryDirectory() as directory:
            root = self.write(directory, text)
            self.assertEqual(len(suggest_patches.read_catalog(root)), 1)
            with self.assertRaisesRegex(ValueError, "non-finite JSON number"):
                suggest_patches.read_catalog(root, strict_numbers=True)

    def test_missing_index_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(ValueError, "file missing or outside directory"):
                suggest_patches.read_catalog(Path(directory))


class LoadCatalogTests(unittest.TestCase):
    def catalog(self, directory, text):
        (Path(directory) / "index.json").write_text(text, encoding="utf-8")
        return Path(directory)

    def test_returns_numbered_entries_for_the_title_and_version(self):
        text = json.dumps({"format": 1, "entries": [
            {"titleId": "PPSA00001", "contentVersion": "01.00"},
            {"titleId": "PPSA00002", "contentVersion": "01.00"},
            "not an entry",
            {"titleId": "PPSA00001", "contentVersion": "01.01"},
            {"titleId": "PPSA00001", "contentVersion": "01.00", "id": "second"},
        ]})
        with tempfile.TemporaryDirectory() as directory:
            entries = suggest_patches.load_catalog(self.catalog(directory, text), "PPSA00001", "01.00")
        self.assertEqual([number for number, _ in entries], [1, 5])
        self.assertEqual(entries[1][1]["id"], "second")

    def test_no_match_gives_an_empty_list(self):
        with tempfile.TemporaryDirectory() as directory:
            root = self.catalog(directory, '{"format": 1, "entries": []}')
            self.assertEqual(suggest_patches.load_catalog(root, "PPSA00001", "01.00"), [])

    def test_duplicate_keys_and_non_finite_numbers_are_refused(self):
        for text, message in (('{"format": 1, "entries": [{"a": 1, "a": 2}]}', "duplicate JSON key"),
                              ('{"format": 1, "entries": [{"a": Infinity}]}', "non-finite JSON number")):
            with self.subTest(message=message), tempfile.TemporaryDirectory() as directory:
                with self.assertRaisesRegex(ValueError, message):
                    suggest_patches.load_catalog(self.catalog(directory, text), "PPSA00001", "01.00")


class PrintMetadataTests(unittest.TestCase):
    def render(self, metadata):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            suggest_patches.print_metadata(metadata)
        return output.getvalue()

    def test_empty_metadata_prints_nothing(self):
        self.assertEqual(self.render({}), "")

    def test_fields_are_printed_in_a_fixed_order(self):
        metadata = {"source": "https://example.com", "notes": "n", "revision": 2, "description": "d", "category": "fix", "name": "N", "id": "i"}
        self.assertEqual(self.render(metadata), "  ID: i\n  Name: N\n  Category: fix\n  Description: d\n  Revision: 2\n  Notes: n\n  Source: https://example.com\n")

    def test_contributors_and_tested_records_get_their_own_lines(self):
        metadata = {"contributors": ["a", "b"], "tested": [
            {"stage": "load", "result": "pass", "evidence": "log"},
            {"stage": "run", "result": "fail", "evidence": "video", "environment": "linux", "date": "2026-01-02"}]}
        self.assertEqual(self.render(metadata), "  Contributor: a\n  Contributor: b\n  Tested: load pass: log\n  Tested: run fail on linux (2026-01-02): video\n")


class ValidateMetadataTests(unittest.TestCase):
    def valid(self):
        return {
            "id": "fps-unlock", "name": "FPS unlock", "category": "fps", "description": "d", "notes": "n",
            "source": "https://example.com/patch", "revision": 2, "contributors": ["Ada", "Grace"],
            "tested": [{"stage": "launch", "result": "passed", "evidence": "log", "environment": "linux", "date": "2026-02-28"}],
        }

    def test_valid_metadata_is_returned_without_entry_core_fields(self):
        entry = {"titleId": "PPSA00001", "contentVersion": "01.00", "patch": "p.toml", "targets": {}, **self.valid()}
        self.assertEqual(suggest_patches.validate_metadata(entry), self.valid())
        self.assertEqual(suggest_patches.validate_metadata({"titleId": "PPSA00001"}), {})

    def test_contributor_duplicates_ignore_outer_whitespace_and_preserve_spelling(self):
        with self.assertRaisesRegex(ValueError, "duplicate contributor"):
            suggest_patches.validate_metadata({"contributors": ["Alice", " alice "]})
        contributors = [" Alice ", "Grace Hopper"]
        metadata = suggest_patches.validate_metadata({"contributors": contributors})
        self.assertEqual(metadata["contributors"], contributors)
        self.assertEqual(suggest_patches.validate_metadata({"contributors": ["Ada Lovelace", "Grace Hopper"]})[
            "contributors"], ["Ada Lovelace", "Grace Hopper"])

    def test_each_invalid_field_is_refused_with_its_message(self):
        cases = (
            ({"id": "Bad Id"}, "id must match"),
            ({"id": 3}, "id must match"),
            ({"name": "two\nlines"}, "name must be nonempty single-line text"),
            ({"category": "nope"}, "invalid category"),
            ({"source": "http://example.com"}, "source must be an HTTPS URL"),
            ({"source": "https://"}, "source must be an HTTPS URL"),
            ({"source": "https://example.invalid:99999/project"}, "source must be an HTTPS URL"),
            ({"source": "https://example.invalid:service/project"}, "source must be an HTTPS URL"),
            ({"revision": 0}, "revision must be a positive integer"),
            ({"revision": True}, "revision must be a positive integer"),
            ({"contributors": []}, "contributors must be a nonempty array"),
            ({"contributors": ["Ada", "ada"]}, "duplicate contributor"),
            ({"tested": []}, "tested must be a nonempty array"),
            ({"tested": [{"stage": "launch", "result": "passed"}]}, "invalid tested record fields"),
            ({"tested": [{"stage": "launch", "result": "passed", "evidence": "e", "extra": 1}]}, "invalid tested record fields"),
            ({"tested": [{"stage": "nope", "result": "passed", "evidence": "e"}]}, "invalid tested stage or result"),
            ({"tested": [{"stage": "launch", "result": "nope", "evidence": "e"}]}, "invalid tested stage or result"),
            ({"tested": [{"stage": "launch", "result": "passed", "evidence": "e", "date": "2026-1-1"}]}, "tested date must be YYYY-MM-DD"),
            ({"tested": [{"stage": "launch", "result": "passed", "evidence": "e", "date": "2026-02-30"}]}, "valid calendar date"),
        )
        for change, message in cases:
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, message):
                suggest_patches.validate_metadata(change)

    def test_source_accepts_valid_default_and_ipv6_ports(self):
        for source in ("https://example.invalid/project", "https://example.invalid:443/project",
                       "https://[2001:db8::1]:8443/project"):
            with self.subTest(source=source):
                self.assertEqual(suggest_patches.validate_metadata({"source": source}), {"source": source})

    def test_tested_errors_identify_the_record_and_field(self):
        valid = {"stage": "launch", "result": "passed", "evidence": "Reached title screen"}
        for index in (0, 1):
            records = [dict(valid), dict(valid)]
            records[index]["date"] = "2026-02-30"
            with self.subTest(index=index), self.assertRaisesRegex(
                    ValueError, rf"tested\[{index}\]\.date: tested date must be a valid calendar date"):
                suggest_patches.validate_metadata({"tested": records})
        invalid_records = (
            ({"result": "passed", "evidence": "ran"}, "stage"),
            ({"stage": "launch", "evidence": "ran"}, "result"),
            ({"stage": "launch", "result": "passed", "evidence": ""}, "evidence"),
        )
        for record, field in invalid_records:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, rf"tested\[0\]\.{field}:"):
                suggest_patches.validate_metadata({"tested": [record]})


class ValidateEntryTests(unittest.TestCase):
    DIGEST = "A" * 64

    def setup(self, directory, patch_text='format = 1\n[[patch]]\ntarget = "eboot.bin"\n'):
        (Path(directory) / "p.toml").write_text(patch_text, encoding="utf-8")
        return {"titleId": "PPSA00001", "contentVersion": "01.00", "patch": "p.toml", "targets": {"eboot.bin": self.DIGEST}}

    def test_valid_entry_returns_the_patch_lowercase_digests_and_metadata(self):
        with tempfile.TemporaryDirectory() as directory:
            entry = self.setup(directory)
            entry["name"] = "Name"
            patch, targets, metadata = suggest_patches.validate_entry(Path(directory), entry)
            self.assertEqual(patch, (Path(directory) / "p.toml").resolve())
            self.assertEqual(targets, {"eboot.bin": "a" * 64})
            self.assertEqual(metadata, {"name": "Name"})

    def test_patch_format_is_checked_before_relinker_verification(self):
        for prefix in ("", "format = 2\n", "format = true\n"):
            with self.subTest(prefix=prefix), tempfile.TemporaryDirectory() as directory:
                entry = self.setup(directory, prefix + '[[patch]]\ntarget = "eboot.bin"\n')
                with self.assertRaisesRegex(ValueError, "patch file must have format 1"):
                    suggest_patches.validate_entry(Path(directory), entry)

    def test_missing_or_unknown_fields_are_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            entry = self.setup(directory)
            del entry["targets"]
            with self.assertRaisesRegex(ValueError, "invalid fields"):
                suggest_patches.validate_entry(Path(directory), entry)

    def test_missing_and_unknown_fields_are_named_in_stable_order(self):
        with tempfile.TemporaryDirectory() as directory:
            entry = self.setup(directory)
            del entry["targets"]
            entry["surprise"] = 1
            entry["descripton"] = "typo"
            with self.assertRaisesRegex(ValueError, r"invalid fields \(missing: targets; unknown: descripton, surprise\)"):
                suggest_patches.validate_entry(Path(directory), entry)

    def test_targets_must_be_a_nonempty_object_of_sha256_digests(self):
        for targets, message in (({}, "targets must be a nonempty object"), ([], "targets must be a nonempty object"),
                                 ({"eboot.bin": "abc"}, "invalid target digest"), ({"eboot.bin": 5}, "invalid target digest")):
            with self.subTest(targets=targets), tempfile.TemporaryDirectory() as directory:
                entry = self.setup(directory)
                entry["targets"] = targets
                with self.assertRaisesRegex(ValueError, message):
                    suggest_patches.validate_entry(Path(directory), entry)

    def test_patch_file_must_name_targets_that_match_the_digests(self):
        for text, message in (("", "patch file has no valid targets"), ("patch = [1]\n", "patch file has no valid targets"),
                              ('[[patch]]\ntarget = "other.bin"\n', "target hashes must cover exactly the patch targets"),
                              ('[[patch]]\ntarget = "eboot.bin"\n[[patch]]\ntarget = "extra.bin"\n', "target hashes must cover exactly the patch targets")):
            with self.subTest(text=text), tempfile.TemporaryDirectory() as directory:
                entry = self.setup(directory, text)
                with self.assertRaisesRegex(ValueError, message):
                    suggest_patches.validate_entry(Path(directory), entry)


class ClosedPipeTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="patch advisor closed pipe-")
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        self.catalog = self.root / "catalog"
        self.catalog.mkdir()
        self.input = self.root / "eboot.bin"
        self.input.write_bytes(b"main executable")
        self.module = self.root / "Media" / "Modules" / "module.prx"
        self.module.parent.mkdir(parents=True)
        self.module.write_bytes(b"module version one")
        self.param = self.root / "param.json"
        self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "01.000.000"}))
        self.relinker = self.root / "relinker"
        self.relinker.write_bytes(b"fixture")
        (self.catalog / "patch.toml").write_text('format = 1\n[[patch]]\ntarget = "Media/Modules/module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        entry = {"titleId": "TEST00001", "contentVersion": "01.000.000", "patch": "patch.toml",
                 "targets": {"Media/Modules/module.prx": hashlib.sha256(self.module.read_bytes()).hexdigest()}}
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": [entry]}))

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        for options in ([], ["--json"]):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                stream = os.fdopen(write_fd, "w", encoding="utf-8")
                errors = io.StringIO()
                try:
                    with patch.object(suggest_patches.subprocess, "run") as run:
                        run.return_value.returncode = 0
                        run.return_value.stdout = VERIFIED
                        run.return_value.stderr = ""
                        with patch.object(sys, "stdout", stream), patch.object(sys, "stderr", errors):
                            code = suggest_patches.main(["--catalog", str(self.catalog), "--param-json", str(self.param),
                                                         "--input", str(self.input), "--relinker", str(self.relinker),
                                                         "--module-dir", "Media/Modules", *options])
                    self.assertEqual(code, 0)
                    self.assertEqual(errors.getvalue(), "")
                finally:
                    stream.close()

    def test_write_stdout_ignores_absent_stdout(self):
        original = suggest_patches.sys.stdout
        try:
            suggest_patches.sys.stdout = None
            suggest_patches.write_stdout("output")
        finally:
            suggest_patches.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = suggest_patches.sys.stdout
        try:
            broken = BrokenPipe()
            suggest_patches.sys.stdout = broken
            with patch.object(suggest_patches.os, "open", side_effect=OSError(24, "too many open files")):
                suggest_patches.write_stdout("output")
            self.assertIsNot(suggest_patches.sys.stdout, broken)
            suggest_patches.sys.stdout.flush()
        finally:
            suggest_patches.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = suggest_patches.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            suggest_patches.sys.stdout = broken
            with patch.object(suggest_patches.os, "open", return_value=devnull), \
                    patch.object(suggest_patches.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                suggest_patches.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(suggest_patches.sys.stdout, broken)
            suggest_patches.sys.stdout.flush()
        finally:
            suggest_patches.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
