import io
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_linux_release_abi


def make_archive(path, files):
    with tarfile.open(path, "w:gz") as archive:
        for name, data in files.items():
            member = tarfile.TarInfo(name)
            member.size = len(data)
            archive.addfile(member, io.BytesIO(data))


class Tests(unittest.TestCase):
    def test_version_needs_rejects_incomplete_and_extra_provider_records(self):
        incomplete = (
            "Version needs section '.gnu.version_r' contains 1 entry:\n"
            "  000000: Version: 1 File: libc.so.6 Cnt: 2\n"
            "  0x0010: Name: GLIBC_2.38 Flags: none Version: 2\n")
        extra = (
            "Version needs section '.gnu.version_r' contains 1 entry:\n"
            "  000000: Version: 1 File: libc.so.6 Cnt: 1\n"
            "  0x0010: Name: GLIBC_2.38 Flags: none Version: 2\n"
            "  0x0020: Name: GLIBC_2.43 Flags: none Version: 3\n")
        complete = (
            "Version needs section '.gnu.version_r' contains 1 entry:\n"
            "  000000: Version: 1 File: libc.so.6 Cnt: 2\n"
            "  0x0010: Name: GLIBC_2.38 Flags: none Version: 2\n"
            "  0x0020: Name: GLIBC_2.43 Flags: none Version: 3\n")
        with self.assertRaisesRegex(ValueError, "libc.so.6 declares 2 version requirements but listed 1"):
            tuple(check_linux_release_abi.version_needs(incomplete))
        with self.assertRaisesRegex(ValueError, "libc.so.6 declares 1 version requirements but listed 2"):
            tuple(check_linux_release_abi.version_needs(extra))
        self.assertEqual(tuple(check_linux_release_abi.version_needs(complete)),
                         (("libc.so.6", "GLIBC_2.38"), ("libc.so.6", "GLIBC_2.43")))

    def test_incomplete_version_needs_reaches_cli_with_archive_and_member(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bundle = root / "prx-linux.tar.gz"
            make_archive(bundle, {"libs/libc.prx": b"runtime"})
            listing = (
                "Version needs section '.gnu.version_r' contains 1 entry:\n"
                "  000000: Version: 1 File: libc.so.6 Cnt: 2\n"
                "  0x0010: Name: GLIBC_2.38 Flags: none Version: 2\n")
            errors = io.StringIO()
            with patch.object(check_linux_release_abi, "read_version_info", return_value=listing), \
                    patch.object(sys, "stderr", errors), patch.object(sys, "stdout", io.StringIO()):
                with self.assertRaises(SystemExit) as raised:
                    check_linux_release_abi.main([str(bundle)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(f"{bundle}:libs/libc.prx", errors.getvalue())
            self.assertIn("libc.so.6 declares 2 version requirements but listed 1", errors.getvalue())

    def test_limits_use_requirements_and_accept_existing_abi_variants(self):
        listing = """Version definition section '.gnu.version_d' contains 1 entry:
  0x0030: Rev: 1 Flags: none Index: 2 Cnt: 1 Name: GLIBCXX_3.4.99
Version needs section '.gnu.version_r' contains 2 entries:
  000000: Version: 1 File: libm.so.6 Cnt: 4
  0x0010: Name: GLIBC_2.9 Flags: none Version: 2
  0x0020: Name: GLIBC_2.38 Flags: none Version: 3
  0x0030: Name: GLIBC_ABI_DT_RELR Flags: none Version: 4
  0x0040: Name: GLIBC_2.43 Flags: none Version: 5
  0x0050: Version: 1 File: libstdc++.so.6 Cnt: 7
  0x0060: Name: GLIBCXX_3.4.31 Flags: none Version: 6
  0x0070: Name: GLIBCXX_3.4.32 Flags: none Version: 7
  0x0080: Name: CXXABI_1.3.9 Flags: none Version: 8
  0x0090: Name: CXXABI_1.3.14 Flags: none Version: 9
  0x00a0: Name: CXXABI_1.3.15 Flags: none Version: 10
  0x00b0: Name: CXXABI_TM_1 Flags: none Version: 11
  0x00c0: Name: CXXABI_FLOAT128 Flags: none Version: 12
"""
        self.assertEqual(list(check_linux_release_abi.incompatible_versions(listing)), [
            "requires GLIBC_2.43 from libm.so.6 (release baseline: GLIBC_2.38)",
            "requires GLIBCXX_3.4.32 from libstdc++.so.6 (release baseline: GLIBCXX_3.4.31)",
            "requires CXXABI_1.3.15 from libstdc++.so.6 (release baseline: CXXABI_1.3.14)",
        ])

    def test_direct_runtime_entries_include_optional_shared_libraries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bundle = root / "prx-linux.tar.gz"
            make_archive(bundle, {
                "libs/libc.prx": b"guest runtime",
                "libs/libmimalloc.so": b"allocator",
                "libs/libTracyClient.so.0.11.1": b"tracy",
                "libs/licenses/libc.prx": b"licence outside runtime directory",
            })
            selected = []

            def read_elf(path):
                selected.append(path.read_bytes())
                return "No version information found in this file."

            with patch.object(check_linux_release_abi, "read_version_info", side_effect=read_elf):
                self.assertEqual(check_linux_release_abi.check_archive(bundle, root / "runtime.elf"), (3, []))
            self.assertEqual(selected, [b"guest runtime", b"allocator", b"tracy"])

    @unittest.skipUnless(
        sys.platform == "linux" and platform.machine() == "x86_64" and platform.libc_ver()[0] == "glibc" and
        all(shutil.which(tool) for tool in ("gcc", "readelf")),
        "requires x86-64 Linux with glibc, GCC and readelf",
    )
    def test_real_glibc_runtime_with_packed_relative_relocations_is_accepted(self):
        _, glibc = platform.libc_ver()
        if tuple(map(int, glibc.split(".")[:2])) < (2, 36):
            self.skipTest("GLIBC_ABI_DT_RELR requires glibc 2.36 or later")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "packed.c"
            source.write_text(
                '#include <stdio.h>\nstatic const char text[] = "probe";\n'
                'const char *message = text;\nint probe(void) { return puts(message); }\n',
                encoding="utf-8")
            runtime = root / "libpacked.prx"
            link = subprocess.run(
                ["gcc", "-shared", "-fPIC", "-Wl,--fatal-warnings,-z,pack-relative-relocs",
                 "-o", str(runtime), str(source)],
                capture_output=True, text=True, timeout=20, env={**os.environ, "LC_ALL": "C"},
            )
            if link.returncode and any(
                "pack-relative-relocs" in line and any(word in line for word in ("ignored", "unknown", "unsupported", "unrecognized"))
                for line in link.stderr.splitlines()
            ):
                self.skipTest("the GCC linker does not support -z pack-relative-relocs")
            self.assertEqual(link.returncode, 0, link.stderr)
            self.assertIn(("libc.so.6", "GLIBC_ABI_DT_RELR"), tuple(check_linux_release_abi.version_needs(
                check_linux_release_abi.read_version_info(runtime))))
            bundle = root / "prx-linux.tar.gz"
            make_archive(bundle, {"libs/libpacked.prx": runtime.read_bytes()})
            self.assertEqual(check_linux_release_abi.check_archive(bundle, root / "scratch.elf"), (1, []))

    def test_unicode_archive_path_is_written_to_an_ascii_stream(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "界"
            root.mkdir()
            bundle = root / "prx-linux.tar.gz"
            make_archive(bundle, {"libs/libc.prx": b"guest runtime"})
            output, errors = io.BytesIO(), io.BytesIO()
            stdout = io.TextIOWrapper(output, encoding="ascii", errors="strict")
            stderr = io.TextIOWrapper(errors, encoding="ascii", errors="strict")
            try:
                with patch.object(check_linux_release_abi, "read_version_info",
                                  return_value="No version information found in this file."), \
                        patch.object(sys, "stdout", stdout), patch.object(sys, "stderr", stderr):
                    self.assertEqual(check_linux_release_abi.main([str(bundle)]), 0)
                stdout.flush()
                self.assertIn("界", output.getvalue().decode("utf-8"))
            finally:
                stdout.detach()
                stderr.detach()

    def test_bad_archive_names_the_archive(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / "bad.tar.gz"
            archive.write_bytes(b"not a gzip")
            with self.assertRaises(ValueError) as raised:
                check_linux_release_abi.check_archive(archive, root / "runtime.elf")
            self.assertIn(str(archive), str(raised.exception))
            self.assertIn("not a gzip file", str(raised.exception))

    def test_duplicate_runtime_destinations_are_rejected_before_second_read(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for index, records in enumerate((("libs/a.prx", "libs/a.prx"),
                                             ("libs/a.prx", "./libs/a.prx"))):
                archive = root / f"duplicate-{index}.tar.gz"
                with tarfile.open(archive, "w:gz") as output:
                    for member_name in records:
                        payload = member_name.encode()
                        member = tarfile.TarInfo(member_name)
                        member.size = len(payload)
                        output.addfile(member, io.BytesIO(payload))
                with self.subTest(records=records), patch.object(
                        check_linux_release_abi, "read_version_info",
                        return_value="No version information found in this file.") as read_elf:
                    with self.assertRaisesRegex(ValueError, "duplicate runtime destination") as raised:
                        check_linux_release_abi.check_archive(archive, root / "runtime.elf")
                    self.assertIn(records[0], str(raised.exception))
                    self.assertIn(records[1], str(raised.exception))
                    self.assertEqual(read_elf.call_count, 1)

            distinct = root / "distinct.tar.gz"
            make_archive(distinct, {"libs/a.prx": b"a", "libs/b.so": b"b"})
            separate = root / "separate.tar.gz"
            make_archive(separate, {"libs/a.prx": b"a"})
            with patch.object(check_linux_release_abi, "read_version_info",
                              return_value="No version information found in this file."):
                self.assertEqual(check_linux_release_abi.check_archive(distinct, root / "runtime.elf"), (2, []))
                self.assertEqual(check_linux_release_abi.check_archive(separate, root / "runtime.elf"), (1, []))

    def test_no_runtime_libraries_is_an_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bundle = root / "prx-linux.tar.gz"
            make_archive(bundle, {"libs/licenses/libc.txt": b"licence"})
            with self.assertRaisesRegex(ValueError, "no runtime libraries"):
                check_linux_release_abi.check_archive(bundle, root / "runtime.elf")

    @unittest.skipUnless(
        sys.platform == "linux" and platform.machine() == "x86_64" and
        all(shutil.which(tool) for tool in ("as", "ld", "readelf")),
        "requires Linux x86-64 GNU binutils",
    )
    def test_real_elf_detects_the_newer_runtime_requirement(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def run(*command):
                return subprocess.run(command, cwd=root, check=True, capture_output=True, timeout=20)

            (root / "provides.s").write_text(".globl sample\nsample:\n ret\n", encoding="utf-8")
            (root / "uses.s").write_text(".globl use_sample\nuse_sample:\n jmp sample@PLT\n", encoding="utf-8")
            run("as", "-o", "provides.o", "provides.s")
            run("as", "-o", "uses.o", "uses.s")
            tool = Path(check_linux_release_abi.__file__).resolve()
            for version, provider in (("GLIBC_2.43", "libexample.so"), ("CXXABI_1.3.15", "libstdc++.so.6")):
                with self.subTest(version=version):
                    (root / "versions.map").write_text(f"{version} {{ global: sample; local: *; }};\n",
                                                       encoding="utf-8")
                    run("ld", "-shared", "-soname", provider, "--version-script=versions.map",
                        "-o", provider, "provides.o")
                    run("ld", "-shared", "-o", "uses.prx", "uses.o", f"./{provider}")
                    compatible = root / "prx-linux-v1.tar.gz"
                    incompatible = root / "prx-linux-unpatched-v1.tar.gz"
                    make_archive(compatible, {"libs/libexample.prx": (root / provider).read_bytes()})
                    make_archive(incompatible, {"libs/libexample.prx": (root / "uses.prx").read_bytes()})
                    self.assertEqual(run(sys.executable, str(tool), str(compatible)).returncode, 0)
                    result = subprocess.run(
                        [sys.executable, str(tool), str(compatible), str(incompatible)],
                        capture_output=True, text=True, timeout=20,
                    )
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn(f"{incompatible}:libs/libexample.prx: requires {version} from {provider}", result.stderr)
                    self.assertEqual(result.stdout.count("checked 1 runtime libraries"), 2)


class ClosedPipeTests(unittest.TestCase):
    def run_main_with_closed_stdout(self, listing):
        with tempfile.TemporaryDirectory() as directory:
            bundle = Path(directory) / "prx-linux.tar.gz"
            make_archive(bundle, {"libs/libc.prx": b"guest runtime"})
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            stream = os.fdopen(write_fd, "w", encoding="utf-8")
            errors = io.StringIO()
            try:
                with patch.object(check_linux_release_abi, "read_version_info", return_value=listing), \
                        patch.object(sys, "stdout", stream), patch.object(sys, "stderr", errors):
                    code = check_linux_release_abi.main([str(bundle)])
                return code, errors.getvalue()
            finally:
                stream.close()

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        clean = "No version information found in this file."
        problem = (
            "Version needs section '.gnu.version_r' contains 1 entry:\n"
            "  000000: Version: 1 File: libm.so.6 Cnt: 1\n"
            "  0x0010: Name: GLIBC_2.43 Flags: none Version: 2\n"
        )
        for listing, expected in ((clean, 0), (problem, 1)):
            with self.subTest(expected=expected):
                code, errors = self.run_main_with_closed_stdout(listing)
                self.assertEqual(code, expected)
                if expected:
                    self.assertIn("GLIBC_2.43", errors)
                else:
                    self.assertEqual(errors, "")

    def test_write_stdout_ignores_absent_stdout(self):
        original = check_linux_release_abi.sys.stdout
        try:
            check_linux_release_abi.sys.stdout = None
            check_linux_release_abi.write_stdout("output")
        finally:
            check_linux_release_abi.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = check_linux_release_abi.sys.stdout
        try:
            broken = BrokenPipe()
            check_linux_release_abi.sys.stdout = broken
            with patch.object(check_linux_release_abi.os, "open", side_effect=OSError(24, "too many open files")):
                check_linux_release_abi.write_stdout("output")
            self.assertIsNot(check_linux_release_abi.sys.stdout, broken)
            check_linux_release_abi.sys.stdout.flush()
        finally:
            check_linux_release_abi.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = check_linux_release_abi.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            check_linux_release_abi.sys.stdout = broken
            with patch.object(check_linux_release_abi.os, "open", return_value=devnull), \
                    patch.object(check_linux_release_abi.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                check_linux_release_abi.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(check_linux_release_abi.sys.stdout, broken)
            check_linux_release_abi.sys.stdout.flush()
        finally:
            check_linux_release_abi.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
