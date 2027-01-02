import contextlib
import io
import gzip
import hashlib
import json
import os
import ctypes
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import unittest
import zipfile
from contextlib import contextmanager
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package_release
import package_headers
import prepare_release_notes


@contextmanager
def working_directory(path):
    previous = Path.cwd()
    os.chdir(path)
    try:
        yield
    finally:
        os.chdir(previous)


class PublicHeaderPackageTests(unittest.TestCase):
    def setUp(self):
        environment = patch.dict(os.environ)
        environment.start()
        self.addCleanup(environment.stop)
        os.environ.pop("SOURCE_DATE_EPOCH", None)
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.source = self.root / "source"
        self.libs = self.source / "core/libs"
        self.output = self.root / "output"
        self.umbrella = self.libs / "prx/libExample/libExample.hpp"
        self.umbrella.parent.mkdir(parents=True)
        (self.source / "LICENSE").write_text("project license", encoding="utf-8")
        self.umbrella.write_text('#include "Api.hpp"\n#include <Common.hpp>\n', encoding="utf-8")
        self.api = self.umbrella.with_name("Api.hpp")
        self.api.write_text('#include "libExample.hpp"\n#include <vector>\n#if defined(_WIN32)\n#include "Windows.hpp"\n#endif\n', encoding="utf-8")
        self.umbrella.with_name("Windows.hpp").write_text('#include <io.h>\n', encoding="utf-8")
        (self.libs / "Common.hpp").write_text('struct Common {};\n', encoding="utf-8")
        self.umbrella.with_name("Private.hpp").write_text('#include <vendor.h>\n', encoding="utf-8")

    def assert_archive_bytes(self, headers):
        expected = {"include/anyps5/" + path.relative_to(self.libs).as_posix(): path.read_bytes() for path in headers}
        expected["LICENSE"] = (self.source / "LICENSE").read_bytes()
        package_headers.package(self.source, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-headers-v1.zip") as archive:
            self.assertEqual({name: archive.read(name) for name in archive.namelist()}, expected)
            self.assertEqual(len(archive.namelist()), len(expected))
        with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
            self.assertEqual({name: archive.extractfile(name).read() for name in archive.getnames()}, expected)

    def test_source_date_epoch_archives_ignore_source_root_mtime_and_permissions(self):
        nested = self.umbrella.with_name("é" * 60 + ".hpp")
        nested.write_bytes(b"")
        self.api.write_text('#include "' + nested.name + '"\n', encoding="utf-8")
        other = self.root / "different-source-root"
        shutil.copytree(self.source, other)
        expected = {"include/anyps5/prx/libExample/libExample.hpp": self.umbrella.read_bytes(),
                    "include/anyps5/prx/libExample/Api.hpp": self.api.read_bytes(),
                    "include/anyps5/prx/libExample/" + nested.name: b"",
                    "include/anyps5/Common.hpp": (self.libs / "Common.hpp").read_bytes(),
                    "LICENSE": b"project license"}
        snapshots = []
        for index, source in enumerate((self.source, other)):
            files = [path for path in source.rglob("*") if path.is_file()]
            for path in files:
                os.utime(path, (1_500_000_000 + index * 100_000, 1_500_000_000 + index * 100_000))
                path.chmod(0o640 if index else 0o600)
            before = {path: (path.read_bytes(), stat.S_IMODE(path.stat().st_mode), path.stat().st_mtime_ns) for path in files}
            output = self.root / ("output-" + str(index))
            with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "1700000001"}):
                package_headers.package(source, output, "v1")
            self.assertEqual({path: (path.read_bytes(), stat.S_IMODE(path.stat().st_mode), path.stat().st_mtime_ns) for path in files}, before)
            archives = {path.name: path.read_bytes() for path in output.iterdir()}
            snapshots.append({name: hashlib.sha256(data).hexdigest() for name, data in archives.items()})
            with zipfile.ZipFile(output / "prx-headers-v1.zip") as archive:
                self.assertEqual({info.filename: archive.read(info) for info in archive.infolist()}, expected)
                self.assertEqual(archive.comment, b"")
                for info in archive.infolist():
                    self.assertEqual(info.date_time, (2023, 11, 14, 22, 13, 20))
                    self.assertEqual(info.create_system, 3)
                    self.assertEqual(info.external_attr >> 16, stat.S_IFREG | 0o644)
                    self.assertEqual(info.extra, b"")
                    self.assertEqual(info.comment, b"")
                    self.assertEqual(info.compress_type, zipfile.ZIP_DEFLATED)
            raw = archives["prx-headers-v1.tar.gz"]
            self.assertEqual(raw[:4], b"\x1f\x8b\x08\x00")
            self.assertEqual(struct.unpack("<I", raw[4:8])[0], 1_700_000_001)
            self.assertEqual(raw[8:10], b"\x02\xff")
            with tarfile.open(fileobj=io.BytesIO(gzip.decompress(raw)), mode="r:") as archive:
                self.assertEqual({info.name: archive.extractfile(info).read() for info in archive.getmembers()}, expected)
                for info in archive.getmembers():
                    self.assertTrue(info.isfile())
                    self.assertEqual((info.uid, info.gid, info.uname, info.gname), (0, 0, "", ""))
                    self.assertEqual(info.mtime, 1_700_000_001)
                    self.assertEqual(info.mode, 0o644)
                    self.assertLessEqual(set(info.pax_headers), {"path"})
        self.assertEqual(snapshots[0], snapshots[1])

    def test_source_date_epoch_boundaries_are_exact_except_zip_precision_and_minimum(self):
        for epoch, zip_date in ((0, (1980, 1, 1, 0, 0, 0)), (1, (1980, 1, 1, 0, 0, 0)),
                                (315532799, (1980, 1, 1, 0, 0, 0)), (315532800, (1980, 1, 1, 0, 0, 0)),
                                (1700000001, (2023, 11, 14, 22, 13, 20)), (4294967295, (2106, 2, 7, 6, 28, 14))):
            with self.subTest(epoch=epoch), patch.dict(os.environ, {"SOURCE_DATE_EPOCH": str(epoch)}):
                package_headers.package(self.source, self.output, "v1")
                with zipfile.ZipFile(self.output / "prx-headers-v1.zip") as archive:
                    self.assertTrue(all(info.date_time == zip_date for info in archive.infolist()))
                raw = (self.output / "prx-headers-v1.tar.gz").read_bytes()
                self.assertEqual(struct.unpack("<I", raw[4:8])[0], epoch)
                with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
                    self.assertTrue(all(info.mtime == epoch for info in archive.getmembers()))

    def test_invalid_source_date_epoch_preserves_existing_or_absent_output(self):
        invalid = ("", "-1", "+1", " 1", "1 ", "1\n", "1.0", "1e3", "0x10", "١", "4294967296", "9" * 5000)
        for existing in (False, True):
            for index, epoch in enumerate(invalid):
                with self.subTest(existing=existing, epoch=epoch[:20]):
                    output = self.root / ("invalid-" + str(existing) + "-" + str(index))
                    before = {}
                    if existing:
                        output.mkdir()
                        for name in ("prx-headers-v1.zip", "prx-headers-v1.tar.gz", "unrelated.asset"):
                            path = output / name
                            path.write_bytes(("previous " + name).encode())
                            before[name] = (path.read_bytes(), path.stat().st_mtime_ns, stat.S_IMODE(path.stat().st_mode))
                    with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": epoch}), self.assertRaisesRegex(ValueError, "SOURCE_DATE_EPOCH"):
                        package_headers.package(self.source, output, "v1")
                    if existing:
                        self.assertEqual({path.name: (path.read_bytes(), path.stat().st_mtime_ns, stat.S_IMODE(path.stat().st_mode)) for path in output.iterdir()}, before)
                    else:
                        self.assertFalse(output.exists())

    def test_source_date_epoch_leading_zeroes_remain_decimal(self):
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "0" * 5000 + "1700000001"}):
            package_headers.package(self.source, self.output, "v1")
        with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
            self.assertTrue(all(info.mtime == 1700000001 for info in archive.getmembers()))

    def test_unset_source_date_epoch_keeps_source_metadata(self):
        for path in (self.umbrella, self.source / "LICENSE"):
            os.utime(path, (1_600_000_000, 1_600_000_000))
            path.chmod(0o640)
        package_headers.package(self.source, self.output, "v1")
        with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
            info = archive.getmember("LICENSE")
            self.assertEqual(info.mtime, 1_600_000_000)
            self.assertEqual(info.mode, stat.S_IMODE((self.source / "LICENSE").stat().st_mode))
        with zipfile.ZipFile(self.output / "prx-headers-v1.zip") as archive:
            self.assertEqual(archive.getinfo("LICENSE").date_time, time.localtime(1_600_000_000)[:6])

    @unittest.skipUnless(hasattr(time, "tzset"), "requires changing the process timezone")
    def test_source_date_epoch_archives_are_independent_of_timezone(self):
        archives = []
        try:
            for zone in ("UTC0", "EST5EDT"):
                with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "1700000001", "TZ": zone}):
                    time.tzset()
                    package_headers.package(self.source, self.output, "v1")
                    archives.append({path.name: path.read_bytes() for path in self.output.iterdir()})
        finally:
            time.tzset()
        self.assertEqual(archives[0], archives[1])

    def test_source_date_epoch_keeps_internal_symlink_dependencies_and_empty_headers(self):
        target = self.umbrella.with_name("Target.hpp")
        target.write_bytes(b"")
        link = self.umbrella.with_name("Alias.hpp")
        try:
            link.symlink_to(target.name)
        except OSError as error:
            self.skipTest(str(error))
        self.api.write_text('#include "Alias.hpp"\n', encoding="utf-8")
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "0"}):
            self.assert_archive_bytes((self.umbrella, self.api, link, self.libs / "Common.hpp"))
        self.assertTrue(link.is_symlink())

    def test_symlink_aliases_preserve_relative_includes_in_both_archive_modes(self):
        directory = self.umbrella.parent
        target = directory / "Target.hpp"
        target.write_text('#include "Nested.hpp"\n', encoding="utf-8")
        (directory / "Nested.hpp").write_text('struct Nested {};\n', encoding="utf-8")
        aliases = [directory / "Alias.hpp", directory / "Other.hpp"]
        try:
            for alias in aliases:
                alias.symlink_to(target.name)
        except OSError as error:
            self.skipTest(str(error))
        self.api.write_text('#include "Alias.hpp"\n#include "Other.hpp"\n', encoding="utf-8")
        for epoch in (None, "0"):
            with self.subTest(epoch=epoch), patch.dict(os.environ, {}, clear=False):
                if epoch is None:
                    os.environ.pop("SOURCE_DATE_EPOCH", None)
                else:
                    os.environ["SOURCE_DATE_EPOCH"] = epoch
                self.assert_archive_bytes((self.umbrella, self.api, *aliases, directory / "Nested.hpp", self.libs / "Common.hpp"))
                with zipfile.ZipFile(self.output / "prx-headers-v1.zip") as archive:
                    for alias in aliases:
                        info = archive.getinfo("include/anyps5/" + alias.relative_to(self.libs).as_posix())
                        self.assertTrue(stat.S_ISREG(info.external_attr >> 16))
                with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
                    for alias in aliases:
                        info = archive.getmember("include/anyps5/" + alias.relative_to(self.libs).as_posix())
                        self.assertTrue(info.isfile())


    def test_same_target_search_paths_use_relative_alias(self):
        alias = self.umbrella.with_name("Alias.hpp")
        (self.libs / "Alias.hpp").write_text("struct Alias {};\n", encoding="utf-8")
        try:
            alias.symlink_to(self.libs / "Alias.hpp")
        except OSError as error:
            self.skipTest(str(error))
        self.api.write_text('#include "Alias.hpp"\n', encoding="utf-8")
        self.assert_archive_bytes((self.umbrella, self.api, alias, self.libs / "Common.hpp"))

    def test_parent_after_symlink_directory_cannot_change_source(self):
        directory = self.umbrella.parent
        target = self.libs / "other" / "nested"
        target.mkdir(parents=True)
        (target.parent / "Dependency.hpp").write_text("struct Other {};\n", encoding="utf-8")
        (directory / "Dependency.hpp").write_text("struct Local {};\n", encoding="utf-8")
        try:
            (directory / "Link").symlink_to(target, target_is_directory=True)
        except OSError as error:
            self.skipTest(str(error))
        spelled = directory / "Link" / ".." / "Dependency.hpp"
        if os.path.realpath(spelled) == os.path.realpath(os.path.abspath(spelled)):
            self.skipTest("host resolves the symlink-parent path without changing its target")
        self.api.write_text('#include "Link/../Dependency.hpp"\n', encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "changes when normalized"):
            package_headers.package(self.source, self.output, "v1")

    def test_source_date_epoch_rejects_empty_header_set_and_missing_license(self):
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "0"}):
            for empty_license in (False, True):
                with self.subTest(empty_license=empty_license):
                    license_file = self.source / "LICENSE"
                    license_file.write_bytes(b"") if empty_license else license_file.unlink()
                    with self.assertRaisesRegex(RuntimeError, "Missing project license"):
                        package_headers.package(self.source, self.output, "v1")
                    self.assertFalse(self.output.exists())
            license_file.write_bytes(b"license")
            shutil.rmtree(self.libs / "prx/libExample")
            with self.assertRaisesRegex(RuntimeError, "No public library headers"):
                package_headers.package(self.source, self.output, "v1")
            self.assertFalse(self.output.exists())

    def test_invalid_source_date_epoch_cli_reports_error_without_staging(self):
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "4294967296"}), patch.object(package_release, "ROOT", self.source), \
                contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as caught:
            package_release.main(["--platform", "headers", "--version", "v1", "--output", str(self.output)])
        self.assertEqual(caught.exception.code, 2)
        self.assertIn("SOURCE_DATE_EPOCH", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())
        self.assertFalse(self.output.exists())

    def test_source_date_epoch_retains_destination_checks_and_transactional_restore(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        self.output.mkdir()
        (self.output / names[1]).mkdir()
        (self.output / names[0]).write_bytes(b"previous zip")
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "0"}), self.assertRaisesRegex(RuntimeError, "not a file"):
            package_headers.package(self.source, self.output, "v1")
        self.assertEqual((self.output / names[0]).read_bytes(), b"previous zip")
        self.assertEqual({path.name for path in self.output.iterdir()}, set(names))
        (self.output / names[1]).rmdir()
        (self.output / names[1]).write_bytes(b"previous tar")
        before = {path.name: path.read_bytes() for path in self.output.iterdir()}
        real_replace = Path.replace

        def replace(source, target):
            if source.name == names[1] and source.parent.name.startswith(".headers-"):
                raise OSError("second promotion failed")
            return real_replace(source, target)

        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "0"}), patch.object(Path, "replace", replace), self.assertRaisesRegex(OSError, "second promotion failed"):
            package_headers.package(self.source, self.output, "v1")
        self.assertEqual({path.name: path.read_bytes() for path in self.output.iterdir()}, before)

    def test_recursive_headers_keep_paths_and_bytes_without_private_files(self):
        self.assert_archive_bytes((self.umbrella, self.api, self.umbrella.with_name("Windows.hpp"), self.libs / "Common.hpp"))

    def test_bom_prefixed_umbrella_and_nested_header_keep_dependencies_and_original_bytes(self):
        nested = self.umbrella.with_name("Nested.hpp")
        nested_dep = self.umbrella.with_name("NestedDep.hpp")
        nested.write_text('#include "NestedDep.hpp"\n', encoding="utf-8")
        nested_dep.write_text('struct NestedDep {};\n', encoding="utf-8")
        self.api.write_text('#include "Nested.hpp"\n', encoding="utf-8")
        for header in (self.umbrella, nested):
            with self.subTest(bom_header=header.name):
                original = header.read_bytes()
                header.write_bytes(b"\xef\xbb\xbf" + original)
                try:
                    self.assert_archive_bytes((self.umbrella, self.api, nested, nested_dep, self.libs / "Common.hpp"))
                finally:
                    header.write_bytes(original)

    def test_forbidden_or_missing_dependencies_preserve_existing_archives(self):
        self.output.mkdir()
        previous = self.output / "prx-headers-v1.zip"
        previous.write_bytes(b"previous")
        for directive in ('#include "Missing.hpp"', '#include <vendor.h>', '#include "../../../3rdparty/vendor.hpp"', '#include MACRO_HEADER'):
            with self.subTest(directive=directive):
                self.api.write_text(directive + "\n", encoding="utf-8")
                with self.assertRaises(RuntimeError):
                    package_headers.package(self.source, self.output, "v1")
                self.assertEqual(list(self.output.iterdir()), [previous])
                self.assertEqual(previous.read_bytes(), b"previous")

    def test_bom_prefixed_rejected_directives_preserve_existing_archives(self):
        self.output.mkdir()
        previous = {name: self.output / name for name in ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")}
        for path in previous.values():
            path.write_bytes(b"previous " + path.name.encode("ascii"))
        for directive in ('#include "Missing.hpp"', '#include <vendor.h>', '#include "../../../3rdparty/vendor.hpp"', '#include MACRO_HEADER', '#include_next <vendor.h>'):
            with self.subTest(directive=directive):
                self.api.write_bytes(b"\xef\xbb\xbf" + (directive + "\n").encode("utf-8"))
                with self.assertRaises(RuntimeError):
                    package_headers.package(self.source, self.output, "v1")
                self.assertEqual({path.name: path.read_bytes() for path in self.output.iterdir()}, {name: b"previous " + name.encode("ascii") for name in previous})

    def test_ambiguous_quoted_include_is_rejected(self):
        (self.libs / "Api.hpp").write_text("", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Ambiguous"):
            package_headers.package(self.source, self.output, "v1")
        self.assertFalse(self.output.exists())

    def test_missing_umbrella_is_rejected(self):
        self.umbrella.unlink()
        with self.assertRaisesRegex(RuntimeError, "Missing public header"):
            package_headers.package(self.source, self.output, "v1")
        self.assertFalse(self.output.exists())

    def test_comments_and_raw_strings_do_not_add_dependencies(self):
        self.api.write_text('/*\n#include "Missing.hpp"\n*/\nconst char* text = R"test(\n#include "AlsoMissing.hpp"\n)test";\n', encoding="utf-8")
        self.assertEqual(len(package_headers.public_headers(self.source)), 3)

    def test_include_next_is_rejected(self):
        self.api.write_text('#include_next <vendor.h>\n', encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Unsupported include_next"):
            package_headers.package(self.source, self.output, "v1")
        self.assertFalse(self.output.exists())

    def test_external_symlink_is_rejected(self):
        external = self.root / "external.hpp"
        external.write_text("", encoding="utf-8")
        link = self.umbrella.with_name("Linked.hpp")
        try:
            link.symlink_to(external)
        except OSError as error:
            self.skipTest(str(error))
        self.api.write_text('#include "Linked.hpp"\n', encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "outside core/libs"):
            package_headers.package(self.source, self.output, "v1")

    def test_header_symlink_loop_is_rejected_without_traceback(self):
        loop = self.umbrella.with_name("Loop.hpp")
        try:
            loop.symlink_to("Loop.hpp")
        except OSError as error:
            self.skipTest(str(error))
        self.api.write_text('#include "Loop.hpp"\n', encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Symbolic link loop"):
            package_headers.public_headers(self.source)
        self.assertTrue(loop.is_symlink())

    def test_header_command_needs_no_build_directory(self):
        with patch.object(package_release, "ROOT", self.source):
            self.assertEqual(package_release.main(["--platform", "headers", "--version", "v1", "--output", str(self.output)]), 0)
        self.assertTrue((self.output / "prx-headers-v1.zip").is_file())

    def test_digraph_include_directives_packaged_with_byte_parity(self):
        digraph_nested = self.umbrella.with_name("DigraphNested.hpp")
        digraph_nested.write_text('\t%: \tinclude <Common.hpp>\n%:include <vector>\n', encoding="utf-8")
        self.api.write_text('  %:   include "DigraphNested.hpp"\n%:include <Common.hpp>\n#include "Windows.hpp"\n', encoding="utf-8")
        expected = {"include/anyps5/" + path.relative_to(self.libs).as_posix(): path.read_bytes() for path in (self.umbrella, self.api, digraph_nested, self.umbrella.with_name("Windows.hpp"), self.libs / "Common.hpp")}
        expected["LICENSE"] = (self.source / "LICENSE").read_bytes()
        package_headers.package(self.source, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-headers-v1.zip") as archive:
            self.assertEqual({name: archive.read(name) for name in archive.namelist()}, expected)
            self.assertEqual(len(archive.namelist()), len(expected))
        with tarfile.open(self.output / "prx-headers-v1.tar.gz") as archive:
            self.assertEqual({name: archive.extractfile(name).read() for name in archive.getnames()}, expected)

    def test_digraph_forbidden_or_missing_dependencies_preserve_existing_archives(self):
        self.output.mkdir()
        previous = self.output / "prx-headers-v1.zip"
        previous.write_bytes(b"previous")
        for directive in ('%:include "Missing.hpp"', '%: include <vendor.h>', '  %:  include "../../../3rdparty/vendor.hpp"', '%:include MACRO_HEADER', '%:include "invalid:name"', '%:include "c:\\invalid.hpp"'):
            with self.subTest(directive=directive):
                self.api.write_text(directive + "\n", encoding="utf-8")
                with self.assertRaises(RuntimeError):
                    package_headers.package(self.source, self.output, "v1")
                self.assertEqual(list(self.output.iterdir()), [previous])
                self.assertEqual(previous.read_bytes(), b"previous")

    def test_digraph_in_comments_and_strings_do_not_add_dependencies(self):
        self.api.write_text('// %:include "Missing.hpp"\n/*\n%:include "Missing.hpp"\n*/\nconst char* text = R"test(\n%:include "AlsoMissing.hpp"\n)test";\nconst char* str = "%:include <Missing.hpp>";\n', encoding="utf-8")
        self.assertEqual(len(package_headers.public_headers(self.source)), 3)

    def test_digraph_include_next_is_rejected(self):
        self.api.write_text('%:include_next <vendor.h>\n', encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Unsupported include_next"):
            package_headers.package(self.source, self.output, "v1")
        self.assertFalse(self.output.exists())

    def test_archive_promotion_failure_restores_the_pair(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        original_replace = Path.replace

        def replace(source, target):
            if source.name == names[1] and source.parent.name.startswith(".headers-"):
                raise OSError("second promotion failed")
            return original_replace(source, target)

        for existing in (False, True):
            with self.subTest(existing=existing), tempfile.TemporaryDirectory() as directory:
                output = Path(directory) / "output"
                output.mkdir()
                previous = {}
                if existing:
                    for name in names:
                        data = ("previous " + name).encode()
                        (output / name).write_bytes(data)
                        previous[name] = data
                with patch.object(Path, "replace", replace), self.assertRaisesRegex(OSError, "second promotion failed"):
                    package_headers.package(self.source, output, "v1")
                for name in names:
                    path = output / name
                    if existing:
                        self.assertEqual(path.read_bytes(), previous[name])
                    else:
                        self.assertFalse(path.exists())
                self.assertEqual({path.name for path in output.iterdir()}, set(names) if existing else set())

    def test_archive_interrupted_renames_restore_output_and_allow_retry(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        real_replace = Path.replace
        for existing in (False, True):
            for operation in (("backup", "promotion") if existing else ("promotion",)):
                for failing in names:
                    for after_rename in (False, True):
                        for kind in (OSError, KeyboardInterrupt):
                            with self.subTest(existing=existing, operation=operation, failing=failing,
                                              after_rename=after_rename, exception=kind.__name__), tempfile.TemporaryDirectory() as directory:
                                output = Path(directory) / "output"
                                output.mkdir()
                                sentinel = output / "unrelated.asset"
                                sentinel.write_bytes(b"keep unrelated asset")
                                if existing:
                                    for index, name in enumerate(names):
                                        target = output / name
                                        target.write_bytes(("previous " + name).encode())
                                        os.utime(target, ns=(1_600_000_000_000_000_000 + index,
                                                            1_600_000_000_000_000_000 + index))

                                def snapshot(path):
                                    return path.read_bytes(), stat.S_IMODE(path.stat().st_mode), path.stat().st_mtime_ns

                                before = {file.name: snapshot(file) for file in output.iterdir()}
                                source_before = {file: snapshot(file) for file in self.source.rglob("*") if file.is_file()}
                                failure = kind("archive rename interrupted")

                                def replace(source, target):
                                    target = Path(target)
                                    backup = source == output / failing and target.parent.name == "previous"
                                    promotion = target == output / failing and source.parent.name.startswith(".headers-")
                                    if backup if operation == "backup" else promotion:
                                        if after_rename:
                                            real_replace(source, target)
                                        raise failure
                                    return real_replace(source, target)

                                with patch.object(Path, "replace", replace), self.assertRaises(kind) as caught:
                                    package_headers.package(self.source, output, "v1")
                                self.assertIs(caught.exception, failure)
                                self.assertEqual({file.name: snapshot(file) for file in output.iterdir()}, before)
                                self.assertEqual({file: snapshot(file) for file in source_before}, source_before)
                                with contextlib.redirect_stdout(io.StringIO()):
                                    package_headers.package(self.source, output, "v1")
                                self.assertEqual({file.name for file in output.iterdir()}, {sentinel.name, *names})
                                self.assertEqual(snapshot(sentinel), before[sentinel.name])
                                with zipfile.ZipFile(output / names[0]) as archive:
                                    self.assertEqual(archive.read("LICENSE"), (self.source / "LICENSE").read_bytes())
                                with tarfile.open(output / names[1]) as archive:
                                    self.assertEqual(archive.extractfile("LICENSE").read(), (self.source / "LICENSE").read_bytes())

    def test_interrupted_promotion_with_failed_restore_keeps_recovery_files(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        real_replace = Path.replace
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "output"
            output.mkdir()
            previous = {name: ("previous " + name).encode() for name in names}
            for name, data in previous.items():
                (output / name).write_bytes(data)
            (output / "unrelated.asset").write_bytes(b"keep")

            def replace(source, target):
                target = Path(target)
                if target == output / names[1] and source.parent.name.startswith(".headers-"):
                    raise KeyboardInterrupt("second archive promotion interrupted")
                if target == output / names[1] and source.parent.name == "previous":
                    raise PermissionError("archive restore blocked")
                return real_replace(source, target)

            with patch.object(Path, "replace", replace), self.assertRaisesRegex(RuntimeError, "second archive promotion interrupted.*unrestored backups") as caught:
                package_headers.package(self.source, output, "v1")
            self.assertIsInstance(caught.exception.__cause__, PermissionError)
            self.assertEqual((output / names[0]).read_bytes(), previous[names[0]])
            self.assertEqual((output / "unrelated.asset").read_bytes(), b"keep")
            recovery = list(output.glob(".headers-*/previous"))
            self.assertEqual(len(recovery), 1)
            self.assertEqual((recovery[0] / names[1]).read_bytes(), previous[names[1]])
            self.assertIn(str(recovery[0]), str(caught.exception))
            self.assertIn(names[1], str(caught.exception))

    def test_archive_restore_failure_preserves_unrestored_backup(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        original_replace = Path.replace

        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "output"
            output.mkdir()
            previous = {}
            for name in names:
                data = ("previous " + name).encode()
                (output / name).write_bytes(data)
                previous[name] = data

            def replace(source, target):
                if (
                    source.name == names[1]
                    and source.parent.name.startswith(".headers-")
                    and source.parent.name != "previous"
                ):
                    raise OSError("second promotion failed")
                if source.name == names[1] and source.parent.name == "previous":
                    raise PermissionError("tar restore failed")
                return original_replace(source, target)

            with patch.object(Path, "replace", replace), self.assertRaisesRegex(
                RuntimeError, "second promotion failed.*unrestored backups .* retained"
            ) as raised:
                package_headers.package(self.source, output, "v1")

            self.assertIsInstance(raised.exception.__cause__, PermissionError)
            self.assertRegex(str(raised.exception.__cause__), "tar restore failed")
            self.assertIn(names[1], str(raised.exception))
            self.assertEqual((output / names[0]).read_bytes(), previous[names[0]])
            self.assertFalse((output / names[1]).exists())
            recovery = [path for path in output.glob(".headers-*/previous") if path.is_dir()]
            self.assertEqual(len(recovery), 1)
            self.assertEqual((recovery[0] / names[1]).read_bytes(), previous[names[1]])
            self.assertIn(str(recovery[0]), str(raised.exception))

    def test_archive_removal_failure_reports_leftover_and_retains_staging(self):
        names = ("prx-headers-v1.zip", "prx-headers-v1.tar.gz")
        original_replace = Path.replace
        original_unlink = Path.unlink

        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "output"
            output.mkdir()

            def replace(source, target):
                if source.name == names[1] and source.parent.name.startswith(".headers-"):
                    raise OSError("second promotion failed")
                return original_replace(source, target)

            def unlink(path, missing_ok=False):
                if path == output / names[0]:
                    raise PermissionError("promoted zip is locked")
                return original_unlink(path, missing_ok=missing_ok)

            with patch.object(Path, "replace", replace), patch.object(Path, "unlink", unlink), self.assertRaisesRegex(
                RuntimeError, "second promotion failed.*promoted archives could not be removed.*remaining staged archives retained"
            ) as raised:
                package_headers.package(self.source, output, "v1")

            self.assertIsInstance(raised.exception.__cause__, PermissionError)
            self.assertIn(str(output / names[0]), str(raised.exception))
            self.assertTrue((output / names[0]).is_file())
            self.assertFalse((output / names[1]).exists())
            staging = [path for path in output.glob(".headers-*") if path.is_dir()]
            self.assertEqual(len(staging), 1)
            self.assertTrue((staging[0] / names[1]).is_file())
            self.assertIn(str(staging[0]), str(raised.exception))


class FontconfigLicenseInstallTests(unittest.TestCase):
    def test_cmake_installs_both_notices_with_original_bytes(self):
        cmake = shutil.which("cmake")
        ninja = shutil.which("ninja")
        compiler = shutil.which("g++") or shutil.which("clang++") or shutil.which("c++")
        if not cmake or not ninja or not compiler:
            self.skipTest("CMake, Ninja and a C++ compiler are required")
        ninja, compiler = Path(ninja).as_posix(), Path(compiler).as_posix()
        root = Path(__file__).resolve().parents[2]
        library = root / "core/libs/prx/libfontconfig"
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "source"
            build = Path(temporary) / "build"
            install = Path(temporary) / "install"
            copying = source / "3rdparty/fontconfig/COPYING"
            copying.parent.mkdir(parents=True)
            copying.write_bytes("Fontconfig notice ©\r\n".encode("utf-8"))
            harness = '\n'.join([
                "cmake_minimum_required(VERSION 3.22.1)",
                "project(FontconfigNotices LANGUAGES CXX)",
                "set(BUILD_TESTING OFF)",
                "function(configure_windows_unwind target)",
                "endfunction()",
                f'add_subdirectory("{library.as_posix()}" fontconfig)',
            ])
            (source / "CMakeLists.txt").write_text(harness, encoding="utf-8")
            configured = subprocess.run([cmake, "-S", str(source), "-B", str(build), "-G", "Ninja",
                                         f"-DCMAKE_CXX_COMPILER={compiler}"], capture_output=True, text=True)
            self.assertEqual(configured.returncode, 0, configured.stdout + configured.stderr)
            installed = subprocess.run([cmake, "--install", str(build), "--prefix", str(install)], capture_output=True, text=True)
            self.assertEqual(installed.returncode, 0, installed.stdout + installed.stderr)
            self.assertEqual((install / "licenses/fontconfig/COPYING").read_bytes(), copying.read_bytes())
            self.assertEqual((install / "licenses/fontconfig/Unicode-LICENSE.txt").read_bytes(),
                             (library / "Unicode-LICENSE.txt").read_bytes())


class ReleasePackageTests(unittest.TestCase):
    def setUp(self):
        environment = patch.dict(os.environ)
        environment.start()
        self.addCleanup(environment.stop)
        os.environ.pop("SOURCE_DATE_EPOCH", None)
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.source = self.root / "source"
        self.build = self.root / "build"
        self.output = self.root / "output"
        (self.source / "core/libs/prx/libc").mkdir(parents=True)
        (self.source / "core/libs/prx/libc/Export.cpp").write_text("", encoding="utf-8")
        (self.source / "LICENSE").write_bytes(b"project license")
        libraries = self.build / "core/libs/libs"
        libraries.mkdir(parents=True)
        self.library = libraries / "libc.prx"
        self.library.write_bytes(b"library bytes")
        self.allocator = libraries / "libmimalloc.so"
        self.allocator.write_bytes(b"allocator bytes")
        self.allocator_license = self.source / "3rdparty/mimalloc/LICENSE"
        self.allocator_license.parent.mkdir(parents=True)
        self.allocator_license.write_bytes(b"allocator license")
        self.compression_license = self.source / "3rdparty/zstd/LICENSE"
        self.compression_license.parent.mkdir(parents=True)
        self.compression_license.write_bytes(b"compression license")
        self.tracy_license = self.source / "3rdparty/tracy/LICENSE"
        self.tracy_license.parent.mkdir(parents=True)
        self.tracy_license.write_bytes(b"Tracy notice")
        self.winpthreads_notice = self.source / "core/libs/Winpthreads-COPYING.txt"
        self.winpthreads_notice.write_bytes(b"winpthreads notice\n")
        (libraries / "unpatched").mkdir()
        self.unpatched = libraries / "unpatched/libc.prx"
        self.unpatched.write_bytes(b"original exports")
        (libraries / "implib").mkdir()
        self.implib = libraries / "implib/libc.dll.a"
        self.implib.write_bytes(b"import archive")
        self.manifest = self.build / "core/libs/release-implibs.txt"
        self.manifest.write_text("libc=" + self.implib.as_posix() + "\n", encoding="utf-8")
        binary = self.build / "core/relinker/relinker"
        binary.parent.mkdir(parents=True)
        binary.write_bytes(b"relinker bytes")
        self.freetype_notices = {
            "LICENSE.TXT": ("freetype-licenses.txt", b"FreeType license options"),
            "docs/FTL.TXT": ("freetype-ftl.txt", b"FreeType project license"),
            "src/bdf/README": ("freetype-bdf.txt", b"FreeType BDF notice"),
            "src/pcf/README": ("freetype-pcf.txt", b"FreeType PCF notice"),
        }
        for source, (_, content) in self.freetype_notices.items():
            file = self.source / "3rdparty/freetype" / source
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(content)
        self.ffmpeg_notices = self.root / "FFmpeg override" / "share/ffmpeg"
        self.ffmpeg_notices.mkdir(parents=True)
        (self.ffmpeg_notices / "copyright").write_bytes(b"FFmpeg copyright\n")
        (self.ffmpeg_notices / "SOURCE.txt").write_bytes(b"FFmpeg corresponding source\n")
        (self.build / "release-ffmpeg-notices.txt").write_text(self.ffmpeg_notices.as_posix() + "\n", encoding="utf-8")
        self.addCleanup(patch.stopall)
        patch.object(package_release, "ROOT", self.source, create=True).start()

    def test_unpatched_archives_preserve_originals_and_exclude_stale_files(self):
        (self.unpatched.parent / "libRemoved.prx").write_bytes(b"obsolete")
        before = {path: (path.read_bytes(), path.stat().st_mtime_ns) for path in (self.library, self.unpatched, self.implib)}
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-unpatched-v1.zip") as archive:
            self.assertEqual(archive.namelist(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])
            self.assertEqual(archive.read("libs/libc.prx"), b"original exports")
        with tarfile.open(self.output / "prx-linux-unpatched-v1.tar.gz") as archive:
            self.assertEqual(archive.getnames(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])
            self.assertEqual(archive.extractfile("libs/libc.prx").read(), b"original exports")
        for path, (content, timestamp) in before.items():
            self.assertEqual(path.read_bytes(), content)
            self.assertEqual(path.stat().st_mtime_ns, timestamp)

    def test_unpatched_archives_carry_the_compute_compile_helper(self):
        (self.source / "core/libs/prx/libSceAgcDriver").mkdir()
        (self.library.parent / "libSceAgcDriver.prx").write_bytes(b"patched driver")
        (self.unpatched.parent / "libSceAgcDriver.prx").write_bytes(b"unpatched driver")
        for source in ("3rdparty/glslang/LICENSE.txt", "3rdparty/libjpeg-turbo/LICENSE.md", "3rdparty/libjpeg-turbo/README.ijg"):
            (self.source / source).parent.mkdir(parents=True, exist_ok=True)
            (self.source / source).write_bytes(b"notice")
        helper = self.unpatched.parent / "agc_compute_pipeline_replay"
        with self.assertRaisesRegex(RuntimeError, "Missing or empty release file: .*agc_compute_pipeline_replay"):
            package_release.package("linux", self.build, self.output, "v1")
        helper.write_bytes(b"helper bytes")
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-unpatched-v1.zip") as archive:
            self.assertEqual(archive.read("libs/agc_compute_pipeline_replay"), b"helper bytes")
        with tarfile.open(self.output / "prx-linux-unpatched-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/agc_compute_pipeline_replay").read(), b"helper bytes")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertNotIn("libs/agc_compute_pipeline_replay", archive.namelist())

    def test_invalid_windows_import_inputs_preserve_existing_output(self):
        runtime = self.root / "runtime"
        runtime.mkdir()
        for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
            (runtime / name).write_bytes(b"runtime")
        for name in ("mimalloc.dll", "mimalloc-redirect.dll"):
            (self.library.parent / name).write_bytes(b"allocator")
        (self.build / "core/relinker/relinker.exe").write_bytes(b"executable")
        self.output.mkdir()
        previous = self.output / "prx-windows-v1.zip"
        previous.write_bytes(b"existing archive")
        valid = self.manifest.read_text(encoding="utf-8")
        for manifest in ("", valid + valid, valid + "\n" + valid,
                         "libc=" + (self.root / "outside.a").as_posix() + "\n", "invalid"):
            with self.subTest(manifest=manifest), patch.object(package_release, "windows_runtime", return_value=runtime):
                self.manifest.write_text(manifest, encoding="utf-8")
                with self.assertRaisesRegex(RuntimeError, "[Ii]mport library"):
                    package_release.package("windows", self.build, self.output, "v1")
                self.assertEqual(list(self.output.iterdir()), [previous])
                self.assertEqual(previous.read_bytes(), b"existing archive")
        self.manifest.write_text(valid, encoding="utf-8")
        self.implib.unlink()
        with patch.object(package_release, "windows_runtime", return_value=runtime), self.assertRaisesRegex(RuntimeError, "Missing or empty release file"):
            package_release.package("windows", self.build, self.output, "v1")
        self.assertEqual(previous.read_bytes(), b"existing archive")

    def test_missing_unpatched_input_preserves_existing_outputs(self):
        for content in (None, b""):
            with self.subTest(content=content):
                if content is None:
                    self.unpatched.unlink()
                else:
                    self.unpatched.write_bytes(content)
                self.output.mkdir(exist_ok=True)
                previous = self.output / "prx-linux-v1.zip"
                previous.write_bytes(b"previous release")
                with self.assertRaisesRegex(RuntimeError, "Missing or empty release file"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertEqual(list(self.output.iterdir()), [previous])
                self.assertEqual(previous.read_bytes(), b"previous release")

    def test_linux_archives_include_mimalloc(self):
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/libmimalloc.so"), b"allocator bytes")
            with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/libmimalloc.so").read(), b"allocator bytes")

    def test_linux_package_without_mimalloc_preserves_existing_outputs(self):
        self.allocator.unlink()
        self.output.mkdir()
        previous = self.output / "prx-linux-v1.zip"
        previous.write_bytes(b"previous release")
        with self.assertRaisesRegex(RuntimeError, "Missing or empty release file: .*libmimalloc\\.so"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertEqual(list(self.output.iterdir()), [previous])
        self.assertEqual(previous.read_bytes(), b"previous release")

    def stage_ffmpeg_library(self):
        (self.source / "core/libs/prx/libSceVdecCore").mkdir()
        (self.library.parent / "libSceVdecCore.prx").write_bytes(b"patched video decoder")
        (self.unpatched.parent / "libSceVdecCore.prx").write_bytes(b"unpatched video decoder")

    def test_ffmpeg_notices_follow_the_configured_prebuilt(self):
        self.stage_ffmpeg_library()
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                for name in ("copyright", "SOURCE.txt"):
                    self.assertEqual(archive.read("libs/licenses/ffmpeg/" + name), (self.ffmpeg_notices / name).read_bytes())
            with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                for name in ("copyright", "SOURCE.txt"):
                    self.assertEqual(archive.extractfile("libs/licenses/ffmpeg/" + name).read(), (self.ffmpeg_notices / name).read_bytes())

    def test_missing_ffmpeg_notice_preserves_existing_output(self):
        self.stage_ffmpeg_library()
        (self.ffmpeg_notices / "SOURCE.txt").unlink()
        self.output.mkdir()
        published = self.output / "prx-linux-v1.zip"
        published.write_bytes(b"previous release")
        with self.assertRaisesRegex(RuntimeError, "Missing or empty release file: .*SOURCE.txt"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertEqual(list(self.output.iterdir()), [published])
        self.assertEqual(published.read_bytes(), b"previous release")

    def test_curl_http2_and_ssl_archives_keep_their_notices(self):
        for module, notices in (
            ("libcurl", (("curl", "COPYING"), ("nghttp2", "COPYING"), ("mbedtls", "LICENSE"))),
            ("libSceHttp2", (("nghttp2", "COPYING"),)),
            ("libSceSsl", (("mbedtls", "LICENSE"),)),
        ):
            with self.subTest(module=module):
                source = self.source / "core/libs/prx" / module
                source.mkdir()
                (self.library.parent / (module + ".prx")).write_bytes(b"patched library")
                (self.unpatched.parent / (module + ".prx")).write_bytes(b"original library")
                expected = {}
                for name, file in notices:
                    notice = self.source / "3rdparty" / name / file
                    notice.parent.mkdir(parents=True, exist_ok=True)
                    content = (name + " copyright notice\n").encode("utf-8")
                    notice.write_bytes(content)
                    expected["libs/licenses/" + name + ".txt"] = content
                package_release.package("linux", self.build, self.output, "v1")
                for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
                    with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                        self.assertEqual({name: archive.read(name) for name in expected}, expected)
                    with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                        self.assertEqual({name: archive.extractfile(name).read() for name in expected}, expected)
            source.rmdir()

    def test_quickjs_license_in_webkit_archives(self):
        (self.source / "core/libs/prx/libSceNKWebKit").mkdir()
        (self.library.parent / "libSceNKWebKit.prx").write_bytes(b"patched WebKit library")
        (self.unpatched.parent / "libSceNKWebKit.prx").write_bytes(b"unpatched WebKit library")
        license_file = self.source / "3rdparty/quickjs/LICENSE"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"QuickJS license\n")
        package_release.package("linux", self.build, self.output, "v1")
        member = "libs/licenses/quickjs.txt"
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertIn(member, archive.namelist())
                self.assertEqual(archive.read(member), license_file.read_bytes())
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertIn(member, archive.getnames())
                self.assertEqual(archive.extractfile(member).read(), license_file.read_bytes())

    def test_jxrlib_license_in_jxr_archives(self):
        (self.source / "core/libs/prx/libSceJxr").mkdir()
        (self.library.parent / "libSceJxr.prx").write_bytes(b"patched JPEG XR library")
        (self.unpatched.parent / "libSceJxr.prx").write_bytes(b"unpatched JPEG XR library")
        license_file = self.source / "3rdparty/jxrlib/LICENSE"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"jxrlib license\n")
        package_release.package("linux", self.build, self.output, "v1")
        member = "libs/licenses/jxrlib.txt"
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertIn(member, archive.namelist())
                self.assertEqual(archive.read(member), license_file.read_bytes())
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertIn(member, archive.getnames())
                self.assertEqual(archive.extractfile(member).read(), license_file.read_bytes())

    def test_webkit_requirements_notices_in_native_archives(self):
        (self.source / "core/libs/prx/libSceNKWebKitRequirements").mkdir()
        for directory in (self.library.parent, self.unpatched.parent):
            (directory / "libSceNKWebKitRequirements.prx").write_bytes(b"WebKit requirements library")
        notices = {
            "sqlite/LICENSE.md": "sqlite.txt",
            "libwpe/COPYING": "libwpe.txt",
            "libjpeg-turbo/LICENSE.md": "libjpeg-turbo/LICENSE.md",
            "libjpeg-turbo/README.ijg": "libjpeg-turbo/README.ijg",
            "libpsl/COPYING": "libpsl/COPYING",
            "libpsl/src/LICENSE.chromium": "libpsl/LICENSE.chromium",
            "libpsl/list/LICENSE": "libpsl/list/LICENSE",
            "libpsl/list/public_suffix_list.dat": "libpsl/list/public_suffix_list.dat",
            "libxml2/Copyright": "libxml2/Copyright",
        }
        expected = {}
        for original, member in notices.items():
            source = self.source / "3rdparty" / original
            source.parent.mkdir(parents=True, exist_ok=True)
            data = (original + "\n").encode("utf-8")
            source.write_bytes(data)
            expected["libs/licenses/" + member] = data
        supplemental = self.source / "core/libs/prx/libSceNKWebKitRequirements/libxml2-NOTICES.txt"
        supplemental.write_bytes(b"Supplemental libxml2 notices\n")
        expected["libs/licenses/libxml2/NOTICES.txt"] = supplemental.read_bytes()
        expected["libs/licenses/libjpeg-turbo/attribution.txt"] = (
            b"This software is based in part on the work of the Independent JPEG Group.\n"
        )
        package_release.package("linux", self.build, self.output, "v1")
        self.assertFalse((self.output / "jpeg-attribution.txt").exists())
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                for name, content in expected.items():
                    self.assertIn(name, archive.namelist())
                    self.assertEqual(archive.read(name), content)
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                for name, content in expected.items():
                    self.assertIn(name, archive.getnames())
                    self.assertEqual(archive.extractfile(name).read(), content)

    def test_mimalloc_license_in_archives(self):
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/licenses/mimalloc.txt"), b"allocator license")
            with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/licenses/mimalloc.txt").read(), b"allocator license")

    def test_zstd_license_in_archives(self):
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/licenses/zstd.txt"), b"compression license")
            with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/licenses/zstd.txt").read(), b"compression license")

    def test_project_license_in_archives(self):
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/LICENSE"), b"project license")
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/LICENSE").read(), b"project license")

    def test_missing_or_empty_project_license_preserves_existing_outputs(self):
        package_release.package("linux", self.build, self.output, "v1")
        previous = {file.name: file.read_bytes() for file in self.output.iterdir()}
        project_license = self.source / "LICENSE"
        for empty in (False, True):
            with self.subTest(empty=empty):
                if empty:
                    project_license.touch()
                else:
                    project_license.unlink()
                with self.assertRaisesRegex(RuntimeError, r"Missing or empty release file: .*source[/\\]LICENSE"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertEqual({file.name: file.read_bytes() for file in self.output.iterdir()}, previous)

    def test_package_without_mimalloc_license_preserves_existing_outputs(self):
        self.allocator_license.unlink()
        self.output.mkdir()
        previous = self.output / "prx-linux-v1.zip"
        previous.write_bytes(b"previous release")
        with self.assertRaisesRegex(RuntimeError, r"Missing or empty release file: .*mimalloc[\\/]LICENSE"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertEqual(list(self.output.iterdir()), [previous])
        self.assertEqual(previous.read_bytes(), b"previous release")

    def test_harfbuzz_release_includes_both_redistribution_notices(self):
        (self.source / "core/libs/prx/libharfbuzz").mkdir()
        (self.unpatched.parent / "libharfbuzz.prx").write_bytes(b"unpatched library")
        (self.library.parent / "libharfbuzz.prx").write_bytes(b"HarfBuzz library bytes")
        notices = {"COPYING": ("harfbuzz.txt", b"HarfBuzz notice"), "src/ms-use/COPYING": ("harfbuzz-ms-use.txt", b"Microsoft USE notice")}
        for source, (_, content) in notices.items():
            path = self.source / "3rdparty/harfbuzz" / source
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            for name, content in notices.values():
                self.assertIn("libs/licenses/" + name, archive.namelist())
                self.assertEqual(archive.read("libs/licenses/" + name), content)
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            for name, content in notices.values():
                self.assertIn("libs/licenses/" + name, archive.getnames())
                self.assertEqual(archive.extractfile("libs/licenses/" + name).read(), content)

    def test_icu_notice_in_patched_and_unpatched_archives(self):
        (self.source / "core/libs/prx/libSceIcu").mkdir()
        (self.library.parent / "libSceIcu.prx").write_bytes(b"patched ICU library")
        (self.unpatched.parent / "libSceIcu.prx").write_bytes(b"unpatched ICU library")
        license_file = self.source / "3rdparty/icu/LICENSE"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"ICU license and third-party notices\n")

        package_release.package("linux", self.build, self.output, "v1")

        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/licenses/icu.txt"), license_file.read_bytes())
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/licenses/icu.txt").read(), license_file.read_bytes())

    def test_ajm_vibration_decoder_license_in_archives(self):
        (self.source / "core/libs/prx/libSceAjm.native").mkdir()
        (self.unpatched.parent / "libSceAjm.native.prx").write_bytes(b"unpatched library")
        (self.build / "core/libs/libs/libSceAjm.native.prx").write_bytes(b"ajm")
        license_file = self.source / "3rdparty/vgmstream/COPYING"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"decoder license")
        atrac9_license = self.source / "3rdparty/LibAtrac9/LICENSE"
        atrac9_license.parent.mkdir(parents=True)
        atrac9_license.write_bytes(b"ATRAC9 license")
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertEqual(archive.read("libs/licenses/vgmstream.txt"), b"decoder license")
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/licenses/vgmstream.txt").read(), b"decoder license")

    def test_atrac9_decoder_license_in_archives(self):
        license_file = self.source / "3rdparty/LibAtrac9/LICENSE"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"ATRAC9 license")
        vgmstream_license = self.source / "3rdparty/vgmstream/COPYING"
        vgmstream_license.parent.mkdir(parents=True)
        vgmstream_license.write_bytes(b"decoder license")
        for module in ("libSceAjm", "libSceAjm.native", "libSceAudiodec", "libSceAudiodec.native"):
            with self.subTest(module=module):
                source = self.source / "core/libs/prx" / module
                source.mkdir()
                (self.unpatched.parent / (module + ".prx")).write_bytes(b"unpatched decoder")
                (self.build / "core/libs/libs" / (module + ".prx")).write_bytes(b"decoder")
                package_release.package("linux", self.build, self.output, "v1")
                for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
                    with zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                        self.assertEqual(archive.read("libs/licenses/libatrac9.txt"), b"ATRAC9 license")
                    with tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                        self.assertEqual(archive.extractfile("libs/licenses/libatrac9.txt").read(), b"ATRAC9 license")
            source.rmdir()

    def test_jemspace_allocator_license_in_archives(self):
        (self.source / "core/libs/prx/libSceJemspace").mkdir()
        (self.unpatched.parent / "libSceJemspace.prx").write_bytes(b"unpatched allocator")
        (self.build / "core/libs/libs/libSceJemspace.prx").write_bytes(b"allocator")
        license_file = self.source / "3rdparty/jemalloc/COPYING"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"allocator license")
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertEqual(archive.read("libs/licenses/jemalloc.txt"), b"allocator license")
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/licenses/jemalloc.txt").read(), b"allocator license")

    def test_glslang_license_in_agc_driver_archives(self):
        (self.source / "core/libs/prx/libSceAgcDriver").mkdir()
        (self.unpatched.parent / "libSceAgcDriver.prx").write_bytes(b"unpatched graphics driver")
        (self.build / "core/libs/libs/libSceAgcDriver.prx").write_bytes(b"graphics driver")
        (self.unpatched.parent / "agc_compute_pipeline_replay").write_bytes(b"compute compile helper")
        for name in ("LICENSE.md", "README.ijg"):
            notice = self.source / "3rdparty/libjpeg-turbo" / name
            notice.parent.mkdir(parents=True, exist_ok=True)
            notice.write_bytes(b"libjpeg-turbo notice")
        license_file = self.source / "3rdparty/glslang/LICENSE.txt"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"glslang license")
        package_release.package("linux", self.build, self.output, "v1")
        for stem in ("prx-linux-v1", "prx-linux-unpatched-v1"):
            with self.subTest(archive=stem + ".zip"), zipfile.ZipFile(self.output / (stem + ".zip")) as archive:
                self.assertEqual(archive.read("libs/licenses/glslang.txt"), b"glslang license")
            with self.subTest(archive=stem + ".tar.gz"), tarfile.open(self.output / (stem + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile("libs/licenses/glslang.txt").read(), b"glslang license")

    def test_vorbis_decoder_licenses_in_archives(self):
        (self.source / "core/libs/prx/libSceVorbisDec").mkdir()
        (self.unpatched.parent / "libSceVorbisDec.prx").write_bytes(b"unpatched library")
        (self.build / "core/libs/libs/libSceVorbisDec.prx").write_bytes(b"vorbis")
        for name in ("ogg", "vorbis"):
            license_file = self.source / f"3rdparty/{name}/COPYING"
            license_file.parent.mkdir(parents=True)
            license_file.write_bytes(f"{name} license".encode())
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertEqual(archive.read("libs/licenses/ogg.txt"), b"ogg license")
            self.assertEqual(archive.read("libs/licenses/vorbis.txt"), b"vorbis license")
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/licenses/ogg.txt").read(), b"ogg license")
            self.assertEqual(archive.extractfile("libs/licenses/vorbis.txt").read(), b"vorbis license")

    def test_cairo_pixman_and_libpng_licenses_in_archives(self):
        (self.source / "core/libs/prx/libcairo").mkdir()
        (self.unpatched.parent / "libcairo.prx").write_bytes(b"unpatched library")
        (self.build / "core/libs/libs/libcairo.prx").write_bytes(b"cairo")
        notices = {
            "cairo/COPYING": ("cairo.txt", b"cairo notice"),
            "cairo/COPYING-LGPL-2.1": ("cairo-lgpl-2.1.txt", b"cairo LGPL"),
            "cairo/COPYING-MPL-1.1": ("cairo-mpl-1.1.txt", b"cairo MPL"),
            "pixman/COPYING": ("pixman.txt", b"pixman notice"),
            "libpng/LICENSE": ("libpng.txt", b"libpng notice"),
        }
        for source, (_, content) in notices.items():
            path = self.source / "3rdparty" / source
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            for name, content in notices.values():
                self.assertEqual(archive.read("libs/licenses/" + name), content)
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            for name, content in notices.values():
                self.assertEqual(archive.extractfile("libs/licenses/" + name).read(), content)

    def fontconfig_notices(self):
        (self.source / "core/libs/prx/libfontconfig").mkdir()
        (self.unpatched.parent / "libfontconfig.prx").write_bytes(b"unpatched Fontconfig library")
        (self.library.parent / "libfontconfig.prx").write_bytes(b"Fontconfig library")
        notices = {
            self.source / "3rdparty/fontconfig/COPYING": ("fontconfig.txt", "Fontconfig notice ©\r\n".encode("utf-8")),
            self.source / "core/libs/prx/libfontconfig/Unicode-LICENSE.txt": ("fontconfig-unicode.txt", b"Unicode permission notice\n"),
        }
        for path, (_, content) in notices.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
        return notices

    def test_fontconfig_notices_in_patched_and_unpatched_archives(self):
        notices = self.fontconfig_notices()
        runtime = self.root / "toolchain"
        runtime.mkdir()
        for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
            (runtime / name).write_bytes(b"runtime")
        for name in ("mimalloc.dll", "mimalloc-redirect.dll"):
            (self.library.parent / name).write_bytes(b"allocator")
        (self.build / "CMakeCache.txt").write_text("CMAKE_CXX_COMPILER:FILEPATH=" + (runtime / "g++.exe").as_posix() + "\n", encoding="utf-8")
        (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
        fontconfig_implib = self.implib.parent / "libfontconfig.dll.a"
        fontconfig_implib.write_bytes(b"Fontconfig import archive")
        self.manifest.write_text(self.manifest.read_text(encoding="utf-8") + "libfontconfig=" + fontconfig_implib.as_posix() + "\n", encoding="utf-8")
        for platform in ("linux", "windows"):
            with self.subTest(platform=platform):
                package_release.package(platform, self.build, self.output, "v1")
                for variant in ("", "-unpatched"):
                    with zipfile.ZipFile(self.output / f"prx-{platform}{variant}-v1.zip") as archive:
                        for name, content in notices.values():
                            self.assertEqual(archive.read("libs/licenses/" + name), content)
                    with tarfile.open(self.output / f"prx-{platform}{variant}-v1.tar.gz") as archive:
                        for name, content in notices.values():
                            self.assertEqual(archive.extractfile("libs/licenses/" + name).read(), content)

    def test_missing_or_empty_fontconfig_notices_preserve_existing_outputs(self):
        notices = self.fontconfig_notices()
        self.output.mkdir()
        previous = self.output / "prx-linux-v1.zip"
        previous.write_bytes(b"previous release")
        for invalid in notices:
            for content in (None, b""):
                with self.subTest(notice=invalid, content=content):
                    if content is None:
                        invalid.unlink()
                    else:
                        invalid.write_bytes(content)
                    with self.assertRaisesRegex(RuntimeError, "Missing or empty release file"):
                        package_release.package("linux", self.build, self.output, "v1")
                    self.assertEqual(list(self.output.iterdir()), [previous])
                    self.assertEqual(previous.read_bytes(), b"previous release")
                    self.assertEqual((self.library.parent / "libfontconfig.prx").read_bytes(), b"Fontconfig library")
                    self.assertEqual((self.unpatched.parent / "libfontconfig.prx").read_bytes(), b"unpatched Fontconfig library")
                    invalid.write_bytes(notices[invalid][1])

    def test_windows_runtime_follows_the_configured_compiler_directory(self):
        runtime = self.root / "custom toolchain" / "bin"
        runtime.mkdir(parents=True)
        names = ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")
        for name in names:
            (runtime / name).write_bytes(name.encode())
        allocator = ("mimalloc.dll", "mimalloc-redirect.dll")
        for name in allocator:
            (self.library.parent / name).write_bytes(name.encode())
        compiler = runtime / "g++.exe"
        (self.build / "CMakeCache.txt").write_text("CMAKE_CXX_COMPILER:STRING=" + compiler.as_posix() + "\n", encoding="utf-8")
        (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
        package_release.package("windows", self.build, self.output, "v1")
        notice = "libs/licenses/winpthreads.txt"
        with zipfile.ZipFile(self.output / "prx-windows-v1.zip") as archive:
            self.assertEqual(set(archive.namelist()), {"libs/libc.prx", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt", notice, *("libs/" + name for name in names + allocator)})
            self.assertEqual(archive.read(notice), self.winpthreads_notice.read_bytes())
            for name in names + allocator:
                self.assertEqual(archive.read("libs/" + name), name.encode())
        with tarfile.open(self.output / "prx-windows-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile(notice).read(), self.winpthreads_notice.read_bytes())
            for name in names + allocator:
                self.assertEqual(archive.extractfile("libs/" + name).read(), name.encode())
        self.assertEqual((self.output / "relinker-v1.exe").read_bytes(), b"Windows executable")
        self.assertEqual((self.output / "relinker-v1.exe.winpthreads-license.txt").read_bytes(), self.winpthreads_notice.read_bytes())
        with zipfile.ZipFile(self.output / "prx-windows-unpatched-v1.zip") as archive:
            self.assertEqual(archive.read("libs/libc.prx"), b"original exports")
            self.assertEqual(archive.read("libs/implib/libc.dll.a"), b"import archive")
            self.assertEqual(set(archive.namelist()), {"libs/libc.prx", "libs/implib/libc.dll.a", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt", notice, *("libs/" + name for name in names + allocator)})
            self.assertEqual(archive.read(notice), self.winpthreads_notice.read_bytes())
        with tarfile.open(self.output / "prx-windows-unpatched-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile(notice).read(), self.winpthreads_notice.read_bytes())
            self.assertEqual(archive.extractfile("libs/libc.prx").read(), b"original exports")
            self.assertEqual(archive.extractfile("libs/implib/libc.dll.a").read(), b"import archive")

    def test_windows_packages_preserve_unicode_separators_in_compiler_paths(self):
        names = ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")
        for name in ("mimalloc.dll", "mimalloc-redirect.dll"):
            (self.library.parent / name).write_bytes(name.encode())
        (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
        for separator in ("\u0085", "\u2028", "\u2029"):
            for newline in ("\n", "\r\n"):
                with self.subTest(separator=repr(separator), newline=repr(newline)):
                    runtime = self.root / ("tool" + separator + "chain") / "bin"
                    runtime.mkdir(parents=True, exist_ok=True)
                    for name in names:
                        (runtime / name).write_bytes(name.encode())
                    cache = "CMAKE_CXX_COMPILER:FILEPATH=" + (runtime / "g++.exe").as_posix() + newline
                    (self.build / "CMakeCache.txt").write_bytes(cache.encode("utf-8"))
                    package_release.package("windows", self.build, self.output, "v1")
                    for filename in ("prx-windows-v1.zip", "prx-windows-unpatched-v1.zip"):
                        with zipfile.ZipFile(self.output / filename) as archive:
                            for name in names:
                                self.assertEqual(archive.read("libs/" + name), name.encode())

    def test_windows_unpatched_archives_preserve_unicode_separators_in_implib_paths(self):
        runtime = self.root / "toolchain" / "bin"
        runtime.mkdir(parents=True)
        for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
            (runtime / name).write_bytes(name.encode())
        for name in ("mimalloc.dll", "mimalloc-redirect.dll"):
            (self.library.parent / name).write_bytes(name.encode())
        (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
        original = self.implib.read_bytes()
        for separator in ("\u0085", "\u2028", "\u2029"):
            for newline in ("\n", "\r\n", ""):
                with self.subTest(separator=repr(separator), newline=repr(newline)):
                    imported = self.implib.with_name("libc" + separator + ".dll.a")
                    imported.write_bytes(original)
                    self.manifest.write_bytes(("libc=" + imported.as_posix() + newline).encode("utf-8"))
                    with patch.object(package_release, "windows_runtime", return_value=runtime):
                        package_release.package("windows", self.build, self.output, "v1")
                    member = "libs/implib/" + imported.name
                    with zipfile.ZipFile(self.output / "prx-windows-unpatched-v1.zip") as archive:
                        self.assertEqual(archive.read(member), original)
                    with tarfile.open(self.output / "prx-windows-unpatched-v1.tar.gz") as archive:
                        self.assertEqual(archive.extractfile(member).read(), original)
                    imported.unlink()

    def test_tracy_cache_records_are_not_created_by_unicode_separators(self):
        client = self.library.with_name("libTracyClient.dll")
        client.write_bytes(b"Tracy client")
        for separator in ("\u0085", "\u2028", "\u2029"):
            for newline in ("\n", "\r\n"):
                with self.subTest(separator=repr(separator), newline=repr(newline)):
                    cache = "OTHER:STRING=value" + separator + "APS5_ENABLE_TRACY:BOOL=ON" + newline
                    (self.build / "CMakeCache.txt").write_bytes(cache.encode("utf-8"))
                    self.assertEqual(package_release.tracy_runtime("windows", self.build), [])
                    cache += "APS5_ENABLE_TRACY:BOOL=ON" + newline
                    (self.build / "CMakeCache.txt").write_bytes(cache.encode("utf-8"))
                    self.assertEqual(package_release.tracy_runtime("windows", self.build), [client])

    def test_webrtc_library_archives_include_vad_and_scaler_notices(self):
        (self.source / "core/libs/prx/libwebrtc").mkdir()
        (self.unpatched.parent / "libwebrtc.prx").write_bytes(b"unpatched library")
        (self.library.parent / "libwebrtc.prx").write_bytes(b"WebRTC library bytes")
        source = self.source / "3rdparty/libfvad"
        source.mkdir(parents=True)
        (source / "LICENSE").write_bytes(b"VAD license\n")
        (source / "PATENTS").write_bytes(b"VAD patent grant\n")
        source = self.source / "3rdparty/libyuv"
        source.mkdir(parents=True)
        (source / "LICENSE").write_bytes(b"Scaler license\n")
        (source / "PATENTS").write_bytes(b"Scaler patent grant\n")
        package_release.package("linux", self.build, self.output, "v1")
        notices = {"libfvad.txt": b"VAD license\n", "libfvad-patents.txt": b"VAD patent grant\n",
                   "libyuv.txt": b"Scaler license\n", "libyuv-patents.txt": b"Scaler patent grant\n"}
        for archive_name, content in notices.items():
            with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
                self.assertEqual(archive.read("libs/licenses/" + archive_name), content)
            with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
                self.assertEqual(archive.extractfile("libs/licenses/" + archive_name).read(), content)

    def test_harfbuzz_library_archives_include_the_bundled_notices(self):
        (self.source / "core/libs/prx/libharfbuzz").mkdir()
        (self.unpatched.parent / "libharfbuzz.prx").write_bytes(b"unpatched HarfBuzz library")
        (self.library.parent / "libharfbuzz.prx").write_bytes(b"HarfBuzz library")
        notices = {
            "COPYING": ("harfbuzz.txt", b"HarfBuzz redistribution notice\n"),
            "src/ms-use/COPYING": ("harfbuzz-ms-use.txt", b"Microsoft USE redistribution notice\n"),
        }
        for name, (_, content) in notices.items():
            source = self.source / "3rdparty/harfbuzz" / name
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_bytes(content)
        package_release.package("linux", self.build, self.output, "v1")
        for variant in ("", "-unpatched"):
            with zipfile.ZipFile(self.output / f"prx-linux{variant}-v1.zip") as archive:
                for name, content in notices.values():
                    self.assertEqual(archive.read("libs/licenses/" + name), content)
            with tarfile.open(self.output / f"prx-linux{variant}-v1.tar.gz") as archive:
                for name, content in notices.values():
                    self.assertEqual(archive.extractfile("libs/licenses/" + name).read(), content)

    def test_harfbuzz_release_without_a_required_notice_is_rejected(self):
        (self.source / "core/libs/prx/libharfbuzz").mkdir()
        (self.unpatched.parent / "libharfbuzz.prx").write_bytes(b"unpatched HarfBuzz library")
        (self.library.parent / "libharfbuzz.prx").write_bytes(b"HarfBuzz library")
        source = self.source / "3rdparty/harfbuzz"
        (source / "src/ms-use").mkdir(parents=True)
        for missing in ("COPYING", "src/ms-use/COPYING"):
            for name in ("COPYING", "src/ms-use/COPYING"):
                file = source / name
                file.unlink(missing_ok=True)
                if name != missing:
                    file.write_bytes(b"Required notice\n")
            with self.subTest(missing=missing):
                with self.assertRaisesRegex(RuntimeError, "COPYING"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertFalse(self.output.exists())

    def test_freetype_notices_follow_every_font_backend(self):
        for library in ("libSceFreeType", "libSceFreeTypeOt", "libSceFontFt", "libharfbuzz"):
            with self.subTest(library=library):
                (self.source / "core/libs/prx" / library).mkdir()
                (self.library.parent / (library + ".prx")).write_bytes(b"patched font backend")
                (self.unpatched.parent / (library + ".prx")).write_bytes(b"unpatched font backend")
                if library == "libharfbuzz":
                    for path in ("COPYING", "src/ms-use/COPYING"):
                        file = self.source / "3rdparty/harfbuzz" / path
                        file.parent.mkdir(parents=True, exist_ok=True)
                        file.write_bytes(b"HarfBuzz notice")
                package_release.package("linux", self.build, self.output, "v1")
                expected = {"libs/licenses/" + name: content for name, content in self.freetype_notices.values()}
                expected["libs/licenses/freetype-attribution.txt"] = b"This software is based in part on the work of the FreeType Team.\nhttps://freetype.org/\n"
                for variant in ("", "-unpatched"):
                    with zipfile.ZipFile(self.output / f"prx-linux{variant}-v1.zip") as archive:
                        for name, content in expected.items():
                            self.assertIn(name, archive.namelist())
                            self.assertEqual(archive.read(name), content)
                    with tarfile.open(self.output / f"prx-linux{variant}-v1.tar.gz") as archive:
                        for name, content in expected.items():
                            self.assertIn(name, archive.getnames())
                            self.assertEqual(archive.extractfile(name).read(), content)
                self.assertEqual({file.name for file in self.output.iterdir()}, {"prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"})
                (self.source / "core/libs/prx" / library).rmdir()
                (self.library.parent / (library + ".prx")).unlink()
                (self.unpatched.parent / (library + ".prx")).unlink()

    def test_missing_or_empty_freetype_notices_preserve_existing_assets(self):
        (self.source / "core/libs/prx/libSceFreeType").mkdir()
        (self.library.parent / "libSceFreeType.prx").write_bytes(b"patched font backend")
        (self.unpatched.parent / "libSceFreeType.prx").write_bytes(b"unpatched font backend")
        self.output.mkdir()
        previous = self.output / "prx-linux-v1.zip"
        previous.write_bytes(b"previous release")
        for path, (_, content) in self.freetype_notices.items():
            file = self.source / "3rdparty/freetype" / path
            for missing in (True, False):
                with self.subTest(path=path, missing=missing):
                    if missing:
                        file.unlink()
                    else:
                        file.write_bytes(b"")
                    with self.assertRaisesRegex(RuntimeError, "Missing or empty release file"):
                        package_release.package("linux", self.build, self.output, "v1")
                    self.assertEqual(list(self.output.iterdir()), [previous])
                    self.assertEqual(previous.read_bytes(), b"previous release")
            file.write_bytes(content)

    def test_opus_library_archives_include_the_bundled_license(self):
        (self.source / "core/libs/prx/libSceOpusDec").mkdir()
        (self.unpatched.parent / "libSceOpusDec.prx").write_bytes(b"unpatched library")
        (self.library.parent / "libSceOpusDec.prx").write_bytes(b"Opus library bytes")
        license_file = self.source / "3rdparty/opus/COPYING"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(b"Opus redistribution notice\n")
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertEqual(archive.read("libs/licenses/opus.txt"), license_file.read_bytes())
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/licenses/opus.txt").read(), license_file.read_bytes())

    def test_opus_release_without_its_license_is_rejected(self):
        (self.source / "core/libs/prx/libSceOpusCeltDec").mkdir()
        (self.unpatched.parent / "libSceOpusCeltDec.prx").write_bytes(b"unpatched library")
        (self.library.parent / "libSceOpusCeltDec.prx").write_bytes(b"CELT library bytes")
        with self.assertRaisesRegex(RuntimeError, "COPYING"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertFalse(self.output.exists())

    def test_windows_package_without_configured_compiler_preserves_existing_output(self):
        (self.build / "CMakeCache.txt").write_text("CMAKE_CXX_COMPILER:FILEPATH=compiler-NOTFOUND\n", encoding="utf-8")
        (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
        self.output.mkdir()
        previous = self.output / "previous.asset"
        previous.write_bytes(b"existing output")
        with self.assertRaisesRegex(RuntimeError, "CMAKE_CXX_COMPILER"):
            package_release.package("windows", self.build, self.output, "v1")
        self.assertEqual(list(self.output.iterdir()), [previous])
        self.assertEqual(previous.read_bytes(), b"existing output")

    def test_windows_runtime_decodes_cmake_cache_with_utf8_bom(self):
        compiler = self.root / "custom toolchain" / "bin" / "g++.exe"
        (self.build / "CMakeCache.txt").write_bytes(b"\xef\xbb\xbfCMAKE_CXX_COMPILER:STRING=" + compiler.as_posix().encode("utf-8") + b"\n")
        self.assertEqual(package_release.windows_runtime(self.build), compiler.parent)

    def test_windows_runtime_finds_a_bare_compiler_name_on_path(self):
        compiler = self.root / "custom toolchain" / "bin" / "g++.exe"
        (self.build / "CMakeCache.txt").write_text("CMAKE_CXX_COMPILER:UNINITIALIZED=g++\n", encoding="utf-8")
        with patch.object(package_release.shutil, "which", return_value=str(compiler)) as which:
            self.assertEqual(package_release.windows_runtime(self.build), compiler.parent)
        which.assert_called_once_with("g++")
        with patch.object(package_release.shutil, "which", return_value=os.path.join(".", "g++.exe")):
            self.assertEqual(package_release.windows_runtime(self.build), Path.cwd())
        with patch.object(package_release.shutil, "which", return_value=None):
            with self.assertRaisesRegex(RuntimeError, "not on PATH"):
                package_release.windows_runtime(self.build)

    def test_tracy_runtime_decodes_cmake_cache_with_utf8_bom(self):
        client = self.build / "core/libs/libs/libTracyClient.dll"
        client.write_bytes(b"client")
        (self.build / "CMakeCache.txt").write_bytes(b"\xef\xbb\xbfAPS5_ENABLE_TRACY:BOOL=ON\n")
        self.assertEqual(package_release.tracy_runtime("windows", self.build), [client])

    def test_tracy_packages_include_the_target_platform_client_and_notice(self):
        directory = self.build / "core/libs/libs"
        for platform, name in (("linux", "libTracyClient.so.0.14.1"), ("windows", "libTracyClient.dll")):
            with self.subTest(platform=platform):
                client = directory / name
                client.write_bytes(platform.encode() + b" Tracy client")
                cache = "APS5_ENABLE_TRACY:BOOL=ON\n"
                notice = "libs/licenses/tracy.txt"
                expected = {"libs/libc.prx", "libs/" + name, "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt", notice}
                if platform == "linux":
                    expected.add("libs/libmimalloc.so")
                if platform == "windows":
                    runtime = self.root / "toolchain"
                    runtime.mkdir()
                    expected.add("libs/licenses/winpthreads.txt")
                    for runtime_name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
                        (runtime / runtime_name).write_bytes(runtime_name.encode())
                        expected.add("libs/" + runtime_name)
                    for allocator_name in ("mimalloc.dll", "mimalloc-redirect.dll"):
                        (directory / allocator_name).write_bytes(allocator_name.encode())
                        expected.add("libs/" + allocator_name)
                    cache += "CMAKE_CXX_COMPILER:FILEPATH=" + (runtime / "g++.exe").as_posix() + "\n"
                    (self.build / "core/relinker/relinker.exe").write_bytes(b"Windows executable")
                (self.build / "CMakeCache.txt").write_text(cache, encoding="utf-8")
                package_release.package(platform, self.build, self.output, "v1")
                for variant in ("", "-unpatched"):
                    stem = self.output / f"prx-{platform}{variant}-v1"
                    members = expected | {"libs/implib/libc.dll.a"} if platform == "windows" and variant else expected
                    with zipfile.ZipFile(str(stem) + ".zip") as archive:
                        self.assertEqual(set(archive.namelist()), members)
                        self.assertEqual(archive.read("libs/" + name), client.read_bytes())
                        self.assertEqual(archive.read(notice), self.tracy_license.read_bytes())
                    with tarfile.open(str(stem) + ".tar.gz") as archive:
                        self.assertEqual(set(archive.getnames()), members)
                        self.assertEqual(archive.extractfile("libs/" + name).read(), client.read_bytes())
                        self.assertEqual(archive.extractfile(notice).read(), self.tracy_license.read_bytes())

    def test_missing_tracy_notice_preserves_existing_assets(self):
        (self.library.parent / "libTracyClient.so.0.14.1").write_bytes(b"client")
        (self.build / "CMakeCache.txt").write_text("APS5_ENABLE_TRACY:BOOL=ON\n", encoding="utf-8")
        package_release.package("linux", self.build, self.output, "v1")
        previous = {file.name: file.read_bytes() for file in self.output.iterdir()}
        for empty in (False, True):
            with self.subTest(empty=empty):
                if empty:
                    self.tracy_license.touch()
                else:
                    self.tracy_license.unlink()
                with self.assertRaisesRegex(RuntimeError, r"Missing or empty release file: .*tracy[/\\]LICENSE"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertEqual({file.name: file.read_bytes() for file in self.output.iterdir()}, previous)

    def test_disabled_tracy_does_not_publish_stale_clients(self):
        for name in ("libTracyClient.dll", "libTracyClient.so.0.14.1"):
            (self.library.parent / name).write_bytes(b"old client")
        for index, value in enumerate(("OFF", "0", "NO", "FALSE", "N", "IGNORE", "NOTFOUND", "TRACY-NOTFOUND", "")):
            with self.subTest(value=value):
                (self.build / "CMakeCache.txt").write_text(f"APS5_ENABLE_TRACY:BOOL={value}\n", encoding="utf-8")
                output = self.output / str(index)
                package_release.package("linux", self.build, output, "v1")
                with zipfile.ZipFile(output / "prx-linux-v1.zip") as archive:
                    self.assertEqual(archive.namelist(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])

    def test_linux_sanitizer_packages_match_the_configured_library_set(self):
        guest_sanitizer = "libSceAddressSanitizer.prx"
        (self.source / "core/libs/prx/libSceAddressSanitizer").mkdir()
        with self.assertRaisesRegex(RuntimeError, r"Missing patched libraries: libSceAddressSanitizer\.prx"):
            package_release.package("linux", self.build, self.output, "v1")

        patched = b"patched guest sanitizer"
        unpatched = b"unpatched guest sanitizer"
        (self.library.parent / guest_sanitizer).write_bytes(patched)
        (self.unpatched.parent / guest_sanitizer).write_bytes(unpatched)
        package_release.package("linux", self.build, self.output, "v1")
        for name, content in (("prx-linux-v1", patched), ("prx-linux-unpatched-v1", unpatched)):
            member = f"libs/{guest_sanitizer}"
            with zipfile.ZipFile(self.output / (name + ".zip")) as archive:
                self.assertEqual(archive.read(member), content)
            with tarfile.open(self.output / (name + ".tar.gz")) as archive:
                self.assertEqual(archive.extractfile(member).read(), content)

        for option in ("ANYPS5_ENABLE_ASAN", "ANYPS5_ENABLE_TSAN"):
            with self.subTest(option=option):
                (self.build / "CMakeCache.txt").write_text(f"{option}:BOOL=ON\n", encoding="utf-8")
                package_release.package("linux", self.build, self.output, "v1")
                for name in ("prx-linux-v1", "prx-linux-unpatched-v1"):
                    expected = ["libs/libc.prx", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"]
                    with zipfile.ZipFile(self.output / (name + ".zip")) as archive:
                        self.assertEqual(archive.namelist(), expected)
                    with tarfile.open(self.output / (name + ".tar.gz")) as archive:
                        self.assertEqual(archive.getnames(), expected)

    def test_missing_or_ambiguous_tracy_client_preserves_existing_assets(self):
        (self.build / "CMakeCache.txt").write_text("APS5_ENABLE_TRACY:BOOL=ON\n", encoding="utf-8")
        previous = {"prx-linux-v1.zip": b"old zip", "prx-linux-v1.tar.gz": b"old tar", "relinker-v1": b"old binary"}
        self.output.mkdir()
        for name, data in previous.items():
            (self.output / name).write_bytes(data)
        for clients in ((), ("libTracyClient.so.0.13.1", "libTracyClient.so.0.14.1")):
            with self.subTest(clients=clients):
                for name in clients:
                    (self.library.parent / name).write_bytes(b"client bytes")
                with self.assertRaisesRegex(RuntimeError, "Tracy"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertEqual({file.name: file.read_bytes() for file in self.output.iterdir()}, previous)

    def test_source_discovery_does_not_depend_on_working_directory(self):
        with working_directory(self.root):
            package_release.package("linux", self.build, self.output, "v1.0")
        self.assertEqual((self.output / "relinker-v1.0").read_bytes(), b"relinker bytes")
        with zipfile.ZipFile(self.output / "prx-linux-v1.0.zip") as archive:
            self.assertEqual(archive.read("libs/libc.prx"), b"library bytes")

    def test_tracy_file_validation_preserves_existing_release_assets(self):
        (self.build / "CMakeCache.txt").write_text("APS5_ENABLE_TRACY:BOOL=ON\n", encoding="utf-8")
        self.output.mkdir()
        previous = self.output / "previous.asset"
        previous.write_bytes(b"previous release")
        client = self.library.parent / "libTracyClient.so.0.14.1"
        for kind in ("dangling-symlink", "directory", "empty-file"):
            with self.subTest(kind=kind):
                if kind == "dangling-symlink":
                    try:
                        client.symlink_to(self.root / "missing-client")
                    except (OSError, NotImplementedError) as error:
                        self.skipTest(f"symlinks unavailable: {error}")
                elif kind == "directory":
                    client.mkdir()
                else:
                    client.touch()
                with self.assertRaisesRegex(RuntimeError, "Tracy"):
                    package_release.package("linux", self.build, self.output, "v1")
                self.assertEqual(list(self.output.iterdir()), [previous])
                self.assertEqual(previous.read_bytes(), b"previous release")
                if kind == "directory":
                    client.rmdir()
                else:
                    client.unlink()

    def test_tracy_symlink_contents_are_packaged_and_extra_entries_are_ambiguous(self):
        (self.build / "CMakeCache.txt").write_text("APS5_ENABLE_TRACY:BOOL=ON\n", encoding="utf-8")
        client = self.library.parent / "libTracyClient.so.0.14.1"
        target = self.root / "client-runtime"
        target.write_bytes(b"linked Tracy client")
        try:
            client.symlink_to(target)
        except (OSError, NotImplementedError) as error:
            self.skipTest(f"symlinks unavailable: {error}")
        package_release.package("linux", self.build, self.output, "v1")
        with zipfile.ZipFile(self.output / "prx-linux-v1.zip") as archive:
            self.assertEqual(archive.read("libs/" + client.name), b"linked Tracy client")
        with tarfile.open(self.output / "prx-linux-v1.tar.gz") as archive:
            self.assertEqual(archive.extractfile("libs/" + client.name).read(), b"linked Tracy client")
        before = {path.name: path.read_bytes() for path in self.output.iterdir()}
        extra = client.with_name("libTracyClient.so.0.13.1")
        extra.symlink_to(self.root / "missing-client")
        with self.assertRaisesRegex(RuntimeError, "ambiguous Tracy"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertEqual({path.name: path.read_bytes() for path in self.output.iterdir()}, before)

    def test_hidden_cache_directory_is_not_a_required_library(self):
        (self.source / "core/libs/prx/.cache").mkdir()
        with working_directory(self.source):
            package_release.package("linux", self.build, self.output, "v1.0")
        with zipfile.ZipFile(self.output / "prx-linux-v1.0.zip") as archive:
            self.assertEqual(archive.namelist(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])

    def test_removed_libraries_are_not_packaged_from_a_reused_build(self):
        stale = self.library.with_name("libRemoved.prx")
        stale.write_bytes(b"obsolete library")
        package_release.package("linux", self.build, self.output, "v1.0")
        with zipfile.ZipFile(self.output / "prx-linux-v1.0.zip") as archive:
            self.assertEqual(archive.namelist(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])
            self.assertEqual(archive.read("libs/libc.prx"), b"library bytes")
        with tarfile.open(self.output / "prx-linux-v1.0.tar.gz") as archive:
            self.assertEqual(archive.getnames(), ["libs/libc.prx", "libs/libmimalloc.so", "libs/LICENSE", "libs/licenses/mimalloc.txt", "libs/licenses/zstd.txt"])
            self.assertEqual(archive.extractfile("libs/libc.prx").read(), b"library bytes")
        self.assertEqual(stale.read_bytes(), b"obsolete library")

    def test_tar_and_zip_include_the_same_symlink_contents(self):
        target = self.library.with_name("libc.target")
        self.library.rename(target)
        try:
            self.library.symlink_to(target.name)
        except (OSError, NotImplementedError) as error:
            self.skipTest(str(error))
        with working_directory(self.source):
            package_release.package("linux", self.build, self.output, "v1.0")
        with tarfile.open(self.output / "prx-linux-v1.0.tar.gz") as archive:
            member = archive.getmember("libs/libc.prx")
            self.assertTrue(member.isfile())
            self.assertEqual(archive.extractfile(member).read(), b"library bytes")
        with zipfile.ZipFile(self.output / "prx-linux-v1.0.zip") as archive:
            self.assertEqual(archive.read("libs/libc.prx"), b"library bytes")

    def test_missing_real_library_still_fails(self):
        self.library.unlink()
        with working_directory(self.source), self.assertRaisesRegex(RuntimeError, "Missing patched libraries"):
            package_release.package("linux", self.build, self.output, "v1.0")

    def test_promotion_failure_restores_previous_native_assets(self):
        names = sorted(["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"])
        for exception in (OSError, KeyboardInterrupt):
            for present in (names, names[::2], []):
                for blocked in names:
                    with self.subTest(exception=exception.__name__, present=present, blocked=blocked), tempfile.TemporaryDirectory() as tmp:
                        output = Path(tmp)
                        previous = {name: b"old " + name.encode() for name in present}
                        previous["unrelated.txt"] = b"unrelated"
                        for name, content in previous.items():
                            (output / name).write_bytes(content)
                        timestamps = {name: (output / name).stat().st_mtime_ns for name in previous}
                        failure = exception("simulated native promotion failure")
                        original_replace = Path.replace
                        failed = False

                        def replace(source, destination):
                            nonlocal failed
                            destination = Path(destination)
                            if destination == output / blocked and source.parent != output and not failed:
                                failed = True
                                raise failure
                            return original_replace(source, destination)

                        with patch.object(Path, "replace", replace), self.assertRaises(exception) as error:
                            package_release.package("linux", self.build, output, "v1")
                        self.assertIs(error.exception, failure)
                        self.assertTrue(failed)
                        self.assertEqual({path.name for path in output.iterdir()}, set(previous))
                        for name, content in previous.items():
                            self.assertEqual((output / name).read_bytes(), content)
                            self.assertEqual((output / name).stat().st_mtime_ns, timestamps[name])

    @unittest.skipUnless(os.name == "nt", "Windows file sharing prevents replacement")
    def test_locked_destination_restores_previous_native_assets(self):
        names = sorted(["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"])
        for blocked in names:
            with self.subTest(blocked=blocked), tempfile.TemporaryDirectory() as tmp:
                output = Path(tmp)
                package_release.package("linux", self.build, output, "v1")
                previous = {path.name: path.read_bytes() for path in output.iterdir()}
                candidate = b"candidate " + blocked.encode()
                self.library.write_bytes(candidate)
                self.unpatched.write_bytes(candidate + b" unpatched")
                (self.build / "core/relinker/relinker").write_bytes(candidate + b" executable")
                with (output / blocked).open("rb"), self.assertRaises(OSError):
                    package_release.package("linux", self.build, output, "v1")
                self.assertEqual({path.name for path in output.iterdir()}, set(previous))
                self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, previous)
                package_release.package("linux", self.build, output, "v1")
                with zipfile.ZipFile(output / "prx-linux-v1.zip") as archive:
                    self.assertEqual(archive.read("libs/libc.prx"), candidate)
                self.assertEqual((output / "relinker-v1").read_bytes(), candidate + b" executable")

    def test_failed_native_promotion_restores_symlinks(self):
        self.output.mkdir()
        names = ["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"]
        target = self.root / "previous.zip"
        target.write_bytes(b"original linked target")
        self.file_link(self.output / names[0], target)
        self.file_link(self.output / names[1], "missing.tar.gz")
        original_target = (self.output / names[0]).readlink()
        for name in names[2:]:
            (self.output / name).write_bytes(b"old " + name.encode())
        original_replace = Path.replace
        failed = False

        def replace(source, destination):
            nonlocal failed
            if Path(destination) == self.output / "relinker-v1" and not failed:
                failed = True
                raise OSError("simulated native promotion failure")
            return original_replace(source, destination)

        with patch.object(Path, "replace", replace), self.assertRaisesRegex(OSError, "simulated native promotion failure"):
            package_release.package("linux", self.build, self.output, "v1")
        self.assertEqual({path.name for path in self.output.iterdir()}, set(names))
        self.assertEqual((self.output / names[0]).readlink(), original_target)
        self.assertEqual((self.output / names[1]).readlink(), Path("missing.tar.gz"))
        self.assertEqual(target.read_bytes(), b"original linked target")
        self.assertFalse((self.output / "missing.tar.gz").exists())
        for name in names[2:]:
            self.assertEqual((self.output / name).read_bytes(), b"old " + name.encode())

    def test_failed_native_rollback_retains_recovery_assets(self):
        names = sorted(["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"])
        self.output.mkdir()
        for name in names:
            (self.output / name).write_bytes(b"old " + name.encode())
        original_replace = Path.replace
        promotion_failed = False
        recovery_failed = False

        def replace(source, destination):
            nonlocal promotion_failed, recovery_failed
            destination = Path(destination)
            if destination == self.output / names[-1] and not promotion_failed:
                promotion_failed = True
                raise OSError("simulated native promotion failure")
            if promotion_failed and destination == self.output / names[0]:
                recovery_failed = True
                raise OSError("simulated native restoration failure")
            return original_replace(source, destination)

        with patch.object(Path, "replace", replace), self.assertRaises(RuntimeError) as error:
            package_release.package("linux", self.build, self.output, "v1")
        self.assertTrue(promotion_failed)
        self.assertTrue(recovery_failed)
        self.assertIn("simulated native promotion failure", str(error.exception))
        self.assertIn("simulated native restoration failure", str(error.exception))
        recovery = [path for path in self.output.iterdir() if path.is_dir()]
        self.assertEqual(len(recovery), 1)
        self.assertIn(str(recovery[0]), str(error.exception))
        self.assertEqual((recovery[0] / names[0]).read_bytes(), b"old " + names[0].encode())
        for name in names[1:]:
            self.assertEqual((self.output / name).read_bytes(), b"old " + name.encode())

    def test_directory_destination_preserves_every_existing_asset(self):
        names = ["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"]
        for blocked in names:
            with self.subTest(blocked=blocked), tempfile.TemporaryDirectory() as tmp:
                output = Path(tmp)
                for name in names:
                    destination = output / name
                    if name == blocked:
                        destination.mkdir()
                        (destination / "keep.txt").write_bytes(b"directory content")
                    else:
                        destination.write_bytes(b"old " + name.encode())
                (output / "unrelated.txt").write_bytes(b"unrelated")
                with self.assertRaises((OSError, RuntimeError)):
                    package_release.package("linux", self.build, output, "v1")
                self.assertEqual(sorted(path.name for path in output.iterdir()), sorted(names + ["unrelated.txt"]))
                for name in names:
                    destination = output / name
                    if name == blocked:
                        self.assertEqual((destination / "keep.txt").read_bytes(), b"directory content")
                    else:
                        self.assertEqual(destination.read_bytes(), b"old " + name.encode())
                self.assertEqual((output / "unrelated.txt").read_bytes(), b"unrelated")

    @unittest.skipUnless(os.name == "nt", "Windows read-only replacement semantics")
    def test_readonly_destinations_preserve_all_existing_assets(self):
        names = ["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"]
        for index, blocked in enumerate(names):
            with self.subTest(blocked=blocked):
                output = self.output / str(index)
                output.mkdir(parents=True)
                previous = {name: b"old " + name.encode() for name in names}
                previous["unrelated.txt"] = b"unrelated"
                for name, content in previous.items():
                    (output / name).write_bytes(content)
                destination = output / blocked
                destination.chmod(stat.S_IREAD)
                try:
                    with self.assertRaises((OSError, RuntimeError)) as error:
                        package_release.package("linux", self.build, output, "v1")
                    self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, previous)
                    self.assertIn("read-only", str(error.exception))
                    self.assertFalse(destination.stat().st_mode & stat.S_IWRITE)
                finally:
                    destination.chmod(stat.S_IREAD | stat.S_IWRITE)

    @unittest.skipIf(os.name == "nt", "POSIX allows replacement in a writable directory")
    def test_posix_readonly_destination_can_be_replaced(self):
        self.output.mkdir()
        destination = self.output / "prx-linux-v1.zip"
        destination.write_bytes(b"old archive")
        destination.chmod(stat.S_IREAD)
        try:
            package_release.package("linux", self.build, self.output, "v1")
            with zipfile.ZipFile(destination) as archive:
                self.assertEqual(archive.read("libs/libc.prx"), b"library bytes")
        finally:
            destination.chmod(stat.S_IREAD | stat.S_IWRITE)

    @unittest.skipUnless(os.name == "nt", "Windows directory junction replacement semantics")
    def test_dangling_directory_junction_preserves_all_existing_assets(self):
        names = ["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"]
        for index, blocked in enumerate(names):
            with self.subTest(blocked=blocked):
                output = self.output / str(index)
                output.mkdir(parents=True)
                previous = {name: b"old " + name.encode() for name in names if name != blocked}
                previous["unrelated.txt"] = b"unrelated"
                for name, content in previous.items():
                    (output / name).write_bytes(content)
                target = self.root / f"target-{index}"
                target.mkdir()
                destination = output / blocked
                subprocess.run(["cmd", "/c", "mklink", "/J", str(destination), str(target)],
                               check=True, capture_output=True)
                self.addCleanup(destination.rmdir)
                target.rmdir()
                self.assertFalse(destination.exists())
                self.assertTrue(destination.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_DIRECTORY)
                with self.assertRaises((OSError, RuntimeError)) as error:
                    package_release.package("linux", self.build, output, "v1")
                self.assertEqual({path.name: path.read_bytes() for path in output.iterdir() if path != destination}, previous)
                self.assertTrue(destination.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_DIRECTORY)
                self.assertFalse(target.exists())
                self.assertIn("not a file", str(error.exception))

    def file_link(self, link, target):
        try:
            link.symlink_to(target)
        except OSError as error:
            self.skipTest(f"File symlinks unavailable: {error}")

    def link_attributes(self, link, attributes):
        setter = ctypes.WinDLL("kernel32", use_last_error=True).SetFileAttributesW
        setter.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32]
        setter.restype = ctypes.c_int
        if not setter(str(link), attributes):
            raise ctypes.WinError(ctypes.get_last_error())

    @unittest.skipUnless(os.name == "nt", "Windows read-only symlink semantics")
    def test_readonly_dangling_link_preserves_existing_assets(self):
        self.output.mkdir()
        tar = self.output / "prx-linux-v1.tar.gz"
        binary = self.output / "relinker-v1"
        tar.write_bytes(b"old tar")
        binary.write_bytes(b"old executable")
        link = self.output / "prx-linux-v1.zip"
        self.file_link(link, "missing.zip")
        self.link_attributes(link, stat.FILE_ATTRIBUTE_READONLY)
        try:
            self.assertFalse(link.exists())
            with self.assertRaisesRegex(RuntimeError, "read-only"):
                package_release.package("linux", self.build, self.output, "v1")
            self.assertEqual(tar.read_bytes(), b"old tar")
            self.assertEqual(binary.read_bytes(), b"old executable")
            self.assertEqual(link.readlink(), Path("missing.zip"))
            self.assertTrue(link.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_READONLY)
            self.assertEqual({path.name for path in self.output.iterdir()}, {tar.name, binary.name, link.name})
        finally:
            self.link_attributes(link, stat.FILE_ATTRIBUTE_NORMAL)

    @unittest.skipUnless(os.name == "nt", "Windows link and target attributes are distinct")
    def test_writable_link_to_readonly_target_can_be_replaced(self):
        self.output.mkdir()
        target = self.root / "original.zip"
        target.write_bytes(b"original target")
        link = self.output / "prx-linux-v1.zip"
        self.file_link(link, target)
        target.chmod(stat.S_IREAD)
        try:
            self.assertFalse(link.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_READONLY)
            package_release.package("linux", self.build, self.output, "v1")
            self.assertFalse(link.is_symlink())
            self.assertEqual(target.read_bytes(), b"original target")
            self.assertFalse(target.stat().st_mode & stat.S_IWRITE)
            with zipfile.ZipFile(link) as archive:
                self.assertEqual(archive.read("libs/libc.prx"), b"library bytes")
        finally:
            target.chmod(stat.S_IREAD | stat.S_IWRITE)

    def test_invalid_tag_creates_no_assets(self):
        with self.assertRaises(ValueError):
            package_release.package("linux", self.build, self.output, "../v1.0")
        self.assertFalse(self.output.exists())

    def test_windows_runtime_missing_cmake_cache_raises_runtime_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(RuntimeError, "Missing CMakeCache.txt"):
                package_release.windows_runtime(Path(tmp))


    def test_native_and_web_zip_timestamps_are_clamped_without_changing_files(self):
        import os
        for timestamp, year in ((0, 1980), (7258118400, 2107)):
            with self.subTest(timestamp=timestamp):
                web = self.build / "web"
                web.mkdir(exist_ok=True)
                for name in package_release.WEB_FILES:
                    (web / name).parent.mkdir(parents=True, exist_ok=True)
                    (web / name).write_bytes(b"web fixture")
                    os.utime(web / name, (timestamp, timestamp))
                os.utime(self.library, (timestamp, timestamp))
                before = self.library.stat().st_mtime_ns
                package_release.package("linux", self.build, self.output, "v1")
                package_release.package_web(self.build, self.output, "v1", "a" * 40)
                for asset, member, contents in (("prx-linux-v1.zip", "libs/libc.prx", b"library bytes"),
                                                 ("web-v1.zip", package_release.WEB_FILES[0], b"web fixture")):
                    with zipfile.ZipFile(self.output / asset) as archive:
                        self.assertEqual(archive.getinfo(member).date_time[0], year)
                        self.assertEqual(archive.read(member), contents)
                self.assertEqual(self.library.stat().st_mtime_ns, before)
                self.assertEqual((web / package_release.WEB_FILES[0]).stat().st_mtime, timestamp)

    def test_cmake_option_reads_cache_values_case_insensitively(self):
        self.assertFalse(package_release.cmake_option(self.build, "FLAG"))
        cache = self.build / "CMakeCache.txt"
        cases = (("FLAG:BOOL=ON", True), ("FLAG:BOOL=yes", True), ("FLAG:BOOL=1", True), ("FLAG:BOOL=OFF", False),
                 ("FLAG:BOOL=false", False), ("FLAG:BOOL=", False), ("FLAG:BOOL=x-NOTFOUND", False),
                 ("OTHER:BOOL=ON", False), ("FLAGGED:BOOL=ON", False))
        for line, expected in cases:
            with self.subTest(line=line):
                cache.write_text("// comment\n" + line + "\n", encoding="utf-8")
                self.assertIs(package_release.cmake_option(self.build, "FLAG"), expected)

    def test_reproducible_native_archives_keep_executable_bits_and_generated_notices(self):
        epoch = 1700000001
        (self.source / "core/libs/prx/libSceFreeType").mkdir()
        patched_font = self.library.parent / "libSceFreeType.prx"
        unpatched_font = self.unpatched.parent / "libSceFreeType.prx"
        patched_font.write_bytes(b"patched font backend")
        unpatched_font.write_bytes(b"unpatched font backend")
        if os.name != "nt":
            self.library.chmod(0o741)
            self.unpatched.chmod(0o750)
        archives = []
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": str(epoch)}):
            for timestamp in (1610000000, 1720000000):
                output = self.output / str(timestamp)
                for path in (self.library, self.unpatched, patched_font, unpatched_font, self.allocator_license):
                    os.utime(path, (timestamp, timestamp))
                package_release.package("linux", self.build, output, "v1")
                archives.append({asset.name: asset.read_bytes() for asset in output.iterdir()})
        self.assertEqual(archives[0], archives[1])
        self.assertEqual(archives[0]["relinker-v1"], b"relinker bytes")
        notice = "libs/licenses/freetype-attribution.txt"
        expected_notice = b"This software is based in part on the work of the FreeType Team.\nhttps://freetype.org/\n"
        for stem, library in (("prx-linux-v1", self.library), ("prx-linux-unpatched-v1", self.unpatched)):
            mode = 0o644 | (library.stat().st_mode & 0o111)
            with zipfile.ZipFile(io.BytesIO(archives[0][stem + ".zip"])) as archive:
                self.assertEqual(archive.getinfo("libs/libc.prx").external_attr >> 16, stat.S_IFREG | mode)
                self.assertEqual(archive.getinfo(notice).date_time, time.gmtime(epoch - 1)[:6])
                self.assertEqual(archive.read("libs/libc.prx"), library.read_bytes())
                self.assertEqual(archive.read(notice), expected_notice)
                members = archive.namelist()
            compressed = archives[0][stem + ".tar.gz"]
            self.assertEqual(struct.unpack_from("<I", compressed, 4)[0], epoch)
            self.assertFalse(compressed[3] & 8)
            with tarfile.open(fileobj=io.BytesIO(compressed), mode="r:gz") as archive:
                self.assertEqual(archive.getnames(), members)
                self.assertEqual(archive.getmember("libs/libc.prx").mode, mode)
                self.assertEqual(archive.extractfile(notice).read(), expected_notice)
                for entry in archive:
                    self.assertEqual((entry.mtime, entry.uid, entry.gid, entry.uname, entry.gname),
                                     (epoch, 0, 0, "", ""))

    def test_reproducible_web_zip_includes_dated_release_metadata(self):
        epoch = 1700000001
        revision = "a" * 40
        archives = []
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": str(epoch)}):
            for timestamp in (1610000000, 1720000000):
                output = self.output / str(timestamp)
                for name in package_release.WEB_FILES:
                    path = self.build / "web" / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(name.encode())
                    os.utime(path, (timestamp, timestamp))
                package_release.package_web(self.build, output, "v1", revision)
                archives.append((output / "web-v1.zip").read_bytes())
            changed_revision = "b" * 40
            changed_output = self.output / "changed-revision"
            package_release.package_web(self.build, changed_output, "v1", changed_revision)
            changed_archive = (changed_output / "web-v1.zip").read_bytes()
        self.assertEqual(archives[0], archives[1])
        with zipfile.ZipFile(io.BytesIO(archives[0])) as archive:
            self.assertEqual(archive.namelist(), [*package_release.WEB_FILES, "web-release.json"])
            self.assertEqual(json.loads(archive.read("web-release.json")), {"tag": "v1", "revision": revision})
            for entry in archive.infolist():
                self.assertEqual(entry.date_time, time.gmtime(epoch - 1)[:6])
                if entry.filename == "LICENSE":
                    self.assertEqual(archive.read(entry), b"project license")
                elif entry.filename != "web-release.json":
                    self.assertEqual(archive.read(entry), entry.filename.encode())
        with zipfile.ZipFile(io.BytesIO(archives[0])) as original, zipfile.ZipFile(io.BytesIO(changed_archive)) as changed:
            self.assertEqual(original.namelist(), changed.namelist())
            for name in package_release.WEB_FILES:
                self.assertEqual(original.read(name), changed.read(name))
            self.assertEqual(json.loads(changed.read("web-release.json")), {"tag": "v1", "revision": changed_revision})
            self.assertNotEqual(original.read("web-release.json"), changed.read("web-release.json"))

    def test_web_package_size_limits_accept_exact_boundary_and_preserve_existing_output(self):
        for name in package_release.WEB_FILES:
            path = self.build / "web" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        reference = self.output / "reference"
        package_release.package_web(self.build, reference, "v1", "a" * 40)
        reference_asset = reference / "web-v1.zip"
        with zipfile.ZipFile(reference_asset) as archive:
            expanded_size = sum(entry.file_size for entry in archive.infolist())
        compressed_size = reference_asset.stat().st_size

        exact = self.output / "exact"
        with patch.object(package_release, "MAX_WEB_ARCHIVE_BYTES", compressed_size), \
             patch.object(package_release, "MAX_WEB_EXPANDED_BYTES", expanded_size):
            package_release.package_web(self.build, exact, "v1", "a" * 40)
        self.assertEqual((exact / "web-v1.zip").stat().st_size, compressed_size)

        for limit_name, limit in (("MAX_WEB_ARCHIVE_BYTES", compressed_size - 1),
                                  ("MAX_WEB_EXPANDED_BYTES", expanded_size - 1)):
            with self.subTest(limit=limit_name):
                output = self.output / limit_name
                output.mkdir()
                previous = output / "web-v1.zip"
                previous.write_bytes(b"previous archive")
                with patch.object(package_release, "MAX_WEB_ARCHIVE_BYTES", compressed_size), \
                     patch.object(package_release, "MAX_WEB_EXPANDED_BYTES", expanded_size), \
                     patch.object(package_release, limit_name, limit):
                    with self.assertRaisesRegex(RuntimeError, "web release exceeds"):
                        package_release.package_web(self.build, output, "v1", "a" * 40)
                self.assertEqual(previous.read_bytes(), b"previous archive")
                self.assertEqual(list(output.iterdir()), [previous])

    def test_invalid_reproducible_epoch_leaves_existing_assets_alone(self):
        self.output.mkdir()
        existing = self.output / "unrelated.txt"
        existing.write_bytes(b"existing")
        with patch.dict(os.environ, {"SOURCE_DATE_EPOCH": "4294967296"}):
            with self.assertRaisesRegex(ValueError, "SOURCE_DATE_EPOCH"):
                package_release.package("linux", self.build, self.output, "v1")
            with self.assertRaisesRegex(ValueError, "SOURCE_DATE_EPOCH"):
                package_release.package_web(self.build, self.output, "v1", "a" * 40)
        self.assertEqual(list(self.output.iterdir()), [existing])
        self.assertEqual(existing.read_bytes(), b"existing")


class DocumentationAssetsTests(unittest.TestCase):
    def test_release_guides_and_translation_archives(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            source = root / "docs/user"
            source.mkdir(parents=True)
            output = root / "dist"
            english = ["README.md", "USAGE.md", "guide.md", "run-report.md"]
            for name in english:
                ((root if name == "README.md" else source) / name).write_bytes(name.encode())
            archives = {
                "README.translations.zip": ["pt-BR/README.md", "tr/README.md"],
                "USAGE.translations.zip": ["tr/USAGE.md", "tr/run-report.md"],
                "guide.translations.zip": ["ru/guide.md", "tr/guide.md"],
            }
            for members in archives.values():
                for member in members:
                    document = root / "docs/translations" / member
                    document.parent.mkdir(parents=True, exist_ok=True)
                    document.write_bytes(member.encode())
            with patch.object(package_release, "ROOT", root):
                package_release.collect_docs(source, output)
                self.assertEqual({p.name for p in output.iterdir()}, set(english) | set(archives))
                for name in english:
                    self.assertEqual((output / name).read_bytes(), name.encode())
                for name, members in archives.items():
                    with zipfile.ZipFile(output / name) as archive:
                        self.assertEqual(archive.namelist(), members)
                        for member in members:
                            self.assertEqual(archive.read(member), member.encode())
                conflict = root / "conflict"
                conflict.mkdir()
                (conflict / "usage.translations.zip").write_bytes(b"existing")
                with self.assertRaisesRegex(RuntimeError, "Duplicate release asset name"):
                    package_release.collect_docs(source, conflict)
                self.assertEqual([p.read_bytes() for p in conflict.iterdir()], [b"existing"])

    def test_source_copy_failure_does_not_publish_partial_documents(self):
        for existing, failing in ((False, "A.md"), (False, "B.md"), (True, "A.md"), (True, "B.md")):
            with self.subTest(existing=existing, failing=failing), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source, output = root / "source", root / "assets"
                source.mkdir()
                (source / "A.md").write_bytes(b"first document")
                (source / "B.md").write_bytes(b"second document")
                expected = {}
                if existing:
                    output.mkdir()
                    (output / "existing.zip").write_bytes(b"existing asset")
                    expected["existing.zip"] = b"existing asset"
                real_copy = package_release.shutil.copy2

                def fail_copy(source_path, destination, *args, **kwargs):
                    if Path(source_path).name == failing:
                        Path(destination).write_bytes(b"partial document")
                        raise OSError("simulated source read failure")
                    return real_copy(source_path, destination, *args, **kwargs)

                with patch.object(package_release.shutil, "copy2", side_effect=fail_copy):
                    with self.assertRaisesRegex(OSError, "simulated source read failure"):
                        package_release.collect_docs(source, output)
                self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, expected)
                self.assertEqual((source / "A.md").read_bytes(), b"first document")
                self.assertEqual((source / "B.md").read_bytes(), b"second document")
                package_release.collect_docs(source, output)
                expected.update({"A.md": b"first document", "B.md": b"second document"})
                self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, expected)

    def test_document_promotion_failure_restores_output_and_allows_retry(self):
        for failing in ("A.md", "B.md", "C.md"):
            for after_rename in (False, True):
                for readonly in (False, True):
                    for kind in (OSError, KeyboardInterrupt):
                        with self.subTest(failing=failing, after_rename=after_rename, readonly=readonly, exception=kind.__name__), tempfile.TemporaryDirectory() as directory:
                            root = Path(directory)
                            source, output = root / "docs", root / "assets"
                            source.mkdir()
                            output.mkdir()
                            unrelated = output / "existing.zip"
                            unrelated.write_bytes(b"unrelated asset")
                            for index, name in enumerate(("A.md", "B.md", "C.md")):
                                document = source / name
                                document.write_text(name, encoding="utf-8")
                                os.utime(document, ns=(1_600_000_000_000_000_000 + index, 1_600_000_000_000_000_000 + index))
                                if readonly:
                                    document.chmod(stat.S_IREAD)

                            def snapshot(path):
                                return path.read_bytes(), stat.S_IMODE(path.stat().st_mode), path.stat().st_mtime_ns

                            expected = {path.name: snapshot(path) for path in source.iterdir()}
                            original_asset = snapshot(unrelated)
                            real_replace = Path.replace
                            failure = kind("document promotion failed")
                            restored = {}

                            def replace(path, destination):
                                destination = Path(destination)
                                if destination == output / failing:
                                    if after_rename:
                                        real_replace(path, destination)
                                    raise failure
                                result = real_replace(path, destination)
                                if path.parent == output and destination.parent.name.startswith(".docs-"):
                                    restored[destination.name] = snapshot(destination)
                                return result

                            with patch.object(Path, "replace", replace), self.assertRaises(kind) as caught:
                                package_release.collect_docs(source, output)
                            self.assertIs(caught.exception, failure)
                            self.assertEqual({path.name for path in output.iterdir()}, {unrelated.name})
                            self.assertEqual(snapshot(unrelated), original_asset)
                            self.assertEqual({path.name: snapshot(path) for path in source.iterdir()}, expected)
                            promoted = [name for name in sorted(expected) if name < failing or after_rename and name == failing]
                            self.assertEqual(restored, {name: expected[name] for name in promoted})
                            package_release.collect_docs(source, output)
                            self.assertEqual({name: snapshot(output / name) for name in expected}, expected)
                            self.assertEqual(snapshot(unrelated), original_asset)

    def test_failed_document_rollback_reports_remaining_paths_and_recovers_other_docs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "docs", root / "assets"
            source.mkdir()
            output.mkdir()
            unrelated = output / "existing.zip"
            unrelated.write_bytes(b"unrelated asset")
            for name in ("A.md", "B.md", "C.md"):
                document = source / name
                document.write_text(name, encoding="utf-8")
                document.chmod(stat.S_IREAD)
            real_replace = Path.replace
            restored = []

            def replace(path, destination):
                destination = Path(destination)
                if destination == output / "C.md":
                    raise OSError("last promotion failed")
                if path == output / "B.md":
                    raise OSError("B rollback blocked")
                result = real_replace(path, destination)
                if path == output / "A.md":
                    restored.append(destination)
                return result

            with patch.object(Path, "replace", replace):
                try:
                    package_release.collect_docs(source, output)
                except (OSError, RuntimeError) as error:
                    observed = error
                else:
                    self.fail("promotion unexpectedly succeeded")
            self.assertIsInstance(observed, RuntimeError)
            self.assertIn("last promotion failed", str(observed))
            self.assertIn("B rollback blocked", str(observed))
            self.assertIn(str(output / "B.md"), str(observed))
            self.assertIn("require recovery", str(observed))
            self.assertEqual([path.name for path in restored], ["A.md"])
            self.assertEqual({path.name for path in output.iterdir()}, {"existing.zip", "B.md"})
            self.assertEqual(unrelated.read_bytes(), b"unrelated asset")
            self.assertEqual({path.name: path.read_text(encoding="utf-8") for path in source.iterdir()}, {name: name for name in ("A.md", "B.md", "C.md")})
            (output / "B.md").chmod(stat.S_IREAD | stat.S_IWRITE)
            (output / "B.md").unlink()
            package_release.collect_docs(source, output)
            self.assertEqual({path.name for path in output.iterdir()}, {"existing.zip", "A.md", "B.md", "C.md"})

    def test_document_promotion_cli_failure_preserves_assets_and_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "anchor").mkdir()
            source, output = root / "anchor" / ".." / "docs", root / "anchor" / ".." / "assets"
            source.mkdir()
            output.mkdir()
            (output / "existing.zip").write_bytes(b"unrelated asset")
            for name in ("A.md", "B.md"):
                (source / name).write_text(name, encoding="utf-8")
            promoted_output = package_release.resolve_release_path(output)
            injected = []
            real_replace = Path.replace

            def replace(path, destination):
                if Path(destination) == promoted_output / "B.md":
                    self.assertEqual((promoted_output / "A.md").read_bytes(), b"A.md")
                    self.assertEqual(path.read_bytes(), b"B.md")
                    injected.append(path.name)
                    raise OSError("document promotion blocked")
                return real_replace(path, destination)

            stdout, stderr = io.StringIO(), io.StringIO()
            with patch.object(Path, "replace", replace), contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as caught:
                package_release.main(["--docs", str(source), "--output", str(output)])
            self.assertEqual(injected, ["B.md"])
            self.assertEqual(caught.exception.code, 2)
            self.assertEqual(stdout.getvalue(), "")
            self.assertIn("document promotion blocked", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()}, {"existing.zip": b"unrelated asset"})
            self.assertEqual(package_release.main(["--docs", str(source), "--output", str(output)]), 0)
            self.assertEqual({path.name for path in output.iterdir()}, {"existing.zip", "A.md", "B.md"})

    def test_readonly_source_metadata_survives_staging(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "source", root / "assets"
            source.mkdir()
            document = source / "Readonly.md"
            document.write_bytes(b"readonly documentation")
            document.chmod(stat.S_IREAD)
            try:
                package_release.collect_docs(source, output)
                published = output / document.name
                self.assertEqual(published.read_bytes(), document.read_bytes())
                self.assertEqual(stat.S_IMODE(published.stat().st_mode), stat.S_IMODE(document.stat().st_mode))
                self.assertEqual(published.stat().st_mtime_ns, document.stat().st_mtime_ns)
                self.assertEqual({path.name for path in output.iterdir()}, {document.name})
            finally:
                document.chmod(stat.S_IREAD | stat.S_IWRITE)
                if (output / document.name).exists():
                    (output / document.name).chmod(stat.S_IREAD | stat.S_IWRITE)

    def test_source_not_directory_raises_runtime_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(RuntimeError, "not a directory"):
                package_release.collect_docs(Path(tmp) / "nonexistent", Path(tmp) / "assets")

    def test_unique_nested_documents_are_flattened(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            (source / "nested").mkdir(parents=True)
            (source / "A.md").write_text("A", encoding="utf-8")
            (source / "nested/B.md").write_text("B", encoding="utf-8")
            output = Path(tmp) / "assets"
            package_release.collect_docs(source, output)
            self.assertEqual({file.name: file.read_text(encoding="utf-8") for file in output.iterdir()}, {"A.md": "A", "B.md": "B"})

    def test_existing_case_collision_preserves_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            source.mkdir()
            (source / "guide.md").write_text("new guide", encoding="utf-8")
            output = Path(tmp) / "assets"
            output.mkdir()
            (output / "Guide.md").write_text("old guide", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "Duplicate release asset"):
                package_release.collect_docs(source, output)
            self.assertEqual([file.name for file in output.iterdir()], ["Guide.md"])
            self.assertEqual((output / "Guide.md").read_text(encoding="utf-8"), "old guide")

    def test_markdown_directory_is_ignored(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            source.mkdir()
            (source / "A.md").write_text("A", encoding="utf-8")
            (source / "Z.md").mkdir()
            output = Path(tmp) / "assets"
            package_release.collect_docs(source, output)
            self.assertEqual([file.name for file in output.iterdir()], ["A.md"])
            self.assertEqual((output / "A.md").read_text(encoding="utf-8"), "A")

    def test_case_colliding_assets_fail_before_copying(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            (source / "one").mkdir(parents=True)
            (source / "two").mkdir()
            (source / "one/Guide.md").write_text("one", encoding="utf-8")
            (source / "two/guide.md").write_text("two", encoding="utf-8")
            output = Path(tmp) / "assets"
            with self.assertRaisesRegex(RuntimeError, "Duplicate release asset"):
                package_release.collect_docs(source, output)
            self.assertFalse(output.exists())

    def test_dangling_asset_symlink_is_not_followed(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            source.mkdir()
            (source / "Guide.md").write_text("guide", encoding="utf-8")
            output = Path(tmp) / "assets"
            output.mkdir()
            target = Path(tmp) / "outside.md"
            try:
                (output / "Guide.md").symlink_to(target)
            except (OSError, NotImplementedError) as error:
                self.skipTest(str(error))
            with self.assertRaisesRegex(RuntimeError, "Duplicate release asset"):
                package_release.collect_docs(source, output)
            self.assertFalse(target.exists())
            self.assertTrue((output / "Guide.md").is_symlink())


class ReleaseAssetsTests(unittest.TestCase):
    def test_failed_tar_creation_preserves_existing_release_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            (source / "core/libs/prx/libc").mkdir(parents=True)
            (source / "LICENSE").write_bytes(b"project license")
            (source / "3rdparty/mimalloc").mkdir(parents=True)
            (source / "3rdparty/mimalloc/LICENSE").write_bytes(b"allocator license")
            (source / "3rdparty/zstd").mkdir(parents=True)
            (source / "3rdparty/zstd/LICENSE").write_bytes(b"compression license")
            build = root / "build"
            (build / "core/libs/libs").mkdir(parents=True)
            (build / "core/libs/libs/libc.prx").write_bytes(b"new library")
            (build / "core/libs/libs/libmimalloc.so").write_bytes(b"new allocator")
            (build / "core/libs/libs/unpatched").mkdir()
            (build / "core/libs/libs/unpatched/libc.prx").write_bytes(b"original library")
            (build / "core/relinker").mkdir(parents=True)
            (build / "core/relinker/relinker").write_bytes(b"new executable")
            output = root / "assets"
            output.mkdir()
            names = ["prx-linux-v1.zip", "prx-linux-v1.tar.gz", "prx-linux-unpatched-v1.zip", "prx-linux-unpatched-v1.tar.gz", "relinker-v1"]
            for name in names:
                (output / name).write_bytes(b"old " + name.encode())
            with working_directory(source), patch.object(package_release, "ROOT", source), \
                    patch.object(package_release.tarfile, "open", side_effect=OSError("disk full")), \
                    self.assertRaisesRegex(OSError, "disk full"):
                package_release.package("linux", build, output, "v1")
            self.assertEqual(sorted(file.name for file in output.iterdir()), sorted(names))
            for name in names:
                self.assertEqual((output / name).read_bytes(), b"old " + name.encode())


class ReleaseNoteDestinationsTests(unittest.TestCase):
    def test_directory_body_preserves_existing_full_notes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = root / "notes.json", root / "body", root / "full.md"
            source.write_text(json.dumps({"body": "new release notes"}), encoding="utf-8")
            body.mkdir()
            full.write_bytes(b"previous full notes")
            with self.assertRaises(OSError):
                prepare_release_notes.prepare_notes(source, body, full)
            self.assertEqual(full.read_bytes(), b"previous full notes")
            self.assertEqual(list(body.iterdir()), [])

    def test_symbolic_link_loop_preserves_existing_notes(self):
        for position in range(3):
            with self.subTest(position=position), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                paths = [root / name for name in ("notes.json", "body.md", "full.md")]
                paths[0].write_text(json.dumps({"body": "new release notes"}), encoding="utf-8")
                paths[1].write_bytes(b"previous body")
                paths[2].write_bytes(b"previous full notes")
                paths[position].unlink()
                try:
                    paths[position].symlink_to(paths[position].name)
                except (OSError, NotImplementedError) as error:
                    self.skipTest(str(error))
                previous = {path: path.read_bytes() for index, path in enumerate(paths) if index != position}
                result = subprocess.run([sys.executable, str(Path(prepare_release_notes.__file__)),
                                         "--input", str(paths[0]), "--body", str(paths[1]), "--full", str(paths[2])],
                                        capture_output=True, text=True, encoding="utf-8", timeout=30)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertTrue(paths[position].is_symlink())
                self.assertEqual({path: path.read_bytes() for path in previous}, previous)

    @unittest.skipUnless(os.name == "nt", "Windows read-only output semantics")
    def test_readonly_output_preserves_both_note_files(self):
        for target in ("body.md", "full.md"):
            with self.subTest(target=target), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source, body, full = root / "notes.json", root / "body.md", root / "full.md"
                source.write_text(json.dumps({"body": "new release notes"}), encoding="utf-8")
                body.write_bytes(b"previous body")
                full.write_bytes(b"previous full notes")
                readonly = root / target
                readonly.chmod(stat.S_IREAD)
                try:
                    with self.assertRaises(OSError):
                        prepare_release_notes.prepare_notes(source, body, full)
                    self.assertEqual(body.read_bytes(), b"previous body")
                    self.assertEqual(full.read_bytes(), b"previous full notes")
                finally:
                    readonly.chmod(stat.S_IREAD | stat.S_IWRITE)


class ReleaseNotesTests(unittest.TestCase):
    def test_oversized_final_body_preserves_input_and_outputs(self):
        remainder = "## New Contributors\n" + "x" * prepare_release_notes.BODY_LIMIT
        for notes in (remainder, "## What's Changed\n* Fix\n\n" + remainder):
            for existing in (False, True):
                with self.subTest(changes=notes != remainder, existing=existing), tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    source = root / "notes.json"
                    body = root / "body/body.md"
                    full = root / "full/release-notes.md"
                    source.write_text(json.dumps({"body": notes}), encoding="utf-8")
                    original = source.read_bytes()
                    if existing:
                        body.parent.mkdir()
                        full.parent.mkdir()
                        body.write_bytes(b"previous body")
                        full.write_bytes(b"previous full")
                    with self.assertRaisesRegex(ValueError, "exceeds 125000 characters"):
                        prepare_release_notes.prepare_notes(source, body, full)
                    self.assertEqual(source.read_bytes(), original)
                    if existing:
                        self.assertEqual(body.read_bytes(), b"previous body")
                        self.assertEqual(full.read_bytes(), b"previous full")
                    else:
                        self.assertFalse(body.parent.exists())
                        self.assertFalse(full.parent.exists())

    def test_final_body_at_character_limit_preserves_unicode_and_full_notes(self):
        for length in (prepare_release_notes.BODY_LIMIT - 1, prepare_release_notes.BODY_LIMIT):
            with self.subTest(length=length), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source, body, full = (root / name for name in ("notes.json", "body.md", "full.md"))
                prefix = "## New Contributors\n"
                expected = prefix + "\u00e9" * (length - len(prefix))
                notes = "## What's Changed\n* Fix\n\n" + expected
                source.write_text(json.dumps({"body": notes}), encoding="utf-8")
                prepare_release_notes.prepare_notes(source, body, full)
                self.assertEqual(body.read_bytes(), expected.encode("utf-8"))
                self.assertEqual(full.read_bytes(), notes.encode("utf-8"))

    def test_cli_rejects_oversized_final_body_without_writing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body.md", "full.md"))
            source.write_text(json.dumps({"body": "x" * (prepare_release_notes.BODY_LIMIT + 1)}), encoding="utf-8")
            body.write_bytes(b"previous body")
            full.write_bytes(b"previous full")
            result = subprocess.run([sys.executable, str(Path(prepare_release_notes.__file__)),
                                     "--input", str(source), "--body", str(body), "--full", str(full)],
                                    capture_output=True, text=True, encoding="utf-8")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("exceeds 125000 characters", result.stderr)
            self.assertEqual(body.read_bytes(), b"previous body")
            self.assertEqual(full.read_bytes(), b"previous full")

    def test_aliased_paths_preserve_input_and_existing_outputs(self):
        for pair in ((0, 1), (0, 2), (1, 2)):
            for alias in ("same", "symlink", "hardlink"):
                with self.subTest(pair=pair, alias=alias), tempfile.TemporaryDirectory() as directory:
                    paths = [Path(directory) / name for name in ("notes.json", "body.md", "full.md")]
                    paths[0].write_text(json.dumps({"body": "release notes"}), encoding="utf-8")
                    paths[1].write_bytes(b"previous body")
                    paths[2].write_bytes(b"previous full")
                    first, second = pair
                    paths[second].unlink()
                    if alias == "same":
                        paths[second] = paths[first]
                    elif alias == "symlink":
                        try:
                            paths[second].symlink_to(paths[first])
                        except OSError as error:
                            self.skipTest(str(error))
                    else:
                        os.link(paths[first], paths[second])
                    previous = [path.read_bytes() for path in paths]
                    with self.assertRaisesRegex(ValueError, "distinct files"):
                        prepare_release_notes.prepare_notes(*paths)
                    self.assertEqual([path.read_bytes() for path in paths], previous)

    @unittest.skipUnless(os.name == "nt", "Windows case-insensitive output paths")
    def test_missing_case_aliases_are_rejected_before_creating_outputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "notes.json"
            body, full = root / "output/Notes.md", root / "output/notes.md"
            notes = "Intro\n\n## What's Changed\n" + "- entry\n" * 20000 + "\n**Full Changelog**: link\n"
            source.write_text(json.dumps({"body": notes}), encoding="utf-8")
            original = source.read_bytes()
            with self.assertRaisesRegex(ValueError, "distinct files"):
                prepare_release_notes.prepare_notes(source, body, full)
            self.assertEqual(source.read_bytes(), original)
            self.assertFalse(body.parent.exists())

    @unittest.skipUnless(os.name == "nt", "Windows case-insensitive output paths")
    def test_cli_missing_case_aliases_preserve_input_in_write_and_check_modes(self):
        for flags in ([], ["--check"]):
            with self.subTest(flags=flags), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source = root / "notes.json"
                source.write_text(json.dumps({"body": "Release notes"}), encoding="utf-8")
                original = source.read_bytes()
                result = subprocess.run([sys.executable, str(Path(prepare_release_notes.__file__)),
                                         "--input", str(source), "--body", str(root / "output/Notes.md"),
                                         "--full", str(root / "output/notes.md"), *flags],
                                        capture_output=True, text=True, encoding="utf-8", timeout=10)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertIn("distinct files", result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertEqual(source.read_bytes(), original)
                self.assertFalse((root / "output").exists())

    def test_symlink_loop_output_is_reported_without_traceback(self):
        notes = json.dumps({"body": "release notes"})
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "notes.json"
            source.write_text(notes, encoding="utf-8")
            loop = root / "body.md"
            try:
                loop.symlink_to(loop.name)
            except (OSError, NotImplementedError) as error:
                self.skipTest(f"symbolic links unavailable: {error}")
            full = root / "full.md"
            with self.assertRaisesRegex(ValueError, r"symbolic link loop"):
                prepare_release_notes.prepare_notes(source, loop, full)
            result = subprocess.run(
                [sys.executable, str(Path(prepare_release_notes.__file__)),
                 "--input", str(source), "--body", str(loop), "--full", str(full)],
                capture_output=True, text=True, encoding="utf-8", timeout=20)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("symbolic link loop", result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")


    def test_short_notes_are_unchanged_including_unicode_at_limit(self):
        for notes in ("", "## What's Changed\n* Fix\n", "я" * 125000):
            self.assertEqual(prepare_release_notes.release_body(notes), notes)

    def test_only_changes_section_is_removed_from_long_notes(self):
        for newline in ("\n", "\r\n"):
            for tail in ("## New Contributors\n* @example\n\n**Full Changelog**: URL\n",
                         "**Full Changelog**: URL\n", ""):
                with self.subTest(newline=newline, tail=tail):
                    prefix = "Release introduction" + newline
                    tail = tail.replace("\n", newline)
                    notes = prefix + "## What's Changed" + newline + "* change\n" * 20000 + tail
                    self.assertEqual(prepare_release_notes.release_body(notes), prefix + tail)

    def test_oversized_remainder_is_not_shortened(self):
        remainder = "## New Contributors\n" + "x" * 125001
        notes = "## What's Changed\n* Fix\n\n" + remainder
        self.assertEqual(prepare_release_notes.release_body(notes), remainder)
        self.assertEqual(prepare_release_notes.release_body(remainder), remainder)

    def test_full_notes_are_preserved_in_asset(self):
        for notes in ("", "## What's Changed\n* Fix\n", "я" * 125000,
                      "## What's Changed\n" + "* Fix\n" * 25000 + "## New Contributors\n* @example\n"):
            with self.subTest(length=len(notes)), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                source = root / "notes.json"
                body = root / "body.md"
                full = root / "dist/release-notes.md"
                source.write_text(json.dumps({"body": notes}), encoding="utf-8")
                prepare_release_notes.prepare_notes(source, body, full)
                self.assertEqual(full.read_bytes(), notes.encode("utf-8"))
                self.assertEqual(body.read_bytes(), prepare_release_notes.release_body(notes).encode("utf-8"))


class ReleaseNotesEdgeCaseTests(unittest.TestCase):
    def test_non_string_body_raises_value_error(self):
        source = json.dumps({"body": 123})
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            source_path.write_text(source, encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "must be a string"):
                prepare_release_notes.prepare_notes(source_path, directory / "body.md", directory / "full.md")

    def test_main_with_valid_arguments(self):
        notes = "# Release v1.0.0\n\n## What's Changed\n\n* Fix a by @user in #1\n"
        source = json.dumps({"body": notes})
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            body_path = directory / "body.md"
            full_path = directory / "full.md"
            source_path.write_text(source, encoding="utf-8")
            arguments = [
                "prepare_release_notes.py",
                "--input", str(source_path),
                "--body", str(body_path),
                "--full", str(full_path),
            ]
            with contextlib.redirect_stdout(io.StringIO()):
                with patch.object(sys, "argv", arguments):
                    prepare_release_notes.main()
            self.assertEqual(full_path.read_text(encoding="utf-8"), notes)
            self.assertEqual(body_path.read_text(encoding="utf-8"), notes)

    def test_main_with_missing_arguments_exits_with_error(self):
        with contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                with patch.object(sys, "argv", ["prepare_release_notes.py"]):
                    prepare_release_notes.main()

    def test_creates_parent_directories(self):
        notes = "# Release v1.0.0\n"
        source = json.dumps({"body": notes})
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            source_path.write_text(source, encoding="utf-8")
            body_path = directory / "nested_body" / "body.md"
            full_path = directory / "nested_full" / "full.md"
            prepare_release_notes.prepare_notes(source_path, body_path, full_path)
            self.assertEqual(body_path.read_text(encoding="utf-8"), notes)
            self.assertEqual(full_path.read_text(encoding="utf-8"), notes)

    def test_prepare_notes_accepts_utf8_bom(self):
        notes = "# Release v1.0.0\n"
        source = "\ufeff" + json.dumps({"body": notes})
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            body_path = directory / "body.md"
            full_path = directory / "full.md"
            source_path.write_text(source, encoding="utf-8")
            prepare_release_notes.prepare_notes(source_path, body_path, full_path)
            self.assertEqual(body_path.read_text(encoding="utf-8"), notes)
            self.assertEqual(full_path.read_text(encoding="utf-8"), notes)

    def test_main_with_explicit_argv(self):
        notes = "# Release v1.0.0\n"
        source = json.dumps({"body": notes})
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            body_path = directory / "body.md"
            full_path = directory / "full.md"
            source_path.write_text(source, encoding="utf-8")
            result = prepare_release_notes.main(["--input", str(source_path), "--body", str(body_path), "--full", str(full_path)])
            self.assertEqual(result, 0)
            self.assertEqual(body_path.read_text(encoding="utf-8"), notes)
            self.assertEqual(full_path.read_text(encoding="utf-8"), notes)

    def test_main_reports_error_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            input_dir = directory / "input_dir"
            input_dir.mkdir()
            body_path = directory / "body.md"
            full_path = directory / "full.md"
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                prepare_release_notes.main(["--input", str(input_dir), "--body", str(body_path), "--full", str(full_path)])
            self.assertEqual(error.exception.code, 2)
            self.assertIn(input_dir.name, stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())

    def test_main_reports_error_for_unexpected_json_shapes(self):
        for shape in ("{}", "[]", "null"):
            with self.subTest(shape=shape):
                with tempfile.TemporaryDirectory() as directory:
                    directory = Path(directory)
                    source_path = directory / "source.json"
                    source_path.write_text(shape, encoding="utf-8")
                    body_path = directory / "body.md"
                    body_path.write_text("pre-existing body", encoding="utf-8")
                    full_path = directory / "full.md"
                    full_path.write_text("pre-existing full", encoding="utf-8")
                    stderr = io.StringIO()
                    with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                        prepare_release_notes.main(["--input", str(source_path), "--body", str(body_path), "--full", str(full_path)])
                    self.assertEqual(error.exception.code, 2)
                    self.assertIn("must be a JSON object with a body field", stderr.getvalue())
                    self.assertNotIn("Traceback", stderr.getvalue())
                    self.assertEqual(body_path.read_text(encoding="utf-8"), "pre-existing body")
                    self.assertEqual(full_path.read_text(encoding="utf-8"), "pre-existing full")

    def test_main_reports_error_for_json_recursion(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            source_path = directory / "source.json"
            source_path.write_text(json.dumps({"body": "notes"}), encoding="utf-8")
            body_path = directory / "body.md"
            body_path.write_text("pre-existing body", encoding="utf-8")
            full_path = directory / "full.md"
            full_path.write_text("pre-existing full", encoding="utf-8")
            stderr = io.StringIO()
            with patch.object(prepare_release_notes.json, "loads", side_effect=RecursionError("decoder recursion")):
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                    prepare_release_notes.main(["--input", str(source_path), "--body", str(body_path), "--full", str(full_path)])
            self.assertEqual(error.exception.code, 2)
            self.assertIn("response is too deeply nested", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertEqual(body_path.read_text(encoding="utf-8"), "pre-existing body")
            self.assertEqual(full_path.read_text(encoding="utf-8"), "pre-existing full")

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, s):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with patch.object(prepare_release_notes.sys, "stdout", out), patch.object(prepare_release_notes.sys, "stderr", err):
            with tempfile.TemporaryDirectory() as directory:
                directory = Path(directory)
                source_path = directory / "source.json"
                body_path = directory / "body.md"
                full_path = directory / "full.md"
                source_path.write_text(json.dumps({"body": "notes"}), encoding="utf-8")
                result = prepare_release_notes.main(["--input", str(source_path), "--body", str(body_path), "--full", str(full_path)])
                self.assertEqual(result, 0)
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")

    def test_body_over_limit_without_whats_changed_is_returned_unchanged(self):
        notes = "# Release\n\n## Details\n\n" + "x" * (prepare_release_notes.BODY_LIMIT + 1)
        result = prepare_release_notes.release_body(notes)
        self.assertEqual(result, notes)

    def test_body_over_limit_preserves_full_changelog_link(self):
        notes = (
            "## What's Changed\n"
            "* Fix a by @user in #1\n\n"
            "**Full Changelog**: https://github.com/example/compare/v0.9.0...v1.0.0\n"
        )
        result = prepare_release_notes.release_body(notes + "x" * (prepare_release_notes.BODY_LIMIT + 1))
        self.assertNotIn("What's Changed", result)
        self.assertIn("Full Changelog", result)


class ReleaseMainTests(unittest.TestCase):
    def test_main_with_docs_arguments(self):
        with tempfile.TemporaryDirectory() as tmp:
            docs = Path(tmp) / "docs"
            docs.mkdir()
            (docs / "guide.md").write_text("# Guide", encoding="utf-8")
            output = Path(tmp) / "out"
            result = package_release.main(["--docs", str(docs), "--output", str(output)])
            self.assertEqual(result, 0)
            self.assertEqual((output / "guide.md").read_text(encoding="utf-8"), "# Guide")

    def test_release_docs_link_to_published_revision(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            docs = root / "docs/user"
            docs.mkdir(parents=True)
            (root / "core").mkdir()
            (root / "README.md").write_text("# Project", encoding="utf-8")
            translation = root / "docs/translations/tr/README.md"
            translation.parent.mkdir(parents=True)
            translation.write_text("[English](../../../README.md)", encoding="utf-8")
            (root / ".gitmodules").write_text(
                '[submodule "vendor.example"]\n'
                'path = "3rdparty/example" # release submodule path\n'
                'url = "https://github.com/vendor/example.git" ; upstream repository\n',
                encoding="utf-8",
            )
            pinned = "a" * 40
            (docs / "guide.md").write_text(
                "[English](../../README.md) [Usage](usage.md#run) [Source](../../core)\n"
                "[Vendor](../../3rdparty/example)\n"
                "[Vendor file](../../3rdparty/example/README.md?plain=1#usage)\n"
                '[Nested](../../notes(v1(test)).md#usage "Release notes")\n'
                "[Bare]( usage.md#run ) [Angle]( \t<usage.md#run> )\n"
                "[Wrapped](\n\tusage.md#run)\n"
                "[Here](#run) [External](https://example.com) `[Example](usage.md)`\n"
                "[Literal](`code` usage.md)\n"
                "[Blank line](\n\nusage.md)\n",
                encoding="utf-8",
            )
            (docs / "usage.md").write_text("# Run", encoding="utf-8")
            (root / "core/entry.txt").touch()
            (root / "notes(v1(test)).md").touch()
            output = root / "out"
            git = ["git", "-C", str(root), "-c", "user.name=Test", "-c", "user.email=test@example.com"]
            subprocess.run([*git, "init", "--quiet"], check=True)
            subprocess.run([*git, "add", "."], check=True)
            subprocess.run([*git, "update-index", "--add", "--cacheinfo", f"160000,{pinned},3rdparty/example"], check=True)
            subprocess.run([*git, "commit", "--quiet", "-m", "release"], check=True)
            revision = subprocess.check_output([*git, "rev-parse", "HEAD"], text=True).strip()
            subprocess.run([*git, "sparse-checkout", "set", "--cone", "docs/user", "docs/translations"], check=True)
            self.assertFalse((root / "core").exists())
            with patch.object(package_release, "ROOT", root.resolve()), patch.dict(os.environ, {"GITHUB_REPOSITORY": "owner/fork"}):
                self.assertEqual(package_release.main(["--docs", str(docs), "--output", str(output), "--revision", revision]), 0)
            github = f"https://github.com/owner/fork"
            with zipfile.ZipFile(output / "README.translations.zip") as archive:
                self.assertEqual(archive.read("tr/README.md").decode(), f"[English]({github}/blob/{revision}/README.md)")
            expected = [
                f"[English]({github}/blob/{revision}/README.md) "
                f"[Usage]({github}/blob/{revision}/docs/user/usage.md#run) "
                f"[Source]({github}/tree/{revision}/core)\n",
                f"[Vendor](https://github.com/vendor/example/tree/{pinned})\n",
                f"[Vendor file](https://github.com/vendor/example/tree/{pinned}/README.md?plain=1#usage)\n",
                f'[Nested]({github}/blob/{revision}/notes%28v1%28test%29%29.md#usage "Release notes")\n',
                f"[Bare]( {github}/blob/{revision}/docs/user/usage.md#run ) "
                f"[Angle]( \t<{github}/blob/{revision}/docs/user/usage.md#run> )\n",
                "[Wrapped](\n",
                f"\t{github}/blob/{revision}/docs/user/usage.md#run)\n",
                "[Here](#run) [External](https://example.com) `[Example](usage.md)`\n",
                "[Literal](`code` usage.md)\n",
                "[Blank line](\n",
                "\n",
                "usage.md)\n",
            ]
            actual = (output / "guide.md").read_text(encoding="utf-8").splitlines(keepends=True)
            self.assertEqual(actual, expected)

    def test_release_docs_rejects_revision_from_another_checkout_commit(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            docs = root / "docs"
            docs.mkdir()
            (docs / "guide.md").write_text("# Guide\n", encoding="utf-8")
            git = ["git", "-C", str(root), "-c", "user.name=Test", "-c", "user.email=test@example.com"]
            subprocess.run([*git, "init", "--quiet"], check=True)
            subprocess.run([*git, "add", "docs"], check=True)
            subprocess.run([*git, "commit", "--quiet", "-m", "original guide"], check=True)
            revision = subprocess.check_output([*git, "rev-parse", "HEAD"], text=True).strip()
            (docs / "guide.md").write_text("[Usage](usage.md)\n", encoding="utf-8")
            (docs / "usage.md").write_text("# Usage\n", encoding="utf-8")
            subprocess.run([*git, "add", "docs"], check=True)
            subprocess.run([*git, "commit", "--quiet", "-m", "link to usage"], check=True)
            output = root / "out"
            stderr = io.StringIO()
            with patch.object(package_release, "ROOT", root), contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                package_release.main(["--docs", str(docs), "--output", str(output), "--revision", revision])
            self.assertEqual(error.exception.code, 2)
            self.assertIn("must match the checkout's HEAD", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_main_reports_packaging_error_via_parser_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "out"
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                package_release.main(["--docs", str(Path(tmp) / "nonexistent"), "--output", str(output)])
            self.assertEqual(error.exception.code, 2)
            self.assertIn("not a directory", stderr.getvalue())

    def test_main_reports_symbolic_link_loop_on_output_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            docs = root / "docs"
            docs.mkdir()
            (docs / "guide.md").write_text("# Guide", encoding="utf-8")
            output = root / "assets"
            try:
                output.symlink_to("assets")
            except (OSError, NotImplementedError) as error:
                self.skipTest(str(error))
            result = subprocess.run([sys.executable, str(Path(package_release.__file__)),
                                     "--docs", str(docs), "--output", str(output)],
                                    capture_output=True, text=True, encoding="utf-8", timeout=30)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertIn("symbolic link loop", result.stderr)
            self.assertFalse((root / "assets.md").exists())

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

        out, err = Stream(), Stream()
        with patch.object(package_release.sys, "stdout", out), patch.object(package_release.sys, "stderr", err):
            with tempfile.TemporaryDirectory() as tmp:
                docs = Path(tmp) / "docs"
                docs.mkdir()
                (docs / "doc.md").write_text("text", encoding="utf-8")
                package_release.main(["--docs", str(docs), "--output", str(Path(tmp) / "out")])
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")



class ReleaseNotesStagingTests(unittest.TestCase):
    def test_partial_write_to_either_output_preserves_both_old_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body", "full"))
            source.write_text(json.dumps({"body": "new notes"}), encoding="utf-8")
            original_open = Path.open
            for fail_at in (1, 2):
                body.write_bytes(b"old body")
                full.write_bytes(b"old full")
                writes = 0

                class PartialWriter:
                    def __init__(self, stream):
                        self.stream = stream

                    def __enter__(self):
                        self.stream.__enter__()
                        return self

                    def __exit__(self, *args):
                        return self.stream.__exit__(*args)

                    def write(self, data):
                        self.stream.write(data[:3])
                        raise OSError("injected partial write")

                def opening(path, mode="r", *args, **kwargs):
                    nonlocal writes
                    stream = original_open(path, mode, *args, **kwargs)
                    if "w" in mode or "x" in mode:
                        writes += 1
                        if writes == fail_at:
                            return PartialWriter(stream)
                    return stream

                with patch.object(Path, "open", opening), self.assertRaisesRegex(OSError, "injected partial write"):
                    prepare_release_notes.prepare_notes(source, body, full)
                self.assertEqual(body.read_bytes(), b"old body")
                self.assertEqual(full.read_bytes(), b"old full")
                self.assertEqual(list(root.glob(".release-notes-*")), [])
                prepare_release_notes.prepare_notes(source, body, full)
                self.assertEqual(body.read_bytes(), b"new notes")
                self.assertEqual(full.read_bytes(), b"new notes")

    @unittest.skipIf(os.name == "nt", "requires POSIX file size limits")
    def test_real_file_size_limit_preserves_outputs_and_removes_staging(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body", "full"))
            source.write_text(json.dumps({"body": "N" * 500}), encoding="utf-8")
            body.write_bytes(b"old body")
            full.write_bytes(b"old full")
            program = ("import resource,signal,sys\nfrom pathlib import Path\n"
                       "sys.path.insert(0,sys.argv[1])\nimport prepare_release_notes\n"
                       "resource.setrlimit(resource.RLIMIT_FSIZE,(64,64))\nsignal.signal(signal.SIGXFSZ,signal.SIG_IGN)\n"
                       "try: prepare_release_notes.prepare_notes(*(Path(p) for p in sys.argv[2:]))\nexcept OSError: sys.exit(2)\n")
            completed = subprocess.run([sys.executable, "-c", program, str(Path(prepare_release_notes.__file__).parent), str(source), str(body), str(full)], capture_output=True, timeout=10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual(body.read_bytes(), b"old body")
            self.assertEqual(full.read_bytes(), b"old full")
            self.assertEqual(list(root.glob(".release-notes-*")), [])

    @unittest.skipIf(os.name == "nt", "requires POSIX mode bits and umask")
    def test_existing_modes_and_new_file_umask_are_retained(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body", "full"))
            source.write_text(json.dumps({"body": "new"}), encoding="utf-8")
            body.write_bytes(b"old")
            body.chmod(0o640)
            old_mask = os.umask(0o027)
            try:
                prepare_release_notes.prepare_notes(source, body, full)
            finally:
                os.umask(old_mask)
            self.assertEqual(stat.S_IMODE(body.stat().st_mode), 0o640)
            self.assertEqual(stat.S_IMODE(full.stat().st_mode), 0o640)

    def test_output_symlink_is_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full, target = (root / name for name in ("notes.json", "body", "full", "target"))
            source.write_text(json.dumps({"body": "new"}), encoding="utf-8")
            target.write_bytes(b"old")
            try:
                full.symlink_to(target)
            except OSError as error:
                if getattr(error, "winerror", None) == 1314:
                    self.skipTest("needs symbolic-link creation privilege")
                raise
            prepare_release_notes.prepare_notes(source, body, full)
            self.assertTrue(full.is_symlink())
            self.assertEqual(target.read_bytes(), b"new")

    def test_promotion_failure_restores_both_destinations(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body", "full"))
            source.write_text(json.dumps({"body": "new"}), encoding="utf-8")
            body.write_bytes(b"old body")
            full.write_bytes(b"old full")
            original_replace = os.replace
            failed = []

            def replace(first, second):
                if second == body.resolve() and not failed:
                    failed.append(first)
                    raise OSError("second promotion failed")
                return original_replace(first, second)

            with patch.object(prepare_release_notes.os, "replace", replace), self.assertRaisesRegex(OSError, "second promotion failed"):
                prepare_release_notes.prepare_notes(source, body, full)
            self.assertEqual(len(failed), 1)
            self.assertEqual(body.read_bytes(), b"old body")
            self.assertEqual(full.read_bytes(), b"old full")
            self.assertEqual(list(root.glob(".release-notes-*")), [])

    def test_promotion_failure_with_new_outputs_leaves_neither_behind(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, body, full = (root / name for name in ("notes.json", "body", "full"))
            source.write_text(json.dumps({"body": "new"}), encoding="utf-8")
            original_replace = os.replace
            failed = []

            def replace(first, second):
                if second == body.resolve() and not failed:
                    failed.append(first)
                    raise OSError("second promotion failed")
                return original_replace(first, second)

            with patch.object(prepare_release_notes.os, "replace", replace), self.assertRaisesRegex(OSError, "second promotion failed"):
                prepare_release_notes.prepare_notes(source, body, full)
            self.assertEqual(len(failed), 1)
            self.assertFalse(body.exists())
            self.assertFalse(full.exists())
            self.assertEqual(list(root.glob(".release-notes-*")), [])

class NativeAuxiliaryRuntimesTests(unittest.TestCase):
    def runtimes(self, platform, sanitizer=False, tracy=()):
        with patch.object(package_release, "cmake_option", return_value=sanitizer), \
                patch.object(package_release, "tracy_runtime", return_value=list(tracy)):
            return package_release.native_auxiliary_runtimes(platform, Path("build"))

    def test_each_platform_names_its_mimalloc_runtime(self):
        base = Path("build") / "core/libs/libs"
        self.assertEqual(self.runtimes("linux"), [base / "libmimalloc.so"])
        self.assertEqual(self.runtimes("windows"), [base / "mimalloc.dll", base / "mimalloc-redirect.dll"])
        self.assertEqual(self.runtimes("macos"), [base / "libmimalloc.dylib"])

    def test_sanitizer_builds_on_linux_drop_mimalloc(self):
        self.assertEqual(self.runtimes("linux", sanitizer=True), [])
        self.assertEqual(len(self.runtimes("windows", sanitizer=True)), 2)

    def test_tracy_runtime_is_appended(self):
        extra = Path("build") / "tracy.so"
        self.assertEqual(self.runtimes("linux", tracy=[extra])[-1], extra)
        self.assertEqual(self.runtimes("linux", sanitizer=True, tracy=[extra]), [extra])

    def test_unknown_platform_is_refused(self):
        with self.assertRaises(KeyError):
            self.runtimes("plan9")


class StalePrxInventoryTests(unittest.TestCase):
    def test_lists_only_unexpected_prx_files_and_keeps_sanitizer_exclusion_separate(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            libraries = []
            for name in ("libExpected.prx", "libOld.prx", "libSceAddressSanitizer.prx", "libOlder.prx"):
                path = root / name
                path.write_bytes(b"prx")
                libraries.append(path)
            self.assertEqual(package_release.stale_prx_files(
                libraries, {"libExpected.prx"}, {"libSceAddressSanitizer.prx"}),
                ["libOld.prx", "libOlder.prx"])

    def test_empty_stale_inventory_is_reported_as_empty(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "libExpected.prx"
            path.write_bytes(b"prx")
            self.assertEqual(package_release.stale_prx_files([path], {path.name}), [])


class WindowsImportLibraryNameTests(unittest.TestCase):
    def test_refuses_case_insensitive_archive_name_collisions(self):
        with self.assertRaisesRegex(RuntimeError, r"Sample\.a and sample\.a"):
            package_release.validate_windows_import_library_names(("Sample.a", "sample.a"))

    def test_accepts_distinct_archive_names_and_exact_repeats(self):
        package_release.validate_windows_import_library_names(("lib/a.a", "lib/b.a", "lib/a.a"))


if __name__ == "__main__":
    unittest.main()
