import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / "configure_seed.py"
sys.path.insert(0, str(TOOL.parent))

import configure_seed

PROJECT = """cmake_minimum_required(VERSION 3.20)
project(mini C)
include(CheckIncludeFile)
include(CheckSymbolExists)
include(CheckCSourceCompiles)
include(CheckTypeSize)
check_include_file(stdio.h MINI_HAVE_STDIO_H)
check_include_file(mini_missing_header.h MINI_HAVE_MISSING_H)
check_symbol_exists(printf stdio.h MINI_HAVE_PRINTF)
check_c_source_compiles("int main(void) { return 0; }" MINI_COMPILES)
check_c_source_compiles("int main(void) { return undefined_name; }" MINI_FAILS)
check_type_size(int MINI_SIZEOF_INT)
check_type_size(mini_no_such_type_t MINI_SIZEOF_NONE)
if(NOT HAVE_MINI_SIZEOF_INT OR NOT MINI_SIZEOF_INT)
    message(FATAL_ERROR "Unsupported integer size: int")
endif()
if(HAVE_MINI_SIZEOF_NONE OR NOT "${MINI_SIZEOF_NONE}" STREQUAL "")
    message(FATAL_ERROR "A missing type has a size")
endif()
set(MINI_OPTION "value" CACHE STRING "An option, not a check result")
"""


class ConfigureSeedStdoutTests(unittest.TestCase):
    def test_redirected_stdout_matches_the_seed_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "CMakeCache.txt"
            cache.write_text("//Test FIRST\nFIRST:INTERNAL=1\n//Test SECOND\nSECOND:INTERNAL=\n", encoding="utf-8")
            seed = root / "seed.cmake"
            subprocess.run([sys.executable, str(TOOL), str(cache), str(seed)], check=True, capture_output=True)
            captured = subprocess.check_output([sys.executable, str(TOOL), str(cache), "--stdout"])
            self.assertEqual(captured, seed.read_bytes())

    def stdout_seed(self, root):
        import contextlib
        import io
        cache = root / "CMakeCache.txt"
        cache.write_text('//Test KEEP\nKEEP:INTERNAL=semi;quote"dollar$\\path\n'
                         '//Test KDROP\nKDROP:INTERNAL=1\n//Test DROP\nDROP:INTERNAL=1\n', encoding="utf-8")
        original = cache.read_bytes()
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(configure_seed.main([str(cache), "--stdout", "--include", "K*", "--exclude", "KDROP"]), 0)
        self.assertEqual(cache.read_bytes(), original)
        self.assertEqual(list(root.iterdir()), [cache])
        return cache, output.getvalue()

    def test_stdout_no_mutation(self):
        import contextlib
        import io
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache, text = self.stdout_seed(root)
            self.assertEqual(text, 'set("KEEP" "semi;quote\\"dollar\\$\\\\path" CACHE INTERNAL "Test KEEP")\n')
            for args in ([str(cache)], [str(cache), str(root / "seed.cmake"), "--stdout"]):
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                    configure_seed.main(args)
                self.assertEqual(error.exception.code, 2)

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "CMake and Ninja are required for the seed round trip")
    def test_stdout_round_trip(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            seed = root / "seed.cmake"
            seed.write_text(self.stdout_seed(root)[1], encoding="utf-8")
            (root / "CMakeLists.txt").write_text('cmake_minimum_required(VERSION 3.20)\nproject(seed NONE)\nfile(WRITE "${CMAKE_BINARY_DIR}/value" "${KEEP}")\n')
            subprocess.run(["cmake", "-S", str(root), "-B", str(root / "build"), "-G", "Ninja", "-C", str(seed)], check=True, capture_output=True)
            self.assertEqual((root / "build/value").read_text(), 'semi;quote"dollar$\\path')

    def test_stdout_include_and_exclude_are_applied_independently(self):
        import contextlib
        import io
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "CMakeCache.txt"
            cache.write_text('//Test KEEP\nKEEP:INTERNAL=1\n//Test KDROP\nKDROP:INTERNAL=0\n'
                             '//Test OTHER\nOTHER:INTERNAL=2\n', encoding="utf-8")
            original = cache.read_bytes()
            keep = 'set("KEEP" "1" CACHE INTERNAL "Test KEEP")\n'
            drop = 'set("KDROP" "0" CACHE INTERNAL "Test KDROP")\n'
            other = 'set("OTHER" "2" CACHE INTERNAL "Test OTHER")\n'
            cases = (
                (("--include", "K*"), drop + keep),
                (("--exclude", "KDROP"), keep + other),
                (("--include", "K*", "--exclude", "KDROP"), keep),
                (("--include", "K*", "--exclude", "K*"), ""),
            )
            for options, expected in cases:
                with self.subTest(options=options):
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        self.assertEqual(configure_seed.main([str(cache), "--stdout", *options]), 0)
                    self.assertEqual(output.getvalue(), expected)
                    self.assertEqual(cache.read_bytes(), original)
                    self.assertEqual(list(root.iterdir()), [cache])

    def test_nul_cache_input_fails_before_stdout_or_seed_replacement(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "CMakeCache.txt"
            cache.write_bytes(b"//Test FIRST\nFIRST:INTERNAL=1\n//Test SECOND\nSECOND:INTERNAL=a\0b\n")
            seed = root / "seed.cmake"
            sentinel = b"existing seed must survive\n"
            seed.write_bytes(sentinel)
            for arguments in (("--stdout",), (str(seed),)):
                with self.subTest(arguments=arguments):
                    result = subprocess.run([sys.executable, str(TOOL), str(cache), *arguments],
                                            capture_output=True, text=True, encoding="utf-8")
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(f"{cache}:4", result.stderr)
                    self.assertIn("NUL byte", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertEqual(seed.read_bytes(), sentinel)
                    self.assertEqual({path.name for path in root.iterdir()}, {cache.name, seed.name})


class ConfigureSeedPathTests(unittest.TestCase):
    @unittest.skipUnless(hasattr(os, "mkfifo"), "requires named pipes")
    def test_fifo_seed_is_preserved(self):
        seed = self.root / "seed.cmake"
        os.mkfifo(seed)
        result = self.run_seed(seed)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertTrue(seed.is_fifo())
        self.assertIn(str(seed), result.stderr)

    @unittest.skipUnless(os.name == "posix", "requires POSIX file size limits")
    def test_failed_write_preserves_existing_seed_and_allows_retry(self):
        seed = self.root / "seed.cmake"
        original = b"previous complete seed\n"
        seed.write_bytes(original)
        self.cache.write_text("//Test LONG_FEATURE\nLONG_FEATURE:INTERNAL=" + "x" * 300 + "\n", encoding="utf-8")
        program = ("import resource, signal, sys; signal.signal(signal.SIGXFSZ, signal.SIG_IGN); "
                   "resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64)); "
                   "sys.path.insert(0, sys.argv[1]); import configure_seed; configure_seed.main(sys.argv[2:])")
        result = subprocess.run([sys.executable, "-c", program, str(TOOL.parent), str(self.cache), str(seed)],
                                capture_output=True, encoding="utf-8", timeout=5)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertEqual(seed.read_bytes(), original)
        self.assertEqual(list(self.root.glob(".configure-seed-*")), [])
        result = self.run_seed(seed)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("LONG_FEATURE", seed.read_text(encoding="utf-8"))

    @unittest.skipUnless(os.name == "posix", "requires POSIX file modes")
    def test_existing_modes_and_new_file_umask_are_preserved(self):
        seed = self.root / "seed.cmake"
        program = "import os,sys; os.umask(0o027); sys.path.insert(0,sys.argv[1]); import configure_seed; configure_seed.main(sys.argv[2:])"
        arguments = [sys.executable, "-c", program, str(TOOL.parent), str(self.cache), str(seed)]
        result = subprocess.run(arguments, capture_output=True, encoding="utf-8", timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(seed.stat().st_mode & 0o777, 0o640)
        seed.chmod(0o600)
        result = subprocess.run(arguments, capture_output=True, encoding="utf-8", timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(seed.stat().st_mode & 0o777, 0o600)

    @unittest.skipUnless(os.name == "nt", "requires Windows read-only attributes")
    def test_read_only_seed_is_not_replaced_and_leaves_no_temporary_file(self):
        seed = self.root / "seed.cmake"
        original = b"old seed\n"
        seed.write_bytes(original)
        seed.chmod(0o444)
        try:
            result = self.run_seed(seed)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertEqual(seed.read_bytes(), original)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(list(self.root.glob(".configure-seed-*")), [])
        finally:
            seed.chmod(0o666)

    def test_output_symlink_keeps_the_link_and_updates_its_target(self):
        target = self.root / "target.cmake"
        target.write_text("old seed", encoding="utf-8")
        seed = self.root / "seed.cmake"
        try:
            seed.symlink_to(target)
        except OSError as error:
            if os.name == "nt" and getattr(error, "winerror", None) == 1314:
                self.skipTest("symbolic link creation needs Windows privilege")
            raise
        result = self.run_seed(seed)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(seed.is_symlink())
        self.assertIn("HAVE_FEATURE", target.read_text(encoding="utf-8"))

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.cache = self.root / "CMakeCache.txt"
        self.original = b"//Path to a program.\nCMAKE_AR:FILEPATH=/usr/bin/ar\n//Test HAVE_FEATURE\nHAVE_FEATURE:INTERNAL=1\n"
        self.cache.write_bytes(self.original)

    def run_seed(self, seed, *options):
        return subprocess.run([sys.executable, str(TOOL), str(self.cache), str(seed), *options],
                              capture_output=True, encoding="utf-8")

    def assert_rejected(self, seed, *options):
        result = self.run_seed(seed, *options)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertIn("seed output would overwrite the input cache", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(self.cache.read_bytes(), self.original)
        self.assertEqual(Path(seed).read_bytes(), self.original)

    def test_path_inspection_error_is_reported_without_traceback(self):
        import contextlib
        import io

        seed = self.root / "seed.cmake"
        errors = io.StringIO()
        failure = OSError(36, "File name too long", str(self.cache))
        with mock.patch.object(Path, "exists", side_effect=failure), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
            configure_seed.main([str(self.cache), str(seed)])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn(self.cache.name, errors.getvalue())
        self.assertIn("File name too long", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())
        self.assertFalse(seed.exists())

    def test_unreadable_cache_is_reported_without_a_traceback(self):
        missing = self.root / "no cache dir" / "CMakeCache.txt"
        result = subprocess.run([sys.executable, str(TOOL), str(missing), str(self.root / "seed.cmake")],
                                capture_output=True, encoding="utf-8")
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn(str(missing), result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertFalse((self.root / "seed.cmake").exists())

    def test_missing_seed_directory_is_created(self):
        seed = self.root / "new dir" / "nested" / "seed.cmake"
        result = self.run_seed(seed)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("HAVE_FEATURE", seed.read_text(encoding="utf-8"))

    def test_unwritable_seed_is_reported_without_a_traceback(self):
        seed_dir = self.root / "seed_dir"
        seed_dir.mkdir()
        result = self.run_seed(seed_dir)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn(str(seed_dir), result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_same_path_preserves_cache(self):
        self.assert_rejected(self.cache)

    def test_normalized_path_preserves_cache(self):
        (self.root / "nested").mkdir()
        self.assert_rejected(self.root / "nested" / ".." / self.cache.name)

    def test_hard_link_preserves_cache(self):
        seed = self.root / "seed.cmake"
        os.link(self.cache, seed)
        self.assert_rejected(seed)

    def test_symbolic_link_preserves_cache(self):
        seed = self.root / "seed.cmake"
        try:
            seed.symlink_to(self.cache)
        except OSError as error:
            self.skipTest(f"symbolic links unavailable: {error}")
        self.assert_rejected(seed)

    def test_distinct_output_preserves_cache(self):
        seed = self.root / "seed.cmake"
        for existing in (False, True):
            with self.subTest(existing=existing):
                if existing:
                    seed.write_text("old seed", encoding="utf-8")
                result = self.run_seed(seed)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, "1 check results\n")
                self.assertEqual(seed.read_text(encoding="utf-8"),
                                 'set("HAVE_FEATURE" "1" CACHE INTERNAL "Test HAVE_FEATURE")\n')
                self.assertEqual(self.cache.read_bytes(), self.original)

    def test_symbolic_link_loops_are_reported_without_a_traceback(self):
        loop = self.root / "loop.cmake"
        try:
            loop.symlink_to(loop.name)
        except OSError as error:
            self.skipTest(f"symbolic links unavailable: {error}")
        for arguments in ((str(self.cache), str(loop)), (str(loop), str(self.root / "seed.cmake"))):
            with self.subTest(arguments=arguments):
                result = subprocess.run([sys.executable, str(TOOL), *arguments],
                                        capture_output=True, text=True, encoding="utf-8")
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertIn(str(loop), result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertTrue(loop.is_symlink())
                self.assertEqual(os.readlink(loop), loop.name)
                self.assertFalse((self.root / "seed.cmake").exists())
                self.assertEqual(self.cache.read_bytes(), self.original)

    def test_filters_do_not_allow_overwriting_cache(self):
        for options in (("--include", "HAVE_*"), ("--include", "NO_MATCH_*"), ("--exclude", "HAVE_*")):
            with self.subTest(options=options):
                self.assert_rejected(self.cache, *options)

    def test_filters_preserve_cache_with_distinct_output(self):
        self.original += b"//Test OTHER_CHECK\nOTHER_CHECK:INTERNAL=0\n"
        self.cache.write_bytes(self.original)
        seed = self.root / "seed.cmake"
        feature = 'set("HAVE_FEATURE" "1" CACHE INTERNAL "Test HAVE_FEATURE")\n'
        other = 'set("OTHER_CHECK" "0" CACHE INTERNAL "Test OTHER_CHECK")\n'
        cases = (
            (("--include", "HAVE_*", "--include", "OTHER_*"), feature + other, 2),
            (("--include", "*", "--exclude", "OTHER_*"), feature, 1),
            (("--include", "have_*"), "", 0),
        )
        for options, expected, count in cases:
            with self.subTest(options=options):
                result = self.run_seed(seed, *options)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, f"{count} check results\n")
                self.assertEqual(seed.read_text(encoding="utf-8"), expected)
                self.assertEqual(self.cache.read_bytes(), self.original)


@unittest.skipUnless(shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")), "needs ninja and a C compiler")
class ConfigureSeedProject(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.root = Path(cls.directory.name)
        (cls.root / "source").mkdir()
        (cls.root / "source" / "CMakeLists.txt").write_text(PROJECT, encoding="utf-8")
        cls.compiler = Path(shutil.which("gcc") or shutil.which("cc")).as_posix()
        cls.fresh = cls.configure("fresh")

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    @classmethod
    def configure(cls, name, *extra):
        return subprocess.run(["cmake", *extra, "-S", str(cls.root / "source"), "-B", str(cls.root / name), "-G", "Ninja",
                               f"-DCMAKE_C_COMPILER={cls.compiler}"], check=True, capture_output=True, text=True).stdout

    def seed(self, cache, name):
        seed = self.root / name
        subprocess.run([sys.executable, str(TOOL), str(cache), str(seed)], check=True, capture_output=True)
        return seed

    def configure_cache_only(self, name, *extra):
        source = self.root / "cache-only-source"
        source.mkdir(exist_ok=True)
        (source / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(cache_round_trip NONE)\n", encoding="utf-8")
        return subprocess.run(["cmake", *extra, "-S", str(source), "-B", str(self.root / name), "-G", "Ninja"],
                              check=True, capture_output=True, text=True).stdout


class ConfigureSeedTests(ConfigureSeedProject):
    def test_only_check_results_are_seeded(self):
        found = configure_seed.checks(self.root / "fresh" / "CMakeCache.txt")
        self.assertEqual({n for n in found if "MINI_" in n},
                         {"MINI_HAVE_STDIO_H", "MINI_HAVE_MISSING_H", "MINI_HAVE_PRINTF", "MINI_COMPILES", "MINI_FAILS",
                          "HAVE_MINI_SIZEOF_INT", "MINI_SIZEOF_INT", "HAVE_MINI_SIZEOF_NONE", "MINI_SIZEOF_NONE"})
        self.assertNotIn("CMAKE_C_COMPILER", found)

    def test_cache_without_checks_writes_an_empty_seed(self):
        cache = self.root / "empty" / "CMakeCache.txt"
        cache.parent.mkdir()
        cache.write_text("//Path to a program.\nCMAKE_AR:FILEPATH=/usr/bin/ar\n", encoding="utf-8")
        self.assertEqual(self.seed(cache, "empty.cmake").read_text(encoding="utf-8"), "")

    def test_filtered_type_size_is_recomputed(self):
        seed = self.root / "guards.cmake"
        subprocess.run([sys.executable, str(TOOL), str(self.root / "fresh" / "CMakeCache.txt"), str(seed),
                        "--include", "HAVE_*"], check=True, capture_output=True)
        output = self.configure("guards", "-C", str(seed))
        self.assertIn("Check size of int", output)
        found = configure_seed.checks(self.root / "guards" / "CMakeCache.txt")
        self.assertEqual(found["MINI_SIZEOF_INT"][0], str(ctypes.sizeof(ctypes.c_int)))

    def test_seed_filters_leave_excluded_checks_to_the_new_configure(self):
        seed = self.root / "filtered.cmake"
        result = subprocess.run([sys.executable, str(TOOL), str(self.root / "fresh" / "CMakeCache.txt"), str(seed),
                                 "--include", "MINI_HAVE_*", "--include", "MINI_COMPILES", "--exclude", "*MISSING*"],
                                check=True, capture_output=True, text=True, encoding="utf-8")
        self.assertIn("3 check results", result.stdout)
        seeded = seed.read_text(encoding="utf-8")
        self.assertIn("MINI_HAVE_STDIO_H", seeded)
        self.assertIn("MINI_HAVE_PRINTF", seeded)
        self.assertIn("MINI_COMPILES", seeded)
        self.assertNotIn("MINI_HAVE_MISSING_H", seeded)
        self.assertNotIn("MINI_FAILS", seeded)
        output = self.configure("filter-seeded", "-C", str(seed))
        self.assertIn("Looking for mini_missing_header.h", output)
        self.assertNotIn("Looking for stdio.h", output)
        self.assertNotIn("Performing Test MINI_COMPILES", output)
        self.assertEqual(configure_seed.checks(self.root / "filter-seeded" / "CMakeCache.txt"),
                         configure_seed.checks(self.root / "fresh" / "CMakeCache.txt"))
        subprocess.run([sys.executable, str(TOOL), str(self.root / "fresh" / "CMakeCache.txt"), str(seed),
                        "--include", "no_match_*"], check=True, capture_output=True)
        self.assertEqual(seed.read_text(encoding="utf-8"), "")

    def test_prototype_definition_checks_are_seeded(self):
        source = self.root / "prototype-source"
        source.mkdir()
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(prototype_check C)\n'
            'include(CheckPrototypeDefinition)\n'
            'check_prototype_definition(puts "int puts(const char *s)" "0" "stdio.h" MINI_PUTS_MATCHES)\n'
            'check_prototype_definition(puts "int puts(char *s)" "0" "stdio.h" MINI_PUTS_DIFFERS)\n'
            'set(MINI_STRING_CONTROL "1" CACHE STRING "Not a check result")\n', encoding="utf-8")

        def configure(name, *extra):
            return subprocess.run(["cmake", *extra, "-S", str(source), "-B", str(self.root / name), "-G", "Ninja",
                                   f"-DCMAKE_C_COMPILER={self.compiler}"],
                                  check=True, capture_output=True, text=True).stdout

        fresh = configure("prototype-fresh")
        self.assertIn("Checking prototype puts for MINI_PUTS_MATCHES", fresh)
        self.assertIn("Checking prototype puts for MINI_PUTS_DIFFERS", fresh)
        cache = self.root / "prototype-fresh" / "CMakeCache.txt"
        found = configure_seed.checks(cache)
        self.assertEqual(found["MINI_PUTS_MATCHES"], ("1", "Have correct prototype for puts"))
        self.assertEqual(found["MINI_PUTS_DIFFERS"], ("0", "Have correct prototype for puts"))
        self.assertNotIn("MINI_STRING_CONTROL", found)

        seeded = self.seed(cache, "prototype.cmake")
        output = configure("prototype-seeded", "-C", str(seeded))
        self.assertNotIn("Checking prototype puts for", output)
        self.assertEqual(configure_seed.checks(self.root / "prototype-seeded" / "CMakeCache.txt"), found)


class ConfigureSeedCheckNameRoundTripTests(ConfigureSeedProject):
    def test_equals_names_round_trip(self):
        prefix = "P" * 65
        names = ("=PROBE", "=", "==PROBE", f"{prefix} =2", '"A"=PROBE', 'FOO":bar=2', 'BAR":TYPE=value')
        initial = self.root / "equals.cmake"
        initial.write_text("".join(f'set([[{name}]] TRUE CACHE INTERNAL [[Test {name}]])\n' for name in names),
                           encoding="utf-8")
        self.configure_cache_only("equals", "-C", str(initial))
        cache = self.root / "equals" / "CMakeCache.txt"
        expected = {name: ("TRUE", f"Test {name}") for name in names}
        self.assertEqual(configure_seed.checks(cache), expected)
        self.configure_cache_only("equals-seeded", "-C", str(self.seed(cache, "equals-seed.cmake")))
        self.assertEqual(configure_seed.checks(self.root / "equals-seeded" / "CMakeCache.txt"), expected)

    def test_flag_with_value_round_trips(self):
        cache = self.root / "flag.txt"
        cache.write_text("//Test SUPPORTS_Wformat=2\nSUPPORTS_Wformat=2:INTERNAL=1\n"
                         "//Result of TRY_COMPILE\nPROBE=2:INTERNAL=TRUE\n", encoding="utf-8")
        self.configure_cache_only("flag", "-C", str(self.seed(cache, "flag.cmake")))
        seeded = self.root / "flag" / "CMakeCache.txt"
        self.assertEqual(configure_seed.checks(seeded), {
            "SUPPORTS_Wformat=2": ("1", "Test SUPPORTS_Wformat=2"),
            "PROBE=2": ("TRUE", "Result of TRY_COMPILE"),
        })

    def test_check_names_starting_with_hash_round_trip(self):
        cache = self.root / "hash-check.txt"
        cache.write_text("//Result of TRY_COMPILE\n#PROBE:INTERNAL=TRUE\n#PROBE:INTERNAL=ignored\n", encoding="utf-8")
        self.configure_cache_only("hash-check", "-C", str(self.seed(cache, "hash-check.cmake")))
        seeded = self.root / "hash-check" / "CMakeCache.txt"
        self.assertEqual(configure_seed.checks(seeded), {"#PROBE": ("TRUE", "Result of TRY_COMPILE")})

    def test_check_names_with_leading_slashes_round_trip_through_cmake(self):
        source = self.root / "slash-check-source"
        source.mkdir()
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(slash_check C)\ninclude(CheckFunctionExists)\n'
            'check_function_exists(puts /MINI_HAVE_PUTS)\n'
            'check_function_exists(mini_missing_function /MINI_HAVE_MISSING)\n', encoding="utf-8")

        def configure(name, *extra):
            return subprocess.run(["cmake", *extra, "-S", str(source), "-B", str(self.root / name), "-G", "Ninja",
                                   f"-DCMAKE_C_COMPILER={self.compiler}"],
                                  check=True, capture_output=True, text=True).stdout

        fresh = configure("slash-fresh")
        self.assertIn("Looking for puts", fresh)
        self.assertIn("Looking for mini_missing_function", fresh)
        cache = self.root / "slash-fresh" / "CMakeCache.txt"
        found = configure_seed.checks(cache)
        self.assertEqual(found["/MINI_HAVE_PUTS"], ("1", "Have function puts"))
        self.assertEqual(found["/MINI_HAVE_MISSING"], ("", "Have function mini_missing_function"))
        output = configure("slash-seeded", "-C", str(self.seed(cache, "slash.cmake")))
        self.assertNotIn("Looking for puts", output)
        self.assertNotIn("Looking for mini_missing_function", output)
        self.assertEqual(configure_seed.checks(self.root / "slash-seeded" / "CMakeCache.txt"), found)

    def test_check_names_with_spaces_round_trip_through_cmake(self):
        cache = self.root / "named-check.txt"
        cache.write_text('//Test HAVE FEATURE\nHAVE FEATURE:INTERNAL=1\n', encoding="utf-8")
        output = self.configure_cache_only("named-check", "-C", str(self.seed(cache, "named-check.cmake")))
        self.assertNotRegex(output, r"CMake Error")
        seeded = self.root / "named-check" / "CMakeCache.txt"
        self.assertEqual(configure_seed.checks(seeded)["HAVE FEATURE"][0], "1")
        self.assertNotIn("HAVE:INTERNAL=", seeded.read_text(encoding="utf-8"))

    def test_check_names_with_colons_round_trip_through_cmake(self):
        source = self.root / "colon-check-source"
        source.mkdir(exist_ok=True)
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(colon_check C)\ninclude(CheckCSourceCompiles)\n'
            'check_c_source_compiles("int main(void) { return 0; }" "MINI_COLON:CHECK")\n', encoding="utf-8")
        fresh = subprocess.run(["cmake", "-S", str(source), "-B", str(self.root / "colon-fresh"), "-G", "Ninja",
                                f"-DCMAKE_C_COMPILER={self.compiler}"], check=True, capture_output=True, text=True).stdout
        self.assertIn("Performing Test MINI_COLON:CHECK", fresh)
        cache = self.root / "colon-fresh" / "CMakeCache.txt"
        self.assertIn('"MINI_COLON:CHECK":INTERNAL=1', cache.read_text(encoding="utf-8"))
        seeded = subprocess.run(["cmake", "-C", str(self.seed(cache, "colon.cmake")), "-S", str(source),
                                 "-B", str(self.root / "colon-seeded"), "-G", "Ninja",
                                 f"-DCMAKE_C_COMPILER={self.compiler}"], check=True, capture_output=True, text=True).stdout
        self.assertNotIn("Performing Test MINI_COLON:CHECK", seeded)
        self.assertEqual(configure_seed.checks(self.root / "colon-seeded" / "CMakeCache.txt"),
                         configure_seed.checks(cache))


class ConfigureSeedRoundTripTests(ConfigureSeedProject):
    def test_seeded_configure_runs_no_check_and_gets_the_same_results(self):
        self.assertRegex(self.fresh, r"Looking for|Performing Test|Check size of")
        output = self.configure("seeded", "-C", str(self.seed(self.root / "fresh" / "CMakeCache.txt", "seed.cmake")))
        self.assertNotRegex(output, r"Looking for|Performing Test|Check size of")
        fresh = configure_seed.checks(self.root / "fresh" / "CMakeCache.txt")
        self.assertEqual(configure_seed.checks(self.root / "seeded" / "CMakeCache.txt"), fresh)
        self.assertEqual(fresh["MINI_HAVE_STDIO_H"][0], "1")
        self.assertEqual(fresh["MINI_FAILS"][0], "")
        self.assertEqual(fresh["HAVE_MINI_SIZEOF_INT"][0], "TRUE")
        self.assertEqual(fresh["MINI_SIZEOF_INT"][0], str(ctypes.sizeof(ctypes.c_int)))
        self.assertEqual(fresh["HAVE_MINI_SIZEOF_NONE"][0], "FALSE")
        self.assertEqual(fresh["MINI_SIZEOF_NONE"][0], "")

    def test_try_run_results_round_trip_through_cmake(self):
        source = self.root / "try-run-source"
        source.mkdir(exist_ok=True)
        (source / "probe.c").write_text("int main(void) { return 3; }\n", encoding="utf-8")
        (source / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(try_run_check C)\nif(NOT DEFINED MINI_RUN)\n"
            '  message(STATUS "Running MINI_RUN")\n'
            "  try_run(MINI_RUN MINI_RUN_COMPILES ${CMAKE_BINARY_DIR}/probe ${CMAKE_SOURCE_DIR}/probe.c)\nendif()\n",
            encoding="utf-8")

        def configure(name, *extra):
            return subprocess.run(["cmake", *extra, "-S", str(source), "-B", str(self.root / name), "-G", "Ninja",
                                   f"-DCMAKE_C_COMPILER={self.compiler}"], check=True, capture_output=True, text=True).stdout

        self.assertIn("Running MINI_RUN", configure("try-run-fresh"))
        cache = self.root / "try-run-fresh" / "CMakeCache.txt"
        self.assertEqual(configure_seed.checks(cache)["MINI_RUN"][0], "3")
        self.assertNotIn("Running MINI_RUN", configure("try-run-seeded", "-C", str(self.seed(cache, "try-run.cmake"))))
        self.assertEqual(configure_seed.checks(self.root / "try-run-seeded" / "CMakeCache.txt"),
                         configure_seed.checks(cache))

    def test_values_with_cmake_syntax_round_trip(self):
        cache = self.root / "odd" / "CMakeCache.txt"
        cache.parent.mkdir()
        value = r'a;b "c" \d ${e} $f'
        cache.write_text(f"//Test MINI_ODD\nMINI_ODD:INTERNAL={value}\n", encoding="utf-8")
        self.configure_cache_only("odd-seeded", "-C", str(self.seed(cache, "odd.cmake")))
        seeded = (self.root / "odd-seeded" / "CMakeCache.txt").read_text(encoding="utf-8")
        self.assertIn(f"MINI_ODD:INTERNAL={value}\n", seeded)
        self.assertEqual(configure_seed.checks(self.root / "odd-seeded" / "CMakeCache.txt")["MINI_ODD"][0], value)

    def test_carriage_returns_round_trip(self):
        cache = self.root / "carriage.txt"
        cache.write_bytes(b"//Test help\rtail\r\nMINI\rNAME:INTERNAL=before\rafter\r\n")
        seed = self.seed(cache, "carriage.cmake")
        self.assertEqual(seed.read_bytes(), b'set("MINI\\rNAME" "before\\rafter" CACHE INTERNAL "Test help\\rtail")\n')
        self.configure_cache_only("carriage", "-C", str(seed))
        self.assertEqual(configure_seed.checks(self.root / "carriage" / "CMakeCache.txt"),
                         {"MINI\rNAME": ("before\rafter", "Test help\rtail")})

    def test_literal_at_references_round_trip(self):
        cache = self.root / "literal.txt"
        cache.write_text("//Test @CMAKE_VERSION@\nMINI_@CMAKE_VERSION@:INTERNAL=path\\@CMAKE_VERSION@\n",
                         encoding="utf-8")
        self.configure_cache_only("literal", "-C", str(self.seed(cache, "literal.cmake")))
        self.assertEqual(configure_seed.checks(self.root / "literal" / "CMakeCache.txt"),
                         {"MINI_@CMAKE_VERSION@": (r"path\@CMAKE_VERSION@", "Test @CMAKE_VERSION@")})

    def test_values_cmake_quotes_for_trailing_whitespace_round_trip(self):
        source = self.root / "quoted-source"
        source.mkdir(exist_ok=True)
        (source / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(quoted_check NONE)\nif(NOT DEFINED MINI_SPACE)\n"
            '  set(MINI_SPACE "abc " CACHE INTERNAL "Test MINI_SPACE")\n'
            '  set(MINI_TAB "a\\t" CACHE INTERNAL "Test MINI_TAB")\nendif()\n'
            'message(STATUS "MINI_SPACE=[${MINI_SPACE}] MINI_TAB=[${MINI_TAB}]")\n', encoding="utf-8")

        def configure(name, *extra):
            return subprocess.run(["cmake", *extra, "-S", str(source), "-B", str(self.root / name), "-G", "Ninja"],
                                  check=True, capture_output=True, text=True).stdout

        self.assertIn("MINI_SPACE=[abc ] MINI_TAB=[a\t]", configure("quoted-fresh"))
        cache = self.root / "quoted-fresh" / "CMakeCache.txt"
        self.assertIn("MINI_SPACE:INTERNAL='abc '\n", cache.read_text(encoding="utf-8"))
        self.assertEqual({name: entry[0] for name, entry in configure_seed.checks(cache).items()},
                         {"MINI_SPACE": "abc ", "MINI_TAB": "a\t"})
        output = configure("quoted-seeded", "-C", str(self.seed(cache, "quoted.cmake")))
        self.assertIn("MINI_SPACE=[abc ] MINI_TAB=[a\t]", output)
        self.assertEqual(configure_seed.checks(self.root / "quoted-seeded" / "CMakeCache.txt"), configure_seed.checks(cache))



class ChecksParsingTests(unittest.TestCase):
    def test_cache_padding_matches_cmake(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_bytes(b"//Test LEADING\nLEADING:INTERNAL=  value \t\n"
                              b"//Test BLANK\nBLANK:INTERNAL= \t \n"
                              b"//Test QUOTED\nQUOTED:INTERNAL='value\t '  \n"
                              b"//CHECK_TYPE_SIZE: sizeof(long)\nSIZE:INTERNAL=0 \t\n"
                              b"//Result of TRY_COMPILE\nHAVE_SIZE:INTERNAL=TRUE\n")
            self.assertEqual(configure_seed.checks(cache), {
                "LEADING": ("  value", "Test LEADING"),
                "BLANK": (" \t ", "Test BLANK"),
                "QUOTED": ("value\t ", "Test QUOTED"),
            })

    def test_later_non_check_assignment_supersedes_a_check(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            for later in ("//User option\nHAVE_EXAMPLE:BOOL=OFF\n",
                          '//Test HAVE_EXAMPLE\n"HAVE_EXAMPLE"=manual:INTERNAL=1\n',
                          "//Manual entry\nHAVE_EXAMPLE:INTERNAL=manual\n",
                          "HAVE_EXAMPLE=manual\n",
                          '"HAVE_EXAMPLE"=manual\n',
                          '"HAVE_EXAMPLE"=path":INTERNAL=1\n',
                          "HAVE_EXAMPLE:=manual\n",
                          '"HAVE_EXAMPLE":INTERNAL=undocumented'):
                with self.subTest(later=later):
                    cache.write_text("//Have function example\nHAVE_EXAMPLE:INTERNAL=1\n" + later, encoding="utf-8")
                    self.assertEqual(configure_seed.checks(cache), {})

    def test_nonregular_cache_is_rejected_before_opening_it(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(OSError, "configure cache must be a regular file"):
                configure_seed.checks(directory)

    def test_unicode_line_separators_are_preserved_in_cache_fields(self):
        entries = {
            f"FEATURE_{index}_{separator}_TAIL": (f"before{separator}after", f"Test help{separator}tail")
            for index, separator in enumerate(("\u0085", "\u2028", "\u2029"))
        }
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            for newline in ("\n", "\r\n"):
                for encoding in ("utf-8", "utf-8-sig"):
                    with self.subTest(newline=newline, encoding=encoding):
                        text = newline.join(f"//{doc}{newline}{name}:INTERNAL={value}"
                                            for name, (value, doc) in entries.items())
                        cache.write_bytes(text.encode(encoding))
                        self.assertEqual(configure_seed.checks(cache), entries)

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "CMake and Ninja are required for cache round trips")
    def test_unicode_cache_fields_survive_real_cmake_seed_round_trip(self):
        entries = {
            f"FEATURE_{index}_{separator}_TAIL": (f"before{separator}after", f"Test help{separator}tail")
            for index, separator in enumerate(("\u0085", "\u2028", "\u2029"))
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            source.mkdir()
            lines = ["cmake_minimum_required(VERSION 3.20)", "project(unicode_cache NONE)"]
            for index, (name, (value, doc)) in enumerate(entries.items()):
                lines.extend(("if(NOT REQUIRE_SEED)",
                              f"set({configure_seed.quote(name)} {configure_seed.quote(value)} CACHE INTERNAL {configure_seed.quote(doc)})",
                              "endif()",
                              f"get_property(help CACHE {configure_seed.quote(name)} PROPERTY HELPSTRING)",
                              f"get_property(value CACHE {configure_seed.quote(name)} PROPERTY VALUE)",
                              f'file(WRITE "${{CMAKE_BINARY_DIR}}/{index}.help" "${{help}}")',
                              f'file(WRITE "${{CMAKE_BINARY_DIR}}/{index}.value" "${{value}}")'))
            (source / "CMakeLists.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
            first, second = root / "first", root / "second"
            configured = subprocess.run(["cmake", "-S", str(source), "-B", str(first), "-G", "Ninja"], capture_output=True)
            self.assertEqual(configured.returncode, 0, configured.stderr.decode("utf-8", errors="replace"))
            cache = first / "CMakeCache.txt"
            self.assertEqual(configure_seed.checks(cache), entries)
            seed = root / "seed.cmake"
            subprocess.run([sys.executable, str(TOOL), str(cache), str(seed)], check=True, capture_output=True)
            subprocess.run(["cmake", "-C", str(seed), "-DREQUIRE_SEED=ON", "-S", str(source), "-B", str(second), "-G", "Ninja"],
                           check=True, capture_output=True)
            self.assertEqual(configure_seed.checks(second / "CMakeCache.txt"), entries)
            for index, (value, doc) in enumerate(entries.values()):
                for build in (first, second):
                    self.assertEqual((build / f"{index}.value").read_text(encoding="utf-8"), value)
                    self.assertEqual((build / f"{index}.help").read_text(encoding="utf-8"), doc)

    def test_architecture_dependent_sizes_leave_compile_guards_to_cmake(self):
        entries = {
            "ARCH_SIZE": ("0", "CHECK_TYPE_SIZE: sizeof(architecture_type)"),
            "SECOND_SIZE": ("0", "CHECK_TYPE_SIZE: sizeof(other_type)"),
            "HAVE_ARCH_SIZE": ("TRUE", "Result of TRY_COMPILE"),
            "CUSTOM_RESULT": ("TRUE", "Result of TRY_COMPILE"),
            "UNRELATED_COMPILE": ("FALSE", "Result of TRY_COMPILE"),
            "CONSTANT_SIZE": ("8", "CHECK_TYPE_SIZE: sizeof(long long)"),
            "MISSING_SIZE": ("", "CHECK_TYPE_SIZE: missing_type unknown"),
            "HAVE_HEADER": ("1", "Have include stdio.h"),
            "SIMPLE_TEST": ("1", "Test SIMPLE_TEST"),
            "RUN_RESULT": ("0", "Result of TRY_RUN"),
        }
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_text("".join(f"//{doc}\n{name}:INTERNAL={value}\n"
                                     for name, (value, doc) in entries.items()), encoding="utf-8")
            expected = {name: entry for name, entry in entries.items()
                        if name in {"CONSTANT_SIZE", "MISSING_SIZE", "HAVE_HEADER", "SIMPLE_TEST", "RUN_RESULT"}}
            self.assertEqual(configure_seed.checks(cache), expected)

    def test_compile_guards_are_retained_without_architecture_dependent_sizes(self):
        entries = {
            "CONSTANT_SIZE": ("8", "CHECK_TYPE_SIZE: sizeof(long long)"),
            "HAVE_CONSTANT_SIZE": ("TRUE", "Result of TRY_COMPILE"),
            "MISSING_SIZE": ("", "CHECK_TYPE_SIZE: missing_type unknown"),
            "CUSTOM_RESULT": ("FALSE", "Result of TRY_COMPILE"),
            "ZERO_TEST": ("0", "Test ZERO_TEST"),
        }
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_text("".join(f"//{doc}\n{name}:INTERNAL={value}\n"
                                     for name, (value, doc) in entries.items()), encoding="utf-8")
            self.assertEqual(configure_seed.checks(cache), entries)

    def test_filters_cannot_seed_architecture_dependent_compile_guards(self):
        with tempfile.TemporaryDirectory() as directory:
            cache, seed = Path(directory) / "CMakeCache.txt", Path(directory) / "seed.cmake"
            cache.write_text("//CHECK_TYPE_SIZE: sizeof(architecture_type)\nARCH_SIZE:INTERNAL=0\n"
                             "//Result of TRY_COMPILE\nHAVE_ARCH_SIZE:INTERNAL=TRUE\n"
                             "//Result of TRY_COMPILE\nCUSTOM_RESULT:INTERNAL=TRUE\n"
                             "//Have include stdio.h\nHAVE_HEADER:INTERNAL=1\n", encoding="utf-8")
            for options in ((), ("--include", "*RESULT"), ("--include", "HAVE_*"),
                            ("--include", "ARCH_SIZE"), ("--exclude", "ARCH_SIZE")):
                with self.subTest(options=options):
                    result = subprocess.run([sys.executable, str(TOOL), str(cache), str(seed), *options],
                                            capture_output=True, encoding="utf-8")
                    self.assertEqual(result.returncode, 0, result.stderr)
                    text = seed.read_text(encoding="utf-8")
                    self.assertNotIn("ARCH_SIZE", text)
                    self.assertNotIn("CUSTOM_RESULT", text)
                    if not options or options in (("--include", "HAVE_*"), ("--exclude", "ARCH_SIZE")):
                        self.assertIn("HAVE_HEADER", text)

    def test_multiline_help_is_classified_by_its_first_line(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_text("//Test HAVE_MULTILINE\n//\\ncontinued help\nHAVE_MULTILINE:INTERNAL=1\n"
                             "//An ordinary entry\n//Test NOT_A_CHECK\nORDINARY:INTERNAL=0\n"
                             "//Test BEFORE_BLANK\n\nUNRELATED:INTERNAL=1\n"
                             "//Test SINGLE\nSINGLE:INTERNAL=\n", encoding="utf-8")
            self.assertEqual(configure_seed.checks(cache), {
                "HAVE_MULTILINE": ("1", "Test HAVE_MULTILINE\ncontinued help"),
                "SINGLE": ("", "Test SINGLE"),
            })

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "CMake and Ninja are required for cache round trips")
    def test_multiline_help_from_real_cmake_survives_seed_round_trip(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            source.mkdir()
            (source / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(cache_help NONE)\n'
                'if(REQUIRE_SEED AND (NOT DEFINED HAVE_MULTILINE OR NOT DEFINED HAVE_LONG))\n'
                'message(FATAL_ERROR "seed did not preload both check results")\n'
                'endif()\n'
                'if(NOT DEFINED HAVE_MULTILINE)\n'
                'set(HAVE_MULTILINE 1 CACHE INTERNAL "Test HAVE_MULTILINE\ncontinued help")\n'
                'endif()\n'
                'if(NOT DEFINED HAVE_LONG)\n'
                'set(HAVE_LONG 0 CACHE INTERNAL "Test HAVE_LONG with a long description that CMake wraps into multiple comment lines when writing its cache file")\n'
                'endif()\n'
                'foreach(name HAVE_MULTILINE HAVE_LONG)\n'
                'get_property(help CACHE ${name} PROPERTY HELPSTRING)\n'
                'file(WRITE "${CMAKE_BINARY_DIR}/${name}.help" "${help}")\n'
                'file(WRITE "${CMAKE_BINARY_DIR}/${name}.value" "${${name}}")\n'
                'endforeach()\n', encoding="utf-8")
            first, second = root / "first", root / "second"
            subprocess.run(["cmake", "-S", str(source), "-B", str(first), "-G", "Ninja"], check=True, capture_output=True)
            checks = configure_seed.checks(first / "CMakeCache.txt")
            self.assertEqual(checks, {
                "HAVE_MULTILINE": ("1", "Test HAVE_MULTILINE\ncontinued help"),
                "HAVE_LONG": ("0", "Test HAVE_LONG with a long description that CMake wraps into multiple comment lines when writing its cache file"),
            })
            seed = root / "seed.cmake"
            subprocess.run([sys.executable, str(TOOL), str(first / "CMakeCache.txt"), str(seed)], check=True, capture_output=True)
            subprocess.run(["cmake", "-C", str(seed), "-DREQUIRE_SEED=ON", "-S", str(source), "-B", str(second), "-G", "Ninja"], check=True, capture_output=True)
            self.assertEqual(configure_seed.checks(second / "CMakeCache.txt"), checks)
            for name, (value, help_text) in checks.items():
                self.assertEqual((second / f"{name}.help").read_text(encoding="utf-8"), help_text)
                self.assertEqual((second / f"{name}.value").read_text(encoding="utf-8"), value)

    def test_quoted_check_names_are_parsed(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_text('//Test MINI_COLON\n"MINI_COLON:CHECK":INTERNAL=1\n'
                             '//Test MINI_TEXT\n"MINI_TEXT:CHECK":INTERNAL=path":mode=1\n'
                             '//Test MINI_COLON_QUOTE\n"MINI_"X":COLON":INTERNAL=0\n'
                             '//An ordinary entry\n"ORDINARY:COLON":INTERNAL=1\n'
                             '"MALFORMED:COLON":INTERNAL=1\n'
                             '//Test AMBIGUOUS\n"A:B":INTERNAL=abc":INTERNAL=1\n', encoding="utf-8")
            self.assertEqual(configure_seed.checks(cache), {
                "MINI_COLON:CHECK": ("1", "Test MINI_COLON"),
                "MINI_TEXT:CHECK": ('path":mode=1', "Test MINI_TEXT"),
                'MINI_"X":COLON': ("0", "Test MINI_COLON_QUOTE"),
            })
            entry = '//Test FOO\nFOO:INTERNAL=1\n//Test FOO":bar=2\n"FOO":bar=2":INTERNAL=TRUE\n'
            cache.write_text(entry, encoding="utf-8")
            self.assertEqual(configure_seed.checks(cache), {
                "FOO": ("1", "Test FOO"),
                'FOO":bar=2': ("TRUE", 'Test FOO":bar=2'),
            })
            for kind in ("bool", "", "STRING"):
                with self.subTest(kind=kind):
                    cache.write_text(entry + f'"FOO":bar=2":{kind}=0\n', encoding="utf-8")
                    self.assertEqual(configure_seed.checks(cache), {"FOO": ("1", "Test FOO")})
            cache.write_text('//Test A\nA:INTERNAL=1\n//Test "A"=PROBE\n"A"=PROBE:INTERNAL=TRUE\n'
                             '"A"=PROBE:BOOL=OFF\n', encoding="utf-8")
            self.assertEqual(configure_seed.checks(cache), {"A": ("1", "Test A")})

    def test_quoted_values_do_not_override_checks_with_different_help(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            with self.subTest("typed entry"):
                cache.write_text('//Test A:B":INTERNAL=path\n"A:B":INTERNAL=path":INTERNAL=TRUE\n'
                                 '//Result of TRY_COMPILE\n"A:B":INTERNAL=path":mode=1\n', encoding="utf-8")
                self.assertEqual(configure_seed.checks(cache), {
                    'A:B":INTERNAL=path': ("TRUE", 'Test A:B":INTERNAL=path'),
                    "A:B": ('path":mode=1', "Result of TRY_COMPILE"),
                })
            with self.subTest("untyped override"):
                cache.write_text('//Test A\nA:INTERNAL=1\n//Test "A"=manual\n"A"=manual:INTERNAL=TRUE\n'
                                 '//Test A\n"A"=manual:INTERNAL=1\n', encoding="utf-8")
                self.assertEqual(configure_seed.checks(cache), {'"A"=manual': ("TRUE", 'Test "A"=manual')})

    def test_checks_reads_cache_with_utf8_bom(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_bytes(b"\xef\xbb\xbf//Test FIRST_CHECK\nFIRST_CHECK:INTERNAL=1\n")
            found = configure_seed.checks(cache)
            self.assertEqual(found, {"FIRST_CHECK": ("1", "Test FIRST_CHECK")})

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with mock.patch.object(configure_seed.sys, "stdout", out), mock.patch.object(configure_seed.sys, "stderr", err):
            try:
                configure_seed.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class SelectionTests(unittest.TestCase):
    def test_filtered_size_result_leaves_its_compile_guard_to_cmake(self):
        unrelated = {
            "HAVE_OTHER": ("TRUE", "Result of TRY_COMPILE"),
            "HAVE_HEADER": ("1", "Have include stdio.h"),
        }
        results = {
            **unrelated,
            "SIZEOF_INT": ("4", "CHECK_TYPE_SIZE: sizeof(int)"),
            "HAVE_SIZEOF_INT": ("TRUE", "Result of TRY_COMPILE"),
        }
        self.assertEqual(configure_seed.selected(results, ["HAVE_*"], []), unrelated)
        self.assertEqual(configure_seed.selected(results, [], ["SIZEOF_INT"]), unrelated)
        self.assertEqual(configure_seed.selected(results, [], []), results)

    def test_selected_keeps_everything_without_filters_and_matches_includes(self):
        results = {'APS5_A': 1, 'APS5_B': 2, 'OTHER': 3}
        self.assertEqual(configure_seed.selected(results, [], []), results)
        self.assertEqual(configure_seed.selected(results, ['APS5_*'], []), {'APS5_A': 1, 'APS5_B': 2})

    def test_selected_exclude_removes_matches_even_when_included(self):
        results = {'APS5_A': 1, 'APS5_B': 2}
        self.assertEqual(configure_seed.selected(results, ['APS5_*'], ['APS5_B']), {'APS5_A': 1})
class RenderLineTests(unittest.TestCase):
    def test_render_writes_one_cache_line_per_entry_in_name_order(self):
        self.assertEqual(configure_seed.render({'APS5_A': ('1', 'doc')}), 'set("APS5_A" "1" CACHE INTERNAL "doc")\n')
        lines = configure_seed.render({'B': ('2', 'two'), 'A': ('1', 'one')}).splitlines()
        self.assertTrue(lines[0].startswith('set("A"'))
        self.assertTrue(lines[1].startswith('set("B"'))
class WriteSeedTests(unittest.TestCase):
    def test_write_seed_creates_the_parent_folder_and_the_exact_text(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / 'sub' / 'seed.cmake'
            configure_seed.write_seed(target, 'set(A 1)\n')
            self.assertEqual(target.read_text(encoding='utf-8'), 'set(A 1)\n')

    def test_write_seed_replaces_content_and_leaves_no_temporary_file(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / 'seed.cmake'
            target.write_text('old', encoding='utf-8')
            configure_seed.write_seed(target, 'new\n')
            self.assertEqual(target.read_text(encoding='utf-8'), 'new\n')
            self.assertEqual(list(Path(directory).glob('.configure-seed-*')), [])


if __name__ == "__main__":
    unittest.main()
