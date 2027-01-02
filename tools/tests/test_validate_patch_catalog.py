import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import validate_patch_catalog


class CatalogValidatorTests(unittest.TestCase):
    def test_target_path_cannot_contain_nul(self):
        self.patch.write_text('format = 1\n[[patch]]\ntarget = "mod\\u0000ule.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry["targets"] = {"mod\x00ule.prx": "0" * 64}
        result, output, errors = self.run_validator()
        self.assertEqual(result, 2)
        self.assertEqual(output, "")
        self.assertIn("invalid relative path", errors)

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="patch catalog validation-")
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.catalog = self.root / "catalog"
        self.catalog.mkdir()
        self.patch = self.catalog / "patch.toml"
        self.patch.write_text('format = 1\n[[patch]]\ntarget = "module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry = {"titleId": "TEST00001", "contentVersion": "01.000.000", "patch": "patch.toml",
                      "targets": {"module.prx": hashlib.sha256(b"module").hexdigest()}}

    def run_validator(self, entries=None, *options):
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": entries if entries is not None else [self.entry]}))
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            result = validate_patch_catalog.main(["--catalog", str(self.catalog), *options])
        return result, output.getvalue(), errors.getvalue()

    def test_valid_legacy_and_metadata_entries_need_no_game_files(self):
        newer = dict(self.entry, id="sample_fix", name="Sample fix", category="compatibility",
                     revision=2, description="Changes one byte",
                     tested=[{"stage": "verification", "result": "passed", "evidence": "Synthetic fixture"}])
        newer["contentVersion"] = "02.000.000"
        with patch.object(validate_patch_catalog.suggest_patches.subprocess, "run") as run:
            result, output, errors = self.run_validator([self.entry, newer])
        self.assertEqual((result, output, errors), (0, "Catalog validation: 2 entries valid.\n", ""))
        run.assert_not_called()

    def test_empty_catalog_is_valid(self):
        self.assertEqual(self.run_validator([]), (0, "Catalog validation: 0 entries valid.\n", ""))

    def test_opt_in_evidence_summary_counts_valid_entries_once_per_bucket(self):
        launch = dict(self.entry, tested=[
            {"stage": "launch", "result": "passed", "evidence": "Started"},
            {"stage": "launch", "result": "passed", "evidence": "Started again"},
        ])
        gameplay = dict(self.entry, titleId="OTHER0001", tested=[
            {"stage": "gameplay", "result": "partial", "evidence": "Reached the menu"},
        ])
        no_evidence = dict(self.entry, titleId="THIRD0001")
        invalid = dict(self.entry, titleId="FOURTH001", tested=[{"stage": "launch", "result": "passed"}])
        entries = [launch, gameplay, no_evidence, invalid]
        result, output, errors = self.run_validator(entries, "--summary")
        self.assertEqual(result, 2)
        self.assertIn("Entries with evidence: 2", output)
        self.assertIn("Entries without evidence: 1", output)
        self.assertIn("launch: passed 1, failed 0, partial 0", output)
        self.assertIn("gameplay: passed 0, failed 0, partial 1", output)
        self.assertIn("Invalid entries excluded: 1", output)
        self.assertIn("invalid tested record fields", errors)
        self.assertIn("Catalog validation: 1 invalid of 4 entries.", errors)

        result, output, errors = self.run_validator(entries, "--json", "--summary")
        self.assertEqual(result, 2)
        self.assertEqual(errors, "")
        summary = json.loads(output)["evidenceSummary"]
        self.assertEqual((summary["entriesWithEvidence"], summary["entriesWithoutEvidence"],
                          summary["invalidEntriesExcluded"]), (2, 1, 1))
        self.assertEqual(summary["byStage"], {"verification": 0, "conversion": 0, "launch": 1, "gameplay": 1})
        self.assertEqual(summary["byResult"], {"passed": 1, "failed": 0, "partial": 1})
        self.assertEqual(summary["byStageAndResult"]["launch"]["passed"], 1)
        self.assertEqual(summary["byStageAndResult"]["gameplay"]["partial"], 1)

    def test_summary_flag_keeps_empty_catalog_exit_status(self):
        result, output, errors = self.run_validator([], "--summary")
        self.assertEqual(result, 0)
        self.assertEqual(errors, "")
        self.assertIn("Entries with evidence: 0", output)
        self.assertIn("Catalog validation: 0 entries valid.", output)

    def test_byte_order_mark_is_accepted(self):
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": [self.entry]}), encoding="utf-8-sig")
        self.patch.write_text('format = 1\n[[patch]]\ntarget = "module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n', encoding="utf-8-sig")
        result, output, errors = self.run_validator()
        self.assertEqual((result, output, errors), (0, "Catalog validation: 1 entries valid.\n", ""))

    def test_invalid_entries_are_all_reported_even_for_unrelated_titles(self):
        missing = dict(self.entry, titleId="OTHER0001", patch="missing.toml")
        malformed = dict(self.entry, titleId="THIRD0001", category="not-a-category")
        result, output, errors = self.run_validator([missing, self.entry, malformed])
        self.assertEqual(result, 2)
        self.assertEqual(output, "")
        self.assertIn("Catalog entry 1 ('missing.toml'): invalid:", errors)
        self.assertIn("Catalog entry 3 ('patch.toml'): invalid: invalid category", errors)
        self.assertIn("Catalog validation: 2 invalid of 3 entries.", errors)

    def test_duplicate_id_is_scoped_to_title_and_version_even_across_revisions(self):
        first = dict(self.entry, id="sample_fix", revision=1)
        second = dict(self.entry, id="sample_fix", revision=2)
        result, _, errors = self.run_validator([first, second])
        self.assertEqual(result, 2)
        self.assertIn("duplicate id 'sample_fix' for TEST00001 01.000.000 may match entry 1", errors)
        second["contentVersion"] = "02.000.000"
        self.assertEqual(self.run_validator([first, second])[0], 0)

    def test_same_id_can_describe_mutually_exclusive_builds(self):
        first = dict(self.entry, id="sample_fix")
        second = dict(self.entry, id="sample_fix", targets={"module.prx": "a" * 64})
        self.assertEqual(self.run_validator([first, second])[0], 0)

    def test_same_id_on_disjoint_targets_can_match_one_build(self):
        first = dict(self.entry, id="sample_fix")
        (self.catalog / "other.toml").write_text('format = 1\n[[patch]]\ntarget = "other.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        second = dict(self.entry, id="sample_fix", patch="other.toml", targets={"other.prx": "a" * 64})
        result, _, errors = self.run_validator([first, second])
        self.assertEqual(result, 2)
        self.assertIn("may match entry 1", errors)

    def test_duplicate_id_checks_prior_conflicting_entries(self):
        first = dict(self.entry, id="sample_fix")
        (self.catalog / "other.toml").write_text(self.patch.read_text().replace("module.prx", "other.prx"))
        second = dict(first, patch="other.toml", targets={"other.prx": "a" * 64})
        third = dict(first, targets={"module.prx": "b" * 64})
        self.assertEqual(self.run_validator([first, third])[0], 0)
        _, _, errors = self.run_validator([first, dict(second, category="invalid"), third])
        self.assertIn("invalid category", errors)
        self.assertNotIn("duplicate id", errors)

        result, _, errors = self.run_validator([first, second, third])
        self.assertEqual(result, 2)
        self.assertIn("may match entry 1", errors)
        self.assertIn("may match entry 2", errors)
        self.assertIn("2 invalid of 3 entries", errors)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(validate_patch_catalog.validate(self.catalog, json_output=True), 2)
        report = json.loads(output.getvalue())
        self.assertEqual(report["invalid"], 2)
        self.assertEqual([entry["valid"] for entry in report["entries"]], [True, False, False])
        self.assertIn("may match entry 2", report["entries"][2]["error"])

    def test_target_path_must_be_relative(self):
        self.patch.write_text('format = 1\n[[patch]]\ntarget = "../outside.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry["targets"] = {"../outside.prx": "0" * 64}
        result, _, errors = self.run_validator()
        self.assertEqual(result, 2)
        self.assertIn("invalid relative path: '../outside.prx'", errors)
        self.patch.write_text('format = 1\n[[patch]]\ntarget = "C:/outside.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        self.entry["targets"] = {"C:/outside.prx": "0" * 64}
        self.assertIn("invalid relative path: 'C:/outside.prx'", self.run_validator()[2])

    def test_patch_path_cannot_escape_catalog(self):
        outside = self.root / "outside.toml"
        outside.write_bytes(self.patch.read_bytes())
        self.entry["patch"] = "../outside.toml"
        result, _, errors = self.run_validator()
        self.assertEqual(result, 2)
        self.assertIn("invalid relative path: '../outside.toml'", errors)

    def test_malformed_metadata_and_target_coverage_are_reported(self):
        malformed = dict(self.entry, tested=[{"stage": "launch", "result": "passed"}])
        uncovered = dict(self.entry, titleId="OTHER0001", targets={"other.prx": "0" * 64})
        result, _, errors = self.run_validator([malformed, uncovered])
        self.assertEqual(result, 2)
        self.assertIn("invalid tested record fields", errors)
        self.assertIn("target hashes must cover exactly the patch targets", errors)

    def test_outer_whitespace_contributor_duplicates_are_rejected(self):
        entry = dict(self.entry, contributors=["Alice", " alice "])
        result, output, errors = self.run_validator([entry])
        self.assertEqual(result, 2)
        self.assertEqual(output, "")
        self.assertIn("duplicate contributor", errors)

    def test_test_record_error_identifies_index_and_field_without_rejecting_neighbor(self):
        invalid = dict(self.entry, tested=[
            {"stage": "launch", "result": "passed", "evidence": "Reached title screen"},
            {"stage": "gameplay", "result": "passed", "evidence": "Saved", "date": "2026-02-30"},
        ])
        result, output, errors = self.run_validator([invalid, self.entry])
        self.assertEqual(result, 2)
        self.assertEqual(output, "")
        self.assertIn("Catalog entry 1 ('patch.toml'): invalid: tested[1].date: tested date must be a valid calendar date", errors)
        self.assertNotIn("Catalog entry 2 ('patch.toml'): invalid", errors)

    def test_missing_and_unknown_fields_are_reported_in_text_and_json(self):
        invalid = dict(self.entry, descripton="typo")
        del invalid["targets"]
        expected = "invalid fields (missing: targets; unknown: descripton)"
        result, output, errors = self.run_validator([invalid, self.entry])
        self.assertEqual(result, 2)
        self.assertEqual(output, "")
        self.assertIn(f"Catalog entry 1 ('patch.toml'): invalid: {expected}", errors)
        self.assertNotIn("Catalog entry 2 ('patch.toml'): invalid", errors)
        (self.catalog / "index.json").write_text(json.dumps({"format": 1, "entries": [invalid, self.entry]}))
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(validate_patch_catalog.main(["--catalog", str(self.catalog), "--json"]), 2)
        report = json.loads(output.getvalue())
        self.assertEqual(report["entries"][0]["error"], expected)
        self.assertTrue(report["entries"][1]["valid"])

    def test_patch_file_requires_format_one(self):
        self.patch.write_text('[[patch]]\ntarget = "module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\n')
        result, _, errors = self.run_validator()
        self.assertEqual(result, 2)
        self.assertIn("patch file must have format 1", errors)

    def test_malformed_entry_and_index_report_errors(self):
        result, _, errors = self.run_validator([None, self.entry])
        self.assertEqual(result, 2)
        self.assertIn("Catalog entry 1: invalid: entry must be an object", errors)
        (self.catalog / "index.json").write_text('{"format": 2, "entries": []}')
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            result = validate_patch_catalog.main(["--catalog", str(self.catalog)])
        self.assertEqual(result, 2)
        self.assertIn("catalog must have format 1", errors.getvalue())

    def test_duplicate_json_key_is_rejected(self):
        index = self.catalog / "index.json"
        digest = self.entry["targets"]["module.prx"]
        content = ('{"format":1,"entries":[{"titleId":"TEST00001","contentVersion":"01.000.000",'
                   '"patch":"missing.toml","patch":"patch.toml","targets":{"module.prx":"'
                   f'{digest}' '"}}]}')
        index.write_text(content)
        result = subprocess.run([sys.executable, str(Path(validate_patch_catalog.__file__)),
                                 "--catalog", str(self.catalog)], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("Catalog validation: duplicate JSON key 'patch'", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(index.read_text(), content)

    def test_deeply_nested_index_is_reported_without_traceback(self):
        index = self.catalog / "index.json"
        content = '{"format": 1, "entries": ' + "[" * 200000 + "]" * 200000 + "}"
        index.write_text(content)
        result = subprocess.run([sys.executable, str(Path(validate_patch_catalog.__file__)),
                                 "--catalog", str(self.catalog)], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("Catalog validation: index.json is nested too deeply", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(index.read_text(), content)

    def test_deeply_nested_patch_file_is_reported_without_traceback(self):
        self.run_validator()
        content = 'format = 1\n[[patch]]\ntarget = "module.prx"\nva = 0x1000\nexpected = "00"\nvalue = "01"\nextra = ' + "[" * 3000 + "0" + "]" * 3000 + "\n"
        self.patch.write_text(content)
        result = subprocess.run([sys.executable, str(Path(validate_patch_catalog.__file__)),
                                 "--catalog", str(self.catalog)], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("Catalog entry 1 ('patch.toml'): invalid: entry or patch file is nested too deeply", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(self.patch.read_text(), content)

    def test_catalog_json_errors_name_the_index(self):
        index = self.catalog / "index.json"
        index.write_text("{not json", encoding="utf-8")
        expected = str(index.resolve())
        command = [sys.executable, str(Path(validate_patch_catalog.__file__)), "--catalog", str(self.catalog)]
        result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("Catalog validation: Expecting property name", result.stderr)
        self.assertTrue(result.stderr.rstrip().endswith(f"(input: {expected})"), result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        result = subprocess.run([*command, "--json"], capture_output=True, text=True, encoding="utf-8", timeout=20)
        self.assertEqual(result.returncode, 2)
        error = json.loads(result.stdout)["error"]
        self.assertIn("Expecting property name", error)
        self.assertTrue(error.endswith(f"(input: {expected})"), error)

    def test_catalog_symlink_loop_is_reported_without_traceback(self):
        loop = self.root / "loop"
        try:
            loop.symlink_to(loop)
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        result = subprocess.run([sys.executable, str(Path(validate_patch_catalog.__file__)),
                                 "--catalog", str(loop)], capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn("Catalog validation:", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertTrue(loop.is_symlink())


    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = validate_patch_catalog.sys.stdout
        try:
            broken = BrokenPipe()
            validate_patch_catalog.sys.stdout = broken
            with patch.object(validate_patch_catalog.os, "open", side_effect=OSError(24, "too many open files")):
                validate_patch_catalog.write_stdout("validation output")
            self.assertIsNot(validate_patch_catalog.sys.stdout, broken)
            validate_patch_catalog.sys.stdout.flush()
        finally:
            validate_patch_catalog.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = validate_patch_catalog.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            validate_patch_catalog.sys.stdout = broken
            with patch.object(validate_patch_catalog.os, "open", return_value=devnull), \
                    patch.object(validate_patch_catalog.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                validate_patch_catalog.write_stdout("validation output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(validate_patch_catalog.sys.stdout, broken)
            validate_patch_catalog.sys.stdout.flush()
        finally:
            validate_patch_catalog.sys.stdout = original

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        index = self.catalog / "index.json"
        index.write_text(json.dumps({"format": 1, "entries": [self.entry]}), encoding="utf-8")
        command = [sys.executable, str(Path(validate_patch_catalog.__file__)), "--catalog", str(self.catalog)]
        for options, code in (([], 0), (["--json"], 0)):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([*command, *options], stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, code, result.stderr)
                self.assertEqual(result.stderr, b"")
        index.write_text("{not json", encoding="utf-8")
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        try:
            result = subprocess.run([*command, "--json"], stdout=write_fd, stderr=subprocess.PIPE)
        finally:
            os.close(write_fd)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertEqual(result.stderr, b"")


class UniqueKeyTests(unittest.TestCase):
    def test_unique_json_keys_keeps_distinct_names(self):
        self.assertEqual(validate_patch_catalog.unique_json_keys([('a', 1), ('b', 2)]), {'a': 1, 'b': 2})

    def test_unique_json_keys_refuses_a_duplicate_name(self):
        with self.assertRaisesRegex(ValueError, 'duplicate JSON key'):
            validate_patch_catalog.unique_json_keys([('a', 1), ('a', 2)])


if __name__ == "__main__":
    unittest.main()
