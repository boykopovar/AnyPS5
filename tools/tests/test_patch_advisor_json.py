import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_suggest_patches as fixtures
from test_suggest_patches import suggest_patches, VERIFIED


class PatchAdvisorJsonTests(unittest.TestCase):
    def test_json_directory_resolution_errors_are_controlled(self):
        original = suggest_patches.Path.resolve
        windows_loop = OSError(22, "The name of the file cannot be resolved by the system", "loop")
        windows_loop.winerror = 1921
        for option in ("--catalog", "--sce-module-path"):
            target = self.root / "directory-loop"
            for failure in (RuntimeError("Symlink loop from fixture directory"), windows_loop):
                with self.subTest(option=option, failure=type(failure).__name__):
                    def resolve(path, *args, **kwargs):
                        if path == target:
                            raise failure
                        return original(path, *args, **kwargs)
                    with patch.object(suggest_patches.Path, "resolve", resolve):
                        code, data = self.run_json(option, str(target), side_effect=AssertionError("verification ran"))
                    self.assertEqual((code, data["status"], data["entries"]), (2, "error", []))
                    self.assertIn("Symlink loop", data["error"])

    def test_nonfinite_catalog_and_parameters_emit_strict_json_errors(self):
        def reject_constant(value):
            raise ValueError("non-standard JSON token: " + value)
        for token in ("NaN", "Infinity", "-Infinity", "1e999", "-1e999"):
            for location in ("catalog", "parameters"):
                with self.subTest(token=token, location=location):
                    self.write_index()
                    self.param.write_text(json.dumps({"titleId": "TEST00001", "contentVersion": "01.000.000"}))
                    if location == "catalog":
                        path = self.catalog / "index.json"
                        path.write_text(path.read_text().replace('"patch.toml"', token))
                    else:
                        self.param.write_text('{"titleId":"TEST00001","contentVersion":"01.000.000","extra":' + token + '}')
                    output, errors = io.StringIO(), io.StringIO()
                    with patch.object(suggest_patches.subprocess, "run", side_effect=AssertionError("verification ran")), \
                            contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                        code = self.advise("--json")
                    data = json.loads(output.getvalue(), parse_constant=reject_constant)
                    self.assertEqual((code, data["status"], data["entries"]), (2, "error", []))
                    self.assertIn("non-finite JSON number", data["error"])
                    self.assertNotIn("Traceback", errors.getvalue())

    def run_json(self, *extra, **run):
        output = io.StringIO()
        with patch.object(suggest_patches.subprocess, "run", **run), contextlib.redirect_stdout(output):
            code = self.advise("--json", *extra)
        return code, json.loads(output.getvalue())

    def test_json_records_every_decision(self):
        verified = subprocess.CompletedProcess([], 0, VERIFIED, "warn")
        self.entry["id"] = "fix"
        other = dict(self.entry, id="other")
        stale = dict(self.entry, targets={"Media/Modules/module.prx": "0" * 64})
        invalid = dict(self.entry, category="unknown")
        self.write_index([self.entry, stale, invalid, other, other, dict(self.entry, id="slow")])
        code, data = self.run_json(side_effect=[verified, verified, verified, subprocess.TimeoutExpired([], 7)])
        self.assertEqual(code, 0)
        self.assertEqual(data["schemaVersion"], 1)
        self.assertEqual(data["status"], "recommended")
        self.assertEqual(data["recommended_entry"], 1)
        first, second, third, fourth, fifth, sixth = data["entries"]
        self.assertEqual(first, {"number": 1, "patch": "patch.toml", "status": "verified",
                                 "targets": self.entry["targets"], "metadata": {"id": "fix"},
                                 "conversion_options": ["--patches", str(self.catalog / "patch.toml"),
                                                        "--module-dir", "Media/Modules"],
                                 "verification": {"exit_code": 0, "summary": [1, 1, 0, 0],
                                                  "stdout": VERIFIED, "stderr": "warn"}})
        self.assertEqual((second["status"], second["reason"].startswith("Media/Modules/module.prx")), ("rejected", True))
        self.assertEqual((third["status"], third["reason"]), ("rejected", "invalid category"))
        for record in (fourth, fifth):
            self.assertEqual((record["status"], record["reason"]), ("rejected", "duplicate verified id 'other'"))
        self.assertEqual((sixth["status"], sixth["reason"]), ("rejected", "verification_timeout"))
        for record in (second, third, fourth, fifth, sixth):
            self.assertNotIn("conversion_options", record)

    def test_json_names_missing_and_unknown_catalog_fields(self):
        invalid = dict(self.entry, descripton="typo")
        del invalid["targets"]
        self.write_index([invalid, self.entry])
        code, data = self.run_json(return_value=subprocess.CompletedProcess([], 0, VERIFIED, ""))
        self.assertEqual(code, 0)
        self.assertEqual(data["entries"][0]["reason"], "invalid fields (missing: targets; unknown: descripton)")
        self.assertEqual(data["entries"][1]["status"], "verified")

    def test_json_failure_statuses(self):
        self.write_index([dict(self.entry, contentVersion="02.000.000")])
        self.assertEqual(self.run_json(), (1, {"schemaVersion": 1, "status": "no_match", "entries": []}))
        self.write_index()
        code, data = self.run_json(return_value=subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch"))
        self.assertEqual((code, data["schemaVersion"], data["status"], data["error"]),
                         (2, 1, "error", "relinker errors occurred"))
        self.assertEqual((data["entries"][0]["status"], data["entries"][0].get("reason")),
                         ("rejected", "relinker_error"))
        self.param.write_text("[]")
        self.assertEqual(self.run_json(), (2, {"schemaVersion": 1, "status": "error", "entries": [],
                                              "error": "param.json must be an object"}))

    def test_json_module_conflicts_fail_before_catalog_verification(self):
        self.write_index([self.entry])
        conflicts = (("--module-dir", "Media/Modules"), ("--executable", "eboot.bin"))
        for option, value in conflicts:
            for arguments in (("--skip-sce-module", option, value), (option, value, "--skip-sce-module")):
                with self.subTest(arguments=arguments):
                    output = io.StringIO()
                    with patch.object(suggest_patches.subprocess, "run", side_effect=AssertionError("verification ran")), \
                            contextlib.redirect_stdout(output):
                        code = suggest_patches.main([
                            "--catalog", str(self.catalog), "--param-json", str(self.param),
                            "--input", str(self.input), "--relinker", str(self.relinker),
                            "--json", *arguments,
                        ])
                    data = json.loads(output.getvalue())
                    self.assertEqual(code, 2)
                    self.assertEqual(data["status"], "error")
                    self.assertIn(f"--skip-sce-module conflicts with {option}", data["error"])
                    self.assertEqual(data["entries"], [])

    def test_json_verification_rejection_reasons(self):
        mismatch_out = ("mismatch: Media/Modules/module.prx va=0x1000 off=0x1000 expected 00 found 01\n"
                        "Verified 1 patches: 0 ok, 0 not-checked, 1 mismatch\n")
        unconfirmed_out = ("not-checked: Media/Modules/module.prx va=0x1000 "
                           "(module, or executable not named with --executable)\n"
                           "Verified 1 patches: 0 ok, 1 not-checked, 0 mismatch\n")
        mismatch = subprocess.CompletedProcess([], 1, mismatch_out, "")
        relinker_error = subprocess.CompletedProcess([], 2, "", "FAIL: invalid patch\n")
        unconfirmed = subprocess.CompletedProcess([], 0, unconfirmed_out, "")
        verified = subprocess.CompletedProcess([], 0, VERIFIED, "")
        self.write_index([self.entry, self.entry, self.entry, self.entry])
        code, data = self.run_json(side_effect=[mismatch, relinker_error, unconfirmed, verified])
        self.assertEqual((code, data["status"], data["recommended_entry"]), (0, "recommended", 4))
        first, second, third, fourth = data["entries"]
        self.assertEqual(first, {"number": 1, "patch": "patch.toml", "status": "rejected",
                                 "reason": "verification_mismatch",
                                 "verification": {"exit_code": 1, "summary": [1, 0, 0, 1],
                                                  "stdout": mismatch_out, "stderr": ""}})
        self.assertEqual(second, {"number": 2, "patch": "patch.toml", "status": "rejected",
                                  "reason": "relinker_error",
                                  "verification": {"exit_code": 2, "summary": None,
                                                   "stdout": "", "stderr": "FAIL: invalid patch\n"}})
        self.assertEqual(third, {"number": 3, "patch": "patch.toml", "status": "rejected",
                                 "reason": "verification_unconfirmed",
                                 "verification": {"exit_code": 0, "summary": [1, 0, 1, 0],
                                                  "stdout": unconfirmed_out, "stderr": ""}})
        self.assertEqual(fourth["status"], "verified")
        self.assertNotIn("reason", fourth)
        for summary_line, expected_summary in (
            ("Verified 0 patches: 0 ok, 0 not-checked, 0 mismatch\n", [0, 0, 0, 0]),
            ("Verified 2 patches: 1 ok, 0 not-checked, 0 mismatch\n", [2, 1, 0, 0]),
            ("Verified 1 patches: 0 ok, 1 not-checked, 0 mismatch\n", [1, 0, 1, 0]),
            ("Verified 1 patches: 0 ok, 0 not-checked, 1 mismatch\n", [1, 0, 0, 1]),
        ):
            with self.subTest(summary_line=summary_line):
                self.write_index()
                code, data = self.run_json(return_value=subprocess.CompletedProcess([], 0, summary_line, ""))
                self.assertEqual((code, data["status"]), (1, "rejected"))
                self.assertEqual(data["entries"], [{"number": 1, "patch": "patch.toml", "status": "rejected",
                                                    "reason": "verification_unconfirmed",
                                                    "verification": {"exit_code": 0, "summary": expected_summary,
                                                                     "stdout": summary_line, "stderr": ""}}])
        for process, expected_error in (
            (subprocess.CompletedProcess([], 0, "unrecognized verifier\n", ""), "relinker produced no verification summary"),
            (subprocess.CompletedProcess([], 1, "", "FAIL: invalid option\n"), "relinker error (exit 1): FAIL: invalid option"),
            (subprocess.CompletedProcess([], 1, VERIFIED, ""), "relinker error (exit 1):"),
            (subprocess.CompletedProcess([], 3, "", "crash\n"), "relinker error (exit 3): crash"),
        ):
            with self.subTest(exit_code=process.returncode, stdout=process.stdout):
                self.write_index()
                code, data = self.run_json(return_value=process)
                self.assertEqual((code, data["status"]), (2, "error"))
                self.assertIn(expected_error, data["error"])
                self.assertNotIn("reason", data["entries"][0])

    def test_timeout_json_keeps_bounded_partial_diagnostics_and_later_success(self):
        timeout = subprocess.TimeoutExpired(
            [], 7, output=b"progress before timeout \xe2\x82", stderr="begin " + "x" * 5000 + " stderr-tail")
        verified = subprocess.CompletedProcess([], 0, VERIFIED, "")
        self.write_index([self.entry, dict(self.entry, id="later")])
        code, data = self.run_json(side_effect=[timeout, verified])
        self.assertEqual((code, data["status"], data["recommended_entry"]), (0, "recommended", 2))
        timed_out = data["entries"][0]
        self.assertEqual((timed_out["status"], timed_out["reason"]), ("rejected", "verification_timeout"))
        diagnostics = timed_out["verification"]
        self.assertEqual(diagnostics["timeout_seconds"], 120)
        self.assertTrue(diagnostics["stdout_tail"].endswith("\ufffd"))
        self.assertFalse(diagnostics["stdout_truncated"])
        self.assertLessEqual(len(diagnostics["stderr_tail"]), suggest_patches.TIMEOUT_OUTPUT_LIMIT)
        self.assertTrue(diagnostics["stderr_tail"].startswith("[earlier output truncated]\n"))
        self.assertTrue(diagnostics["stderr_tail"].endswith("stderr-tail"))
        self.assertTrue(diagnostics["stderr_truncated"])
        self.assertEqual(data["entries"][1]["status"], "verified")

    def test_empty_timeout_json_has_empty_stream_tails(self):
        self.write_index()
        code, data = self.run_json(side_effect=subprocess.TimeoutExpired([], 7))
        self.assertEqual((code, data["status"], data["entries"][0]["reason"]),
                         (1, "rejected", "verification_timeout"))
        self.assertEqual(data["entries"][0]["verification"], {
            "timeout_seconds": 120,
            "stdout_tail": "",
            "stdout_truncated": False,
            "stderr_tail": "",
            "stderr_truncated": False,
        })

    def test_json_conversion_options_preserve_repeated_arguments_and_spaces(self):
        self.additional_executable()
        self.catalog.rename(self.root / "patch catalog")
        self.catalog = self.root / "patch catalog"
        result = subprocess.CompletedProcess([], 0, VERIFIED, "")
        code, data = self.run_json("--sce-module-path", str(self.root), "--module-dir", "Other Modules",
                                   "--executable", "picker/picker.bin", return_value=result)
        self.assertEqual(code, 0)
        self.assertEqual(data["entries"][0]["conversion_options"],
                         ["--patches", str(self.catalog / "patch.toml"), "--sce-module-path", str(self.root),
                          "--module-dir", "Media/Modules", "--module-dir", "Other Modules",
                          "--executable", "picker/picker.bin"])


    setUp = fixtures.PatchAdvisorTests.setUp
    write_index = fixtures.PatchAdvisorTests.write_index
    advise = fixtures.PatchAdvisorTests.advise
    additional_executable = fixtures.PatchAdvisorTests.additional_executable

    def test_json_recommendation_and_hash_rejection(self):
        result = subprocess.CompletedProcess([], 0, VERIFIED, "")
        output = io.StringIO()
        with patch.object(suggest_patches.subprocess, "run", return_value=result), contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--json"), 0)
        data = json.loads(output.getvalue())
        self.assertEqual(data["status"], "recommended")
        self.assertEqual(data["entries"][0]["verification"]["summary"], [1, 1, 0, 0])
        self.assertEqual(data["entries"][0]["targets"], self.entry["targets"])
        self.module.write_bytes(b"changed module")
        output = io.StringIO()
        with patch.object(suggest_patches.subprocess, "run", side_effect=AssertionError("unmatched hash")), contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--json"), 1)
        self.assertEqual(json.loads(output.getvalue())["entries"][0]["status"], "rejected")

    def test_json_error_and_multiple_matches(self):
        self.write_index([self.entry, self.entry])
        with patch.object(suggest_patches.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, VERIFIED, "")):
            for extra, status in (([], "multiple_matches"), (["--list-verified"], "verified_list")):
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(self.advise("--json", *extra), int(not extra))
                self.assertEqual(json.loads(output.getvalue())["status"], status)
        self.param.write_text("invalid json")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(self.advise("--json"), 2)
        self.assertEqual(json.loads(output.getvalue())["status"], "error")


if __name__ == "__main__":
    unittest.main()
