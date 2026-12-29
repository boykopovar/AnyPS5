import ast
import io
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_emutls_imports

IMPORTS = """
The Import Tables (interpreted .idata section contents):
  DLL Name: KERNEL32.dll
  vma:  Hint/Ord Member-Name Bound-To
  00000000   1  ExitProcess
  DLL Name: libgcc_s_seh-1.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __emutls_get_address
"""

OTHER_DLL = """
The Import Tables (interpreted .idata section contents):
  DLL Name: other.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __emutls_get_address
"""

OUTSIDE_IMPORTS = """
Export Address Table -- Ordinal Base 1
  00176fd0  45  __emutls_get_address
"""

EXPORT_AFTER_LIBGCC_BLANK = """
The Import Tables (interpreted .idata section contents):
  DLL Name: libgcc_s_seh-1.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __gcc_personality_v0

Export Address Table -- Ordinal Base 1
  00176fd0  45  __emutls_get_address
"""

EXPORT_AFTER_LIBGCC_NO_BLANK = """
The Import Tables (interpreted .idata section contents):
  DLL Name: libgcc_s_seh-1.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __gcc_personality_v0
Export Address Table -- Ordinal Base 1
  00176fd0  45  __emutls_get_address
"""

INDENTED_EXPORT_AFTER_LIBGCC = """
The Import Tables (interpreted .idata section contents):
  DLL Name: libgcc_s_seh-1.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __gcc_personality_v0
  [Ordinal/Name Pointer] Table
  [   0] __emutls_get_address
"""

BLANK_BETWEEN_DLLS = """
The Import Tables (interpreted .idata section contents):
  DLL Name: KERNEL32.dll
  vma:  Hint/Ord Member-Name Bound-To
  00000000   1  ExitProcess

  DLL Name: libgcc_s_seh-1.dll
  vma:  Hint/Ord Member-Name Bound-To
  00176fd0  45  __emutls_get_address
"""


class ImportedFromTests(unittest.TestCase):
    def test_libgcc_import(self):
        self.assertEqual(check_emutls_imports.imported_from(IMPORTS), "libgcc_s_seh-1.dll")

    def test_libgcc_dll_name_is_case_insensitive_and_preserves_spelling(self):
        imports = IMPORTS.replace("libgcc_s_seh-1.dll", "LIBGCC_S_SEH-1.DLL")
        self.assertEqual(check_emutls_imports.imported_from(imports), "LIBGCC_S_SEH-1.DLL")

    def test_emutls_symbol_match_requires_exact_case_and_boundaries(self):
        for symbol in ("x__emutls_get_address", "__emutls_get_address_debug", "__EMUTLS_GET_ADDRESS"):
            with self.subTest(symbol=symbol):
                imports = IMPORTS.replace("__emutls_get_address", symbol)
                self.assertIsNone(check_emutls_imports.imported_from(imports))

    def test_other_dll(self):
        self.assertIsNone(check_emutls_imports.imported_from(OTHER_DLL))

    def test_symbol_outside_import_table(self):
        self.assertIsNone(check_emutls_imports.imported_from(OUTSIDE_IMPORTS))

    def test_export_after_libgcc_import_block_with_blank_line(self):
        self.assertIsNone(check_emutls_imports.imported_from(EXPORT_AFTER_LIBGCC_BLANK))

    def test_export_after_libgcc_import_block_without_blank_line(self):
        self.assertIsNone(check_emutls_imports.imported_from(EXPORT_AFTER_LIBGCC_NO_BLANK))

    def test_indented_export_table_after_libgcc_import(self):
        self.assertIsNone(check_emutls_imports.imported_from(INDENTED_EXPORT_AFTER_LIBGCC))

    def test_blank_line_between_import_dlls(self):
        self.assertEqual(check_emutls_imports.imported_from(BLANK_BETWEEN_DLLS), "libgcc_s_seh-1.dll")


class PeModulesTests(unittest.TestCase):
    def test_selects_pe_modules_only(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "a.prx").write_bytes(b"MZ")
            (root / "b.prx").write_bytes(b"\x7fELF")
            (root / "c.txt").write_bytes(b"MZ")
            self.assertEqual([path.name for path in check_emutls_imports.pe_modules(root)], ["a.prx"])

    def test_empty_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(RuntimeError):
                check_emutls_imports.pe_modules(Path(directory))

    def test_find_objdump_preserves_relative_explicit_path(self):
        with tempfile.TemporaryDirectory() as directory:
            tool = Path(directory) / "local-objdump"
            tool.write_text("", encoding="utf-8")
            previous = Path.cwd()
            os.chdir(directory)
            try:
                resolved = check_emutls_imports.find_objdump("./local-objdump")
            finally:
                os.chdir(previous)
            self.assertTrue(Path(resolved).is_absolute())
            self.assertEqual(resolved, str(tool.resolve()))


class ModuleImportsTests(unittest.TestCase):
    def test_successful_objdump_status_with_import_error_fails_without_stdout(self):
        diagnostic = "objdump: module.prx: error: .idata section could not be read"
        result = subprocess.CompletedProcess(
            ["objdump", "-p", "module.prx"], 0,
            stdout=b"The Import Tables (interpreted .idata section contents):\n",
            stderr=diagnostic.encode(),
        )
        with tempfile.TemporaryDirectory() as directory:
            module = Path(directory) / "module.prx"
            module.write_bytes(b"MZ")
            output = io.StringIO()
            errors = io.StringIO()
            with patch.object(check_emutls_imports, "find_objdump", return_value="objdump"), \
                    patch.object(subprocess, "run", return_value=result) as run, \
                    patch.object(check_emutls_imports.sys, "stdout", output), \
                    patch.object(check_emutls_imports.sys, "stderr", errors):
                for options in ([], ["--print-allowed"]):
                    with self.subTest(options=options):
                        output.seek(0)
                        output.truncate()
                        errors.seek(0)
                        errors.truncate()
                        self.assertEqual(check_emutls_imports.main([directory, *options]), 1)
                        self.assertEqual(output.getvalue(), "")
                        self.assertIn(str(module), errors.getvalue())
                        self.assertIn(diagnostic, errors.getvalue())
                self.assertEqual(run.call_args.kwargs["env"]["LC_ALL"], "C")

    def test_successful_objdump_warning_does_not_hide_imports(self):
        result = subprocess.CompletedProcess(
            ["objdump", "-p", "module.prx"], 0,
            stdout=IMPORTS.encode(), stderr=b"objdump: harmless warning\n",
        )
        with patch.object(subprocess, "run", return_value=result):
            self.assertEqual(check_emutls_imports.module_imports(Path("module.prx"), "objdump"),
                             "libgcc_s_seh-1.dll")


class AllowedListTests(unittest.TestCase):
    def test_print_allowed_emits_a_set_for_empty_and_populated_inventories(self):
        cases = (({"clean.prx": None}, set()),
                 ({"first.prx": "libgcc_s_seh-1.dll", "second.prx": "libgcc_s_seh-1.dll"},
                  {"first.prx", "second.prx"}))
        for imports, expected in cases:
            with self.subTest(modules=imports), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                for module in imports:
                    (root / module).write_bytes(b"MZ")
                output = io.StringIO()
                with patch.object(check_emutls_imports, "find_objdump", return_value="objdump"), \
                        patch.object(check_emutls_imports, "module_imports",
                                     side_effect=lambda path, _: imports.get(path.name)), \
                        patch.object(check_emutls_imports.sys, "stdout", output):
                    self.assertEqual(check_emutls_imports.main([directory, "--print-allowed"]), 0)
                assignment = ast.parse(output.getvalue()).body[0]
                allowed = ast.literal_eval(assignment.value)
                self.assertIsInstance(allowed, set)
                self.assertEqual(allowed, expected)
                self.assertEqual(allowed & {"first.prx"}, expected & {"first.prx"})
                self.assertEqual(expected - allowed, set())


class StaleNoteTests(unittest.TestCase):
    def test_names_only_modules_that_were_built(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("importer.prx", "clean.prx"):
                (root / name).write_bytes(b"MZ")
            output = io.StringIO()
            with patch.object(check_emutls_imports, "ALLOWED", {"importer.prx", "clean.prx", "unbuilt.prx"}), \
                    patch.object(check_emutls_imports, "find_objdump", return_value="objdump"), \
                    patch.object(check_emutls_imports, "module_imports",
                                 side_effect=lambda path, _: "libgcc_s_seh-1.dll" if path.name == "importer.prx" else None), \
                    patch.object(check_emutls_imports.sys, "stdout", output):
                self.assertEqual(check_emutls_imports.main([directory]), 0)
            self.assertIn("no longer import __emutls_get_address: clean.prx\n", output.getvalue())

    def test_new_and_stale_imports_are_reported_together(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("current.prx", "clean.prx", "new.prx"):
                (root / name).write_bytes(b"MZ")
            output = io.StringIO()
            errors = io.StringIO()
            imports = {"current.prx": "libgcc_s_seh-1.dll", "clean.prx": None,
                       "new.prx": "libgcc_s_seh-1.dll"}
            with patch.object(check_emutls_imports, "ALLOWED",
                              {"current.prx", "clean.prx", "unbuilt.prx"}), \
                    patch.object(check_emutls_imports, "find_objdump", return_value="objdump"), \
                    patch.object(check_emutls_imports, "module_imports",
                                 side_effect=lambda path, _: imports[path.name]), \
                    patch.object(check_emutls_imports.sys, "stdout", output), \
                    patch.object(check_emutls_imports.sys, "stderr", errors):
                self.assertEqual(check_emutls_imports.main([directory]), 1)
            self.assertEqual(output.getvalue(),
                             "note: allow-listed modules that no longer import __emutls_get_address: clean.prx\n")
            self.assertIn("new.prx imports __emutls_get_address from libgcc_s_seh-1.dll", errors.getvalue())
            self.assertNotIn("current.prx", errors.getvalue())
            self.assertNotIn("unbuilt.prx", output.getvalue())
            self.assertNotIn("all are allow-listed", output.getvalue())


def minimal_pe():
    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)
    pe = bytearray(b"PE\0\0")
    pe += struct.pack("<HHIIIHH", 0x8664, 0, 0, 0, 0, 0xF0, 0x22)
    opt = bytearray(0xF0)
    struct.pack_into("<H", opt, 0, 0x20B)
    struct.pack_into("<I", opt, 16, 0x1000)
    struct.pack_into("<Q", opt, 24, 0x140000000)
    struct.pack_into("<I", opt, 32, 0x1000)
    struct.pack_into("<I", opt, 36, 0x200)
    struct.pack_into("<I", opt, 56, 0x1000)
    struct.pack_into("<I", opt, 60, 0x200)
    struct.pack_into("<H", opt, 68, 3)
    struct.pack_into("<I", opt, 108, 16)
    return bytes(dos) + bytes(pe) + bytes(opt)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        objdump = shutil.which("objdump") or os.environ.get("OBJDUMP")
        if objdump is None:
            self.skipTest("objdump is required for the closed-pipe CLI test")
        with tempfile.TemporaryDirectory() as directory:
            libs = Path(directory) / "libs"
            libs.mkdir()
            (libs / "module.prx").write_bytes(minimal_pe())
            for options in ([], ["--print-allowed"]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, str(Path(check_emutls_imports.__file__)),
                                                 str(libs), "--objdump", objdump, *options],
                                                stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = check_emutls_imports.sys.stdout
        try:
            check_emutls_imports.sys.stdout = None
            check_emutls_imports.write_stdout("output")
        finally:
            check_emutls_imports.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = check_emutls_imports.sys.stdout
        try:
            broken = BrokenPipe()
            check_emutls_imports.sys.stdout = broken
            with patch.object(check_emutls_imports.os, "open", side_effect=OSError(24, "too many open files")):
                check_emutls_imports.write_stdout("output")
            self.assertIsNot(check_emutls_imports.sys.stdout, broken)
            check_emutls_imports.sys.stdout.flush()
        finally:
            check_emutls_imports.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = check_emutls_imports.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            check_emutls_imports.sys.stdout = broken
            with patch.object(check_emutls_imports.os, "open", return_value=devnull), \
                    patch.object(check_emutls_imports.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                check_emutls_imports.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(check_emutls_imports.sys.stdout, broken)
            check_emutls_imports.sys.stdout.flush()
        finally:
            check_emutls_imports.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
