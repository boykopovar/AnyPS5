import hashlib
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import harfbuzz_icu_script_names as generator

SCRIPT_COUNT = 193


def script_name(code):
    return "Q" + "".join(chr(ord("A") + (code // 26 ** place) % 26) for place in range(3))


def header_text(codes, reverse=False):
    entries = [f"    USCRIPT_CODE_{code} = {code},  /* {script_name(code)} */" for code in codes]
    if reverse:
        entries.reverse()
    return "\n".join(["typedef enum UScriptCode {"] + entries + ["} UScriptCode;", ""]).encode("ascii")


class GeneratorTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="icu script names ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def generate(self, header, checksum=None):
        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        source.write_bytes(header)
        expected = hashlib.sha256(header).hexdigest() if checksum is None else checksum
        argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
        with mock.patch.object(generator, "ICU_68_2_SHA256", expected), mock.patch.object(sys, "argv", argv):
            generator.main()
        return output.read_text(encoding="ascii")

    def test_every_script_is_listed_once_in_code_order_in_rows_of_ten(self):
        codes = list(range(SCRIPT_COUNT))
        text = self.generate(header_text(codes, reverse=True))
        self.assertTrue(text.startswith("#pragma once\n"))
        self.assertIn(f"constexpr std::array<std::string_view, {SCRIPT_COUNT}> IcuScriptNames{{", text)
        self.assertEqual(re.findall(r'"([A-Z]{4})"', text), [script_name(code) for code in codes])
        rows = [line for line in text.splitlines() if line.startswith('    "')]
        self.assertEqual([row.count('"') // 2 for row in rows], [10] * 19 + [3])

    def test_windows_checkout_matches_the_pinned_header(self):
        header = header_text(range(SCRIPT_COUNT))
        expected = self.generate(header)
        checkout = header.replace(b"\n", b"\r\n")
        self.assertEqual(self.generate(checkout, checksum=hashlib.sha256(header).hexdigest()), expected)

    def test_unchanged_output_keeps_its_timestamp_and_edited_output_is_regenerated(self):
        import os

        header = header_text(range(SCRIPT_COUNT))
        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        source.write_bytes(header)
        argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
        checksum = hashlib.sha256(header).hexdigest()
        with mock.patch.object(generator, "ICU_68_2_SHA256", checksum), mock.patch.object(sys, "argv", argv):
            generator.main()
        expected = output.read_bytes()
        unchanged_timestamp = 1_600_000_000_000_000_000
        os.utime(output, ns=(unchanged_timestamp, unchanged_timestamp))
        with mock.patch.object(generator, "ICU_68_2_SHA256", checksum), mock.patch.object(sys, "argv", argv):
            generator.main()
        self.assertEqual(output.stat().st_mtime_ns, unchanged_timestamp)

        edited_timestamp = unchanged_timestamp + 1_000_000_000
        output.write_bytes(b"edited generated header")
        os.utime(output, ns=(edited_timestamp, edited_timestamp))
        with mock.patch.object(generator, "ICU_68_2_SHA256", checksum), mock.patch.object(sys, "argv", argv):
            generator.main()
        self.assertEqual(output.read_bytes(), expected)
        self.assertNotEqual(output.stat().st_mtime_ns, edited_timestamp)

    def test_header_content_errors_name_the_header(self):
        import contextlib
        import io

        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        wrong = header_text(range(SCRIPT_COUNT - 1))
        cases = (("checksum", header_text(range(SCRIPT_COUNT)), "0" * 64),
                 ("count", wrong, hashlib.sha256(wrong).hexdigest()))
        for label, content, checksum in cases:
            with self.subTest(label=label):
                source.write_bytes(content)
                errors = io.StringIO()
                argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
                with mock.patch.object(generator, "ICU_68_2_SHA256", checksum), \
                        mock.patch.object(sys, "argv", argv), contextlib.redirect_stderr(errors), \
                        self.assertRaises(SystemExit) as refused:
                    generator.main()
                self.assertEqual(refused.exception.code, 2)
                self.assertIn(str(source), errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())
                self.assertFalse(output.exists())

    def test_input_stat_error_is_reported_without_traceback(self):
        import contextlib
        import io

        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
        errors = io.StringIO()
        failure = OSError(36, "File name too long", str(source))
        with mock.patch.object(Path, "exists", side_effect=failure), \
                mock.patch.object(sys, "argv", argv), contextlib.redirect_stderr(errors), \
                self.assertRaises(SystemExit) as refused:
            generator.main()
        self.assertEqual(refused.exception.code, 2)
        self.assertIn(source.name, errors.getvalue())
        self.assertIn("File name too long", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_path_error_without_filename_names_both_paths(self):
        import contextlib
        import io

        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
        errors = io.StringIO()
        failure = OSError(2, "No such file or directory")
        with mock.patch.object(Path, "exists", side_effect=failure), \
                mock.patch.object(sys, "argv", argv), contextlib.redirect_stderr(errors), \
                self.assertRaises(SystemExit) as refused:
            generator.main()
        self.assertEqual(refused.exception.code, 2)
        self.assertIn(str(source), errors.getvalue())
        self.assertIn(str(output), errors.getvalue())
        self.assertIn("No such file or directory", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_input_header_is_not_overwritten_by_the_output(self):
        header = header_text(range(SCRIPT_COUNT))
        source = self.root / "uscript.h"
        source.write_bytes(header)
        argv = ["harfbuzz_icu_script_names.py", str(source), str(source)]
        with mock.patch.object(generator, "ICU_68_2_SHA256", hashlib.sha256(header).hexdigest()):
            with mock.patch.object(sys, "argv", argv), self.assertRaises(SystemExit) as refused:
                generator.main()
        self.assertEqual(refused.exception.code, 2)
        self.assertEqual(source.read_bytes(), header)

    def test_an_unwritable_output_is_reported_without_traceback(self):
        header = header_text(range(SCRIPT_COUNT))
        source = self.root / "uscript.h"
        source.write_bytes(header)
        argv = ["harfbuzz_icu_script_names.py", str(source), str(self.root / "missing" / "out.hpp")]
        with mock.patch.object(generator, "ICU_68_2_SHA256", hashlib.sha256(header).hexdigest()):
            with mock.patch.object(sys, "argv", argv), self.assertRaises(SystemExit) as refused:
                generator.main()
        self.assertEqual(refused.exception.code, 2)

    def test_partial_staged_write_preserves_the_previous_header_and_cleans_up(self):
        import contextlib
        import io

        header = header_text(range(SCRIPT_COUNT))
        source = self.root / "uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        source.write_bytes(header)
        original = b"previous generated header"
        output.write_bytes(original)
        argv = ["harfbuzz_icu_script_names.py", str(source), str(output)]
        named_temporary_file = generator.tempfile.NamedTemporaryFile

        def partial_writer(*args, **kwargs):
            handle = named_temporary_file(*args, **kwargs)

            class Writer:
                name = handle.name

                def __enter__(self):
                    handle.__enter__()
                    return self

                def write(self, data):
                    handle.write(data[:16])
                    raise OSError("injected staged write failure")

                def __exit__(self, *exc_info):
                    return handle.__exit__(*exc_info)

            return Writer()

        errors = io.StringIO()
        with mock.patch.object(generator, "ICU_68_2_SHA256", hashlib.sha256(header).hexdigest()), \
                mock.patch.object(generator.tempfile, "NamedTemporaryFile", side_effect=partial_writer), \
                mock.patch.object(sys, "argv", argv), contextlib.redirect_stderr(errors), \
                self.assertRaises(SystemExit) as refused:
            generator.main()
        self.assertEqual(refused.exception.code, 2)
        self.assertIn("injected staged write failure", errors.getvalue())
        self.assertEqual(output.read_bytes(), original)
        self.assertEqual(list(self.root.glob(".IcuScriptNames.hpp.*.tmp")), [])

        with mock.patch.object(generator, "ICU_68_2_SHA256", hashlib.sha256(header).hexdigest()), \
                mock.patch.object(sys, "argv", argv):
            generator.main()
        self.assertTrue(output.read_text(encoding="ascii").startswith("#pragma once\n"))
        self.assertEqual(list(self.root.glob(".IcuScriptNames.hpp.*.tmp")), [])

    def test_missing_header_is_reported_without_traceback(self):
        source = self.root / "missing-uscript.h"
        output = self.root / "IcuScriptNames.hpp"
        result = subprocess.run([sys.executable, str(Path(generator.__file__)), str(source), str(output)],
                                capture_output=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn(source.name.encode("ascii"), result.stderr)
        self.assertNotIn(b"Traceback", result.stderr)
        self.assertFalse(output.exists())

    def test_a_header_with_another_checksum_is_refused_and_nothing_is_written(self):
        with self.assertRaises(SystemExit) as refused:
            self.generate(header_text(range(SCRIPT_COUNT)), checksum="0" * 64)
        self.assertEqual(refused.exception.code, 2)
        self.assertFalse((self.root / "IcuScriptNames.hpp").exists())

    def test_a_header_missing_one_script_code_is_refused_and_nothing_is_written(self):
        codes = [code for code in range(SCRIPT_COUNT) if code != 100]
        with self.assertRaises(SystemExit) as refused:
            self.generate(header_text(codes))
        self.assertEqual(refused.exception.code, 2)
        self.assertFalse((self.root / "IcuScriptNames.hpp").exists())

    def test_a_header_that_repeats_a_script_code_is_refused_and_nothing_is_written(self):
        codes = list(range(SCRIPT_COUNT))
        codes[100] = 5
        with self.assertRaises(SystemExit) as refused:
            self.generate(header_text(codes))
        self.assertEqual(refused.exception.code, 2)
        self.assertFalse((self.root / "IcuScriptNames.hpp").exists())


class SameFileTests(unittest.TestCase):
    def test_same_input_output_compares_the_real_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            header = root / 'uscript.h'
            header.write_text('x', encoding='utf-8')
            other = root / 'other.h'
            other.write_text('y', encoding='utf-8')
            self.assertTrue(generator.same_input_output(header, header))
            self.assertFalse(generator.same_input_output(header, other))
            self.assertFalse(generator.same_input_output(header, root / 'missing.h'))


if __name__ == "__main__":
    unittest.main()
