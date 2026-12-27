import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sce_error


class SceErrorParserTests(unittest.TestCase):
    def test_parse_error_code_accepts_hex_and_signed_decimal(self):
        self.assertEqual(sce_error.parse_error_code("0x80020016"), 0x80020016)
        self.assertEqual(sce_error.parse_error_code("0X80020016"), 0x80020016)
        self.assertEqual(sce_error.parse_error_code("80020016"), 0x80020016)
        self.assertEqual(sce_error.parse_error_code("-2147352554"), 0x80020016)
        self.assertEqual(sce_error.parse_error_code("2147614742"), 0x80020016)
        self.assertIsNone(sce_error.parse_error_code("EINVAL"))
        self.assertIsNone(sce_error.parse_error_code(""))

    def test_parse_facility_accepts_short_prefix_and_full_code(self):
        self.assertEqual(sce_error.parse_facility("0x09E"), 0x09E)
        self.assertEqual(sce_error.parse_facility("0x809E"), 0x09E)
        self.assertEqual(sce_error.parse_facility("0x809E0005"), 0x09E)
        self.assertEqual(sce_error.parse_facility("194"), 0x194)
        with self.assertRaises(ValueError):
            sce_error.parse_facility("0x12345")
        with self.assertRaises(ValueError):
            sce_error.parse_facility("not-hex")

    def test_decode_code_extracts_fields(self):
        decoded = sce_error.decode_code(0x80020016)
        self.assertEqual(decoded["code"], "0x80020016")
        self.assertEqual(decoded["signed"], -2147352554)
        self.assertTrue(decoded["is_error"])
        self.assertEqual(decoded["facility"], "0x002")
        self.assertEqual(decoded["facility_prefix"], "0x8002")
        self.assertEqual(decoded["subcode"], "0x0016")

    def test_is_error_identifier_filters_false_positives(self):
        self.assertTrue(sce_error.is_error_identifier("SCE_KERNEL_ERROR_EINVAL"))
        self.assertTrue(sce_error.is_error_identifier("KernelErrnoBase"))
        self.assertTrue(sce_error.is_error_identifier("kErrorInvalid"))
        self.assertFalse(sce_error.is_error_identifier("SetOwnerRequest"))
        self.assertFalse(sce_error.is_error_identifier("SignBitMask"))


class SceErrorScanAndCliTests(unittest.TestCase):
    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.root = Path(self.tempdir.name)
        lib_a = self.root / "libSceAlpha"
        lib_b = self.root / "libSceBeta"
        lib_a_tests = lib_a / "tests"
        lib_a.mkdir(parents=True)
        lib_b.mkdir(parents=True)
        lib_a_tests.mkdir(parents=True)

        (lib_a / "Export.cpp").write_text(
            "\n".join([
                "constexpr int SCE_ALPHA_ERROR_INVALID = static_cast<int>(0x80AA0001);",
                "constexpr int SCE_ALPHA_ERROR_BUSY = static_cast<int>(0x80AA0002u);",
                "constexpr int kErrorDuplicate = static_cast<int>(0x80AA0002);",
                "constexpr std::uint32_t SignMask = 0x80000000u;",
                "constexpr std::uint32_t SetOwnerRequest = 0x8004667Cu;",
                "#define SCE_SHARED_ERROR_MISMATCH (0x80AA0003)",
            ]) + "\n",
            encoding="utf-8",
        )
        (lib_a_tests / "TestAlpha.cpp").write_text(
            "constexpr int SCE_ALPHA_ERROR_TEST_ONLY = static_cast<int>(0x80AA0099);\n",
            encoding="utf-8",
        )
        (lib_b / "Errors.hpp").write_text(
            "\n".join([
                "enum BetaErrors {",
                "    SCE_BETA_ERROR_NOT_READY = 0x80BB0010,",
                "    SCE_SHARED_ERROR_MISMATCH = 0x80BB0099,",
                "};",
            ]) + "\n",
            encoding="utf-8",
        )

    def test_definitions(self):
        from contextlib import redirect_stderr

        path = self.root / "libSceAlpha" / "More.hpp"
        path.write_text("inline constexpr int SCE_KERNEL_ERROR_EAGAIN = SceKernelError(35);\n"
                        "inline constexpr int SCE_KERNEL_ERROR_EWOULDBLOCK = SCE_KERNEL_ERROR_EAGAIN;\n"
                        "constexpr int INVALID_ARGUMENT = -2141900542;\n"
                        "constexpr int SCE_ERROR_TOO_LOW = -2147483649;\n", encoding="utf-8")
        codes = {item.name: item.code for item in sce_error.scan_definitions(self.root)}
        self.assertEqual(codes["SCE_KERNEL_ERROR_EWOULDBLOCK"], 0x80020023)
        self.assertEqual(codes["INVALID_ARGUMENT"], 0x80553102)
        self.assertNotIn("SCE_ERROR_TOO_LOW", codes)
        for root in (path, self.root / "missing"):
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                sce_error.main(["--root", str(root), "--conflicts"])
            self.assertEqual(error.exception.code, 2)

    def test_missing_root_error_names_the_root(self):
        from contextlib import redirect_stderr

        regular = self.root / "not-a-directory"
        regular.write_text("x", encoding="utf-8")
        for root in (regular, self.root / "missing"):
            with self.subTest(root=root.name):
                errors = io.StringIO()
                with redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    sce_error.main(["--root", str(root), "--conflicts"])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("scan root must be an existing directory", errors.getvalue())
                self.assertIn(str(root), errors.getvalue())

    def tearDown(self):
        self.tempdir.cleanup()

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        tool = str(Path(sce_error.__file__))
        cases = (["--conflicts"], ["--facilities"], ["--facilities", "--json"], ["0x80AA0001"])
        for options in cases:
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable, tool, "--root", str(self.root), *options],
                                            stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = sce_error.sys.stdout
        try:
            sce_error.sys.stdout = None
            sce_error.write_stdout("output")
        finally:
            sce_error.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = sce_error.sys.stdout
        try:
            broken = BrokenPipe()
            sce_error.sys.stdout = broken
            with patch.object(sce_error.os, "open", side_effect=OSError(24, "too many open files")):
                sce_error.write_stdout("output")
            self.assertIsNot(sce_error.sys.stdout, broken)
            sce_error.sys.stdout.flush()
        finally:
            sce_error.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = sce_error.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            sce_error.sys.stdout = broken
            with patch.object(sce_error.os, "open", return_value=devnull), \
                    patch.object(sce_error.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                sce_error.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(sce_error.sys.stdout, broken)
            sce_error.sys.stdout.flush()
        finally:
            sce_error.sys.stdout = original

    def run_cli(self, *args):
        output = io.StringIO()
        with redirect_stdout(output):
            exit_code = sce_error.main(["--root", str(self.root), *args])
        self.assertEqual(exit_code, 0)
        return output.getvalue()

    def test_scan_skips_tests_and_non_error_constants(self):
        defs = sce_error.scan_definitions(self.root)
        names = [item.name for item in defs]
        self.assertIn("SCE_ALPHA_ERROR_INVALID", names)
        self.assertIn("SCE_ALPHA_ERROR_BUSY", names)
        self.assertIn("kErrorDuplicate", names)
        self.assertIn("SCE_BETA_ERROR_NOT_READY", names)
        self.assertNotIn("SCE_ALPHA_ERROR_TEST_ONLY", names)
        self.assertNotIn("SignMask", names)
        self.assertNotIn("SetOwnerRequest", names)

    def test_scan_declarations_with_trailing_line_comments(self):
        path = self.root / "libSceAlpha" / "Commented.hpp"
        path.write_text("constexpr int SAVE_DATA_ERROR_ALREADY_INITIALIZED = -2137063419;  // 0x809F0005\n"
                        "#define SCE_ALPHA_ERROR_OTHER 0x80AA0004 // explanation\n"
                        "SCE_ALPHA_ERROR_ENUM = 0x80AA0005, // explanation\n"
                        "// constexpr int SCE_ALPHA_ERROR_DISABLED = 0x80AA0006;\n", encoding="utf-8")
        codes = {item.name: item.code for item in sce_error.scan_definitions(self.root)}
        self.assertEqual(codes["SAVE_DATA_ERROR_ALREADY_INITIALIZED"], 0x809F0005)
        self.assertEqual(codes["SCE_ALPHA_ERROR_OTHER"], 0x80AA0004)
        self.assertEqual(codes["SCE_ALPHA_ERROR_ENUM"], 0x80AA0005)
        self.assertNotIn("SCE_ALPHA_ERROR_DISABLED", codes)

    def test_scan_finds_signed_constants_whose_names_do_not_say_error(self):
        path = self.root / "libSceAlpha" / "Results.cpp"
        path.write_text("constexpr int AlreadySent = static_cast<int>(0x80AA0010);\n"
                        "inline constexpr std::int32_t InvalidHandle = static_cast<std::int32_t>(0x80AA0011);\n"
                        "static constexpr int32_t TIMED_OUT = static_cast<int32_t>(0x80AA0012u);\n"
                        "constexpr auto notSupported = static_cast<int>(0x80AA0013);\n"
                        "const int errorParameter = (int)0x80AA0014;\n", encoding="utf-8")
        codes = {item.name: item.code for item in sce_error.scan_definitions(self.root)}
        for name, code in (("AlreadySent", 0x80AA0010), ("InvalidHandle", 0x80AA0011), ("TIMED_OUT", 0x80AA0012),
                           ("notSupported", 0x80AA0013), ("errorParameter", 0x80AA0014)):
            with self.subTest(name=name):
                self.assertEqual(codes.get(name), code)
        self.assertIn("AlreadySent  [libSceAlpha]", self.run_cli("0x80AA0010"))

    def test_scan_skips_unsigned_constants_whose_names_do_not_say_error(self):
        path = self.root / "libSceAlpha" / "Requests.cpp"
        path.write_text("constexpr std::uint32_t NonblockingRequest = 0x8004667e;\n"
                        "constexpr uint32_t ModuleRtc = 0x80000020;\n"
                        "constexpr unsigned int WaitOptions = 0x8000003f;\n"
                        "constexpr auto FocusCommand = static_cast<std::uint32_t>(0x80184808);\n"
                        "#define SETTING_COMMAND 0x80104850\n", encoding="utf-8")
        names = {item.name for item in sce_error.scan_definitions(self.root)}
        for name in ("NonblockingRequest", "ModuleRtc", "WaitOptions", "FocusCommand", "SETTING_COMMAND"):
            with self.subTest(name=name):
                self.assertNotIn(name, names)

    def test_cli_decodes_hex_and_signed_negative_code(self):
        raw = self.run_cli("--json", "0x80AA0001", "-2136342527")
        payload = json.loads(raw)
        self.assertEqual(len(payload), 2)
        for item in payload:
            self.assertEqual(item["kind"], "code")
            self.assertEqual(item["decoded"]["code"], "0x80AA0001")
            self.assertEqual(item["matches"][0]["name"], "SCE_ALPHA_ERROR_INVALID")

    def test_cli_reports_facility_owner_when_subcode_missing(self):
        text = self.run_cli("0x80AA00FF")
        self.assertIn("facility 0x0AA", text)
        self.assertIn("libSceAlpha", text)

    def test_cli_searches_by_name_and_filters_by_library_and_facility(self):
        text = self.run_cli("NOT_READY")
        self.assertIn("0x80BB0010", text)
        self.assertIn("SCE_BETA_ERROR_NOT_READY", text)

        lib_json = json.loads(self.run_cli("--library", "Beta", "--json"))
        self.assertEqual(len(lib_json), 2)
        self.assertTrue(all(item["library"] == "libSceBeta" for item in lib_json))

        fac_json = json.loads(self.run_cli("--facility", "0x80BB", "--json"))
        self.assertEqual(len(fac_json), 2)

    def test_cli_facilities_summary(self):
        rows = json.loads(self.run_cli("--facilities", "--json"))
        self.assertEqual([row["facility"] for row in rows], ["0x0AA", "0x0BB"])
        self.assertEqual(rows[0]["libraries"], ["libSceAlpha"])
        self.assertEqual(rows[0]["unique_codes"], 3)

    def test_cli_conflicts_detects_name_and_same_library_code_conflicts(self):
        report = json.loads(self.run_cli("--conflicts", "--json"))
        self.assertEqual(len(report["name_conflicts"]), 1)
        self.assertEqual(report["name_conflicts"][0]["name"], "SCE_SHARED_ERROR_MISMATCH")
        self.assertEqual(report["name_conflicts"][0]["codes"], ["0x80AA0003", "0x80BB0099"])
        self.assertEqual(len(report["code_conflicts"]), 1)
        self.assertEqual(report["code_conflicts"][0]["code"], "0x80AA0002")
        self.assertEqual(report["code_conflicts"][0]["names"], ["SCE_ALPHA_ERROR_BUSY", "kErrorDuplicate"])

    def test_conflict_baseline_ignores_line_moves_and_removed_conflicts(self):
        baseline_path = self.root / "conflicts.json"
        baseline_path.write_text(json.dumps(sce_error.find_conflicts(sce_error.scan_definitions(self.root))),
                                 encoding="utf-8")
        beta = self.root / "libSceBeta" / "Errors.hpp"
        beta.write_text("enum BetaErrors {\n    SCE_BETA_ERROR_NOT_READY = 0x80BB0010,\n\n\n"
                        "    SCE_SHARED_ERROR_MISMATCH = 0x80BB0099,\n};\n", encoding="utf-8")
        moved = json.loads(self.run_cli("--conflicts", "--baseline", str(baseline_path), "--json"))
        self.assertEqual(moved["new_name_conflicts"], [])

        beta.write_text("enum BetaErrors {\n    SCE_BETA_ERROR_NOT_READY = 0x80BB0010,\n};\n", encoding="utf-8")
        removed = json.loads(self.run_cli("--conflicts", "--baseline", str(baseline_path), "--json"))
        self.assertEqual(removed["new_name_conflicts"], [])

    def test_conflict_baseline_fails_and_reports_all_definitions_for_new_conflicts(self):
        baseline_path = self.root / "conflicts.json"
        baseline = sce_error.find_conflicts(sce_error.scan_definitions(self.root))
        baseline_path.write_text(json.dumps(baseline), encoding="utf-8")
        extra = self.root / "libSceAlpha" / "NewError.hpp"
        extra.write_text("#define SCE_SHARED_ERROR_MISMATCH 0x80AA000A\n", encoding="utf-8")
        output = io.StringIO()
        with redirect_stdout(output):
            code = sce_error.main(["--root", str(self.root), "--conflicts", "--baseline", str(baseline_path), "--json"])
        self.assertEqual(code, 1)
        result = json.loads(output.getvalue())
        self.assertEqual(result["new_name_conflicts"][0]["new_codes"], ["0x80AA000A"])
        definitions = result["new_name_conflicts"][0]["definitions"]
        self.assertTrue(any(item["path"].endswith("libSceBeta/Errors.hpp") for item in definitions))
        self.assertTrue(any(item["path"].endswith("libSceAlpha/NewError.hpp") for item in definitions))

    def test_conflict_baseline_keeps_same_code_aliases_informational(self):
        definitions = [sce_error.ErrorDefinition(0x80AA0001, "SCE_ALPHA_ERROR_A", "libSceAlpha", "a.hpp", 1),
                       sce_error.ErrorDefinition(0x80AA0001, "SCE_ALPHA_ERROR_B", "libSceAlpha", "b.hpp", 2)]
        report = sce_error.find_conflicts(definitions)
        self.assertEqual(report["name_conflicts"], [])
        self.assertEqual(len(report["code_conflicts"]), 1)
        self.assertEqual(sce_error.new_name_conflicts(report, {}), [])


if __name__ == "__main__":
    unittest.main()
