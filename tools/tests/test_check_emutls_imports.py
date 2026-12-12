import os
import sys
import tempfile
import unittest
from pathlib import Path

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


if __name__ == "__main__":
    unittest.main()
