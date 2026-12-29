import contextlib
import io
import json
import locale
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path, PureWindowsPath
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_dump
import unwrap_self

SELF = b"\x4f\x15\x3d\x1d" + b"\0" * 60
ELF = b"\x7fELF" + b"\0" * 12 + b"\x18\xfe" + b"\0" * 46
EXECUTABLE = b"\x7fELF" + b"\0" * 12 + b"\x10\xfe" + b"\0" * 46
PAYLOAD = b"\x7fELF" + b"\0" * 12 + b"\x03\x00" + b"\0" * 46
REFUSAL = "FAIL: Forbidden syscall instruction at code offset 0x52c7; it is a ps5-payload-dev SDK syscall stub"
NO_ENTRY_REFUSAL = "FAIL: Code analysis: no code entry points"


def fake_unwrap(source, destination, verbose=False):
    data = Path(source).read_bytes()
    if not data.startswith(SELF[:4]):
        raise unwrap_self.Refused("not a SELF container")
    Path(destination).parent.mkdir(parents=True, exist_ok=True)
    Path(destination).write_bytes(ELF + Path(source).name.encode())
    return len(data)


class AuditDumpTests(unittest.TestCase):
    def test_root_module_cannot_replace_the_staged_executable(self):
        names = ("eboot.elf", "EBOOT.ELF") if os.name == "nt" else ("eboot.elf",)
        for name in names:
            for contents in (ELF + b"different executable", SELF + b"different container"):
                with self.subTest(name=name, contents=contents[:4]):
                    self.module(name, contents)
                    source = self.root / "collision-source"
                    with self.assertRaisesRegex(unwrap_self.Refused, "staged executable"):
                        audit_dump.prepare(self.dump, source, log=lambda text: None)
                    self.assertFalse(source.exists())
                    self.assertEqual((self.dump / name).read_bytes(), contents)
                    (self.dump / name).unlink()

    def test_colliding_module_stops_before_conversion_or_audit(self):
        self.module("eboot.elf", ELF + b"different executable")
        with mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main") as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
        self.assertEqual(code, 2)
        self.assertIn("eboot.elf", errors)
        self.assertIn("staged executable", errors)
        convert.assert_not_called()
        audit.assert_not_called()

    def test_same_name_in_a_module_directory_does_not_replace_the_executable(self):
        self.module("sce_module/eboot.elf", ELF + b"module")
        source = self.root / "source"
        directories, extra = audit_dump.prepare(self.dump, source, log=lambda text: None)
        self.assertEqual((source / "eboot.elf").read_bytes(), ELF + b"eboot.bin")
        self.assertEqual((source / "sce_module/eboot.elf").read_bytes(), ELF + b"module")
        self.assertEqual(directories, [source / "sce_module"])
        self.assertEqual(extra, [])

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.dump = self.root / "app0"
        self.dump.mkdir()
        (self.dump / "eboot.bin").write_bytes(SELF)
        self.relinker = self.root / "relinker.exe"
        self.relinker.write_bytes(b"")
        patcher = mock.patch.object(unwrap_self, "unwrap", side_effect=fake_unwrap)
        patcher.start()
        self.addCleanup(patcher.stop)

    def tearDown(self):
        self.directory.cleanup()

    def module(self, relative, data=SELF):
        path = self.dump / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def test_empty_standard_module_directories_are_preserved(self):
        for name in audit_dump.STANDARD_DIRECTORIES:
            with self.subTest(name=name):
                dump = self.root / ("dump-" + name)
                (dump / name).mkdir(parents=True)
                (dump / "eboot.bin").write_bytes(SELF)
                source = self.root / ("source-" + name)
                directories, extra = audit_dump.prepare(dump, source, log=lambda text: None)
                self.assertTrue((source / name).is_dir())
                self.assertEqual((directories, extra), ([], []))

    def test_every_module_location_is_staged_and_the_extra_ones_become_module_dirs(self):
        self.module("sce_module/libc.prx")
        self.module("Media/Modules/Il2CppUserAssemblies.prx")
        self.module("Media/Plugins/PSNCore.prx", ELF)
        self.module("libfmod.prx")
        self.module("Media/Plugins/readme.txt", b"text")
        (self.dump / "sce_modules").mkdir()
        source = self.root / "work" / "source"
        directories, extra = audit_dump.prepare(self.dump, source, log=lambda text: None)
        self.assertTrue((source / "eboot.elf").read_bytes().startswith(ELF))
        self.assertTrue((source / "sce_module" / "libc.prx").read_bytes().endswith(b"libc.prx"))
        self.assertEqual((source / "Media/Plugins/PSNCore.prx").read_bytes(), ELF)
        self.assertTrue((source / "libfmod.prx").is_file())
        self.assertFalse((source / "Media/Plugins/readme.txt").exists())
        self.assertEqual(extra, ["Media/Modules", "Media/Plugins", "."])
        self.assertEqual(directories, [source / "sce_module", source / "Media/Modules", source / "Media/Plugins", source])

    def test_modules_with_other_names_are_staged_by_magic(self):
        locations = (*audit_dump.STANDARD_DIRECTORIES, *audit_dump.EXTRA_DIRECTORIES, ".")
        source = self.root / "source"
        messages = []
        for location in locations:
            self.module(Path(location) / "guest.bin", ELF)
            self.module(Path(location) / "guest.dat", SELF)
            self.module(Path(location) / "asset.bin", b"ordinary data")
        directories, extra = audit_dump.prepare(self.dump, source, log=messages.append)
        for location in locations:
            with self.subTest(location=location):
                self.assertEqual((source / location / "guest.bin").read_bytes(), ELF)
                self.assertEqual((source / location / "guest.dat").read_bytes(), ELF + b"guest.dat")
                self.assertFalse((source / location / "asset.bin").exists())
        self.assertFalse((source / "eboot.bin").exists())
        self.assertEqual(directories, [source / location for location in locations])
        self.assertEqual(extra, [*audit_dump.EXTRA_DIRECTORIES, "."])
        self.assertEqual(messages, ["staged eboot.bin and 12 modules"])

    def test_eboot_alias_is_not_staged_as_an_extra_module(self):
        alias = self.dump / "eboot-alias.bin"
        try:
            os.link(self.dump / "eboot.bin", alias)
        except OSError:
            self.skipTest("hard links unavailable")
        source = self.root / "source"
        messages = []
        directories, extra = audit_dump.prepare(self.dump, source, log=messages.append)
        self.assertFalse((source / alias.name).exists())
        self.assertEqual(directories, [])
        self.assertEqual(extra, [])
        self.assertEqual(messages, ["staged eboot.bin and 0 modules"])

    def test_executables_found_by_magic_are_skipped_with_a_message(self):
        self.module("eboot.bin.esbak", EXECUTABLE)
        self.module("sce_module/libc.prx")
        self.module("sce_module/launcher.bin", EXECUTABLE)
        source = self.root / "source"
        messages = []
        directories, extra = audit_dump.prepare(self.dump, source, log=messages.append)
        self.assertFalse((source / "eboot.bin.esbak").exists())
        self.assertFalse((source / "sce_module" / "launcher.bin").exists())
        self.assertTrue((source / "sce_module" / "libc.prx").is_file())
        self.assertEqual(directories, [source / "sce_module"])
        self.assertEqual(extra, [])
        self.assertEqual(messages, ["skipped launcher.bin: not a shared module (ELF type 0xfe10)",
                                    "skipped eboot.bin.esbak: not a shared module (ELF type 0xfe10)",
                                    "staged eboot.bin and 1 modules"])

    def test_a_self_found_by_its_header_that_cannot_be_unwrapped_is_skipped_with_a_message(self):
        self.module("eboot.bin.esbak", SELF[:8])
        self.module("sce_module/libc.prx")
        source = self.root / "source"
        messages = []

        def unwrap(source_path, destination, verbose=False):
            if Path(source_path).name == "eboot.bin.esbak":
                raise unwrap_self.Refused("file is smaller than the SELF header area")
            return fake_unwrap(source_path, destination, verbose)

        with mock.patch.object(unwrap_self, "unwrap", side_effect=unwrap):
            directories, extra = audit_dump.prepare(self.dump, source, log=messages.append)
        self.assertFalse((source / "eboot.bin.esbak").exists())
        self.assertTrue((source / "sce_module" / "libc.prx").is_file())
        self.assertEqual(directories, [source / "sce_module"])
        self.assertEqual(extra, [])
        self.assertEqual(messages, ["skipped eboot.bin.esbak: not a shared module "
                                    "(file is smaller than the SELF header area)",
                                    "staged eboot.bin and 1 modules"])

    def test_an_executable_with_a_module_suffix_still_reaches_the_relinker(self):
        self.module("sce_module/odd.prx", EXECUTABLE)
        source = self.root / "source"
        audit_dump.prepare(self.dump, source, log=lambda text: None)
        self.assertEqual((source / "sce_module" / "odd.prx").read_bytes(), EXECUTABLE)

    def test_a_module_that_is_neither_a_self_nor_an_elf_is_refused(self):
        self.module("sce_module/broken.prx", b"MZ" + b"\0" * 62)
        with self.assertRaises(unwrap_self.Refused):
            audit_dump.prepare(self.dump, self.root / "source", log=lambda text: None)

    def test_extended_module_suffixes_are_staged_at_every_module_location(self):
        locations = (*audit_dump.STANDARD_DIRECTORIES, *audit_dump.EXTRA_DIRECTORIES, ".")
        names = ("plain.prx", "shared.sprx", "user.suprx", "debug.debug_prx", "upper.SUPRX", "upper.DEBUG_PRX")
        staged = []
        for location in locations:
            for index, name in enumerate(names):
                relative = Path(location) / name
                self.module(relative, ELF if index % 2 else SELF)
                staged.append(relative)
            for name in ("backup.suprx.bak", "debug.debug_prx.txt"):
                self.module(Path(location) / name, b"not a module")
        original = {path: path.read_bytes() for path in self.dump.rglob("*") if path.is_file()}
        source = self.root / "source"
        directories, extra = audit_dump.prepare(self.dump, source, log=lambda text: None)
        for relative in staged:
            self.assertTrue((source / relative).read_bytes().startswith(ELF), str(relative))
        copied = {path.relative_to(source) for path in source.rglob("*") if path.is_file()}
        self.assertEqual(copied, {Path("eboot.elf"), *staged})
        self.assertEqual(directories, [source / location for location in locations])
        self.assertEqual(extra, [*audit_dump.EXTRA_DIRECTORIES, "."])
        self.assertEqual({path: path.read_bytes() for path in original}, original)

    def test_invalid_extended_modules_are_not_silently_skipped(self):
        for name in ("bad.suprx", "bad.debug_prx"):
            with self.subTest(name=name):
                self.module("sce_module/" + name, b"MZ" + b"\0" * 62)
                with self.assertRaises(unwrap_self.Refused):
                    audit_dump.prepare(self.dump, self.root / "source", log=lambda text: None)
                (self.dump / "sce_module" / name).unlink()

    def test_the_relinker_gets_the_registry_windows_and_module_dir_options(self):
        with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "", "")) as run:
            audit_dump.convert(self.relinker, self.root / "source", self.root / "out" / "app.exe", ["Media/Modules", "."], True)
        command = run.call_args.args[0]
        self.assertEqual(command[:3], [str(self.relinker), "--registry", "--windows"])
        self.assertEqual(command[3:7], ["--module-dir", "Media/Modules", "--module-dir", "."])
        self.assertEqual(command[7:], [str(self.root / "source" / "eboot.elf"), str(self.root / "out" / "app.exe")])

    def test_the_relinker_gets_the_requested_conversion_flags(self):
        flags = ["--function-symbol-roots", "--trap-sdk-syscall-stubs"]
        with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "", "")) as run:
            audit_dump.convert(self.relinker, self.root / "source", self.root / "out" / "app.exe", ["."], True, flags)
        command = run.call_args.args[0]
        self.assertEqual(command[:5], [str(self.relinker), "--registry", "--windows", "--trap-sdk-syscall-stubs", "--function-symbol-roots"])
        self.assertEqual(command[5:7], ["--module-dir", "."])

    def module_checking_relinker(self, commands):
        def relink(command, **options):
            commands.append(list(command))
            source, output = Path(command[-2]).parent, Path(command[-1]).parent
            located = "--module-dir" in command or any((source / name).exists() for name in audit_dump.STANDARD_DIRECTORIES)
            if not located and "--skip-sce-module" not in command:
                return subprocess.CompletedProcess(command, 2, "", f"FAIL: No guest module was found in: {source}. Use --skip-sce-module to disable guest module processing.\n")
            if located and "--skip-sce-module" in command:
                return subprocess.CompletedProcess(command, 2, "", "FAIL: --module-dir conflicts with --skip-sce-module\n")
            payload = source / "lapy.elf"
            if payload.exists():
                return subprocess.CompletedProcess(command, 2, "", f"{REFUSAL}\nInput: {payload}\n")
            (output / "app.registry.json").write_text("[]")
            return subprocess.CompletedProcess(command, 0, "", "")

        return relink

    def test_a_dump_without_modules_is_converted_without_module_processing(self):
        for windows in ((), ("--windows",)):
            with self.subTest(windows=windows):
                commands = []
                with mock.patch.object(subprocess, "run", side_effect=self.module_checking_relinker(commands)), \
                        mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
                    code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", *windows)
                self.assertEqual((code, errors), (0, ""))
                self.assertEqual([command.count("--skip-sce-module") for command in commands], [1])
                self.assertNotIn("--modules", audit.call_args.args[0])

    def test_module_processing_is_skipped_once_the_only_payload_is_refused(self):
        self.module("lapy.elf", PAYLOAD)
        commands = []
        with mock.patch.object(subprocess, "run", side_effect=self.module_checking_relinker(commands)), \
                mock.patch.object(audit_dump.import_audit, "main", return_value=0), contextlib.redirect_stdout(io.StringIO()):
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
        self.assertEqual((code, errors), (0, ""))
        self.assertEqual([command.count("--skip-sce-module") for command in commands], [0, 1])
        self.assertEqual([command.count("--module-dir") for command in commands], [1, 0])

    def test_module_processing_is_kept_for_every_standard_module_directory(self):
        for name in audit_dump.STANDARD_DIRECTORIES:
            with self.subTest(name=name):
                dump = self.root / ("dump-" + name)
                (dump / name).mkdir(parents=True)
                (dump / "eboot.bin").write_bytes(SELF)
                commands = []
                with mock.patch.object(subprocess, "run", side_effect=self.module_checking_relinker(commands)), \
                        mock.patch.object(audit_dump.import_audit, "main", return_value=0):
                    code, errors = self.run_main(dump, "--relinker", self.relinker, "--libs", "libs")
                self.assertEqual((code, errors), (0, ""))
                self.assertNotIn("--skip-sce-module", commands[0])

    def test_main_passes_only_the_conversion_flags_it_was_given(self):
        for arguments, expected in (([], []), (["--trap-sdk-syscall-stubs"], ["--trap-sdk-syscall-stubs"]),
                                    (["--function-symbol-roots"], ["--function-symbol-roots"]),
                                    (["--function-symbol-roots", "--trap-sdk-syscall-stubs"], ["--trap-sdk-syscall-stubs", "--function-symbol-roots"])):
            with self.subTest(arguments=arguments), \
                    mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 1, "", "FAIL: refused")) as convert:
                code, _ = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", *arguments)
                self.assertEqual(code, 2)
                self.assertEqual(list(convert.call_args.args[5]), expected)

    def test_to_intel_reaches_the_relinker_only_when_given(self):
        for extra, expected in (((), []), (("--to-intel",), ["--to-intel"])):
            with self.subTest(extra=extra):
                with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 1, "", "")) as run, \
                        mock.patch.object(audit_dump.import_audit, "main") as audit:
                    code, _ = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--windows", *extra,
                                            "--work", self.root / "work")
                self.assertEqual(code, 2)
                audit.assert_not_called()
                command = run.call_args.args[0]
                self.assertEqual(command[1:3 + len(expected)], ["--registry", "--windows", *expected])
                self.assertEqual(command.count("--to-intel"), len(expected))

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        self.module("sce_module/libc.prx")
        self.module("lapy.elf", PAYLOAD)
        work = self.root / "work"
        commands, relink = self.refusing(work, "lapy.elf")
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        stream = os.fdopen(write_fd, "w", encoding="utf-8")
        errors = io.StringIO()
        try:
            with mock.patch.object(subprocess, "run", side_effect=relink), \
                    mock.patch.object(audit_dump.import_audit, "main", return_value=0), \
                    mock.patch.object(sys, "stdout", stream), mock.patch.object(sys, "stderr", errors):
                code = audit_dump.main([str(self.dump), "--relinker", str(self.relinker), "--libs", "libs", "--work", str(work)])
            stream.close()
            self.assertEqual(code, 0)
            self.assertEqual(errors.getvalue(), "")
        finally:
            if not stream.closed:
                try:
                    stream.close()
                except OSError:
                    pass

    def run_main(self, *arguments):
        errors = io.StringIO()
        printed = io.StringIO()
        with contextlib.redirect_stderr(errors), contextlib.redirect_stdout(printed):
            code = audit_dump.main([str(argument) for argument in arguments])
        return code, errors.getvalue()

    def test_conversion_decodes_both_streams_as_utf8_under_a_legacy_locale(self):
        message = "module-\u754c-\U0001f3ae.prx"
        payload = message.encode("utf-8")
        child = f"import os; os.write(1, {payload!r}); os.write(2, {payload!r})"
        run = subprocess.run

        def relink(command, **options):
            return run([sys.executable, "-c", child], timeout=5, **options)

        with mock.patch.object(locale, "getpreferredencoding", return_value="cp1252"), \
                mock.patch.object(locale, "getencoding", return_value="cp1252", create=True), \
                mock.patch.object(subprocess, "run", side_effect=relink):
            result = audit_dump.convert(self.relinker, self.root / "source", self.root / "app.elf", [], False)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, message)
        self.assertEqual(result.stderr, message)

    def test_non_utf8_diagnostic_bytes_preserve_the_conversion_failure(self):
        payload = b"FAIL: native diagnostic \xff\n"
        run = subprocess.run
        for stream in (1, 2):
            with self.subTest(stream=stream):
                child = f"import os, sys; os.write({stream}, {payload!r}); sys.exit(3)"

                def relink(command, **options):
                    return run([sys.executable, "-c", child], timeout=5, **options)

                with mock.patch.object(locale, "getpreferredencoding", return_value="utf-8"), \
                        mock.patch.object(locale, "getencoding", return_value="utf-8", create=True), \
                        mock.patch.object(subprocess, "run", side_effect=relink), \
                        mock.patch.object(audit_dump.import_audit, "main") as audit:
                    code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
                self.assertEqual(code, 2)
                self.assertIn("relinker exited with 3", errors)
                self.assertIn("FAIL: native diagnostic \ufffd", errors)
                audit.assert_not_called()

    def test_the_audit_gets_every_registry_library_and_module_directory(self):
        self.module("sce_module/libc.prx")
        work = self.root / "work"

        def relink(command, **options):
            output = Path(command[-1]).parent
            (output / "app.registry.json").write_text("[]")
            (output / "app.libc.prx.guest.prx.registry.json").write_text("[]")
            (output / "app.libc.prx.guest.prx.needed.json").write_text("{}")
            return subprocess.CompletedProcess(command, 0, "", "")

        with mock.patch.object(subprocess, "run", side_effect=relink), mock.patch.object(audit_dump.import_audit, "main", return_value=1) as audit:
            code, _ = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs-a", "--libs", "libs-b", "--work", work, "--json", "report.json")
        self.assertEqual(code, 1)
        argv = audit.call_args.args[0]
        output = work / "output"
        self.assertEqual(argv[:2], [str(output / "app.libc.prx.guest.prx.registry.json"), str(output / "app.registry.json")])
        self.assertEqual(argv[2:], ["--libs", "libs-a", "--libs", "libs-b", "--modules", str(work / "source" / "sce_module"), "--json", "report.json"])

    def test_linux_converted_dependencies(self):
        from test_import_audit import build_sectionless_elf, exporting, write_registry

        libs, source, report = self.root / "libs", self.root / "src", self.root / "audit.json"
        libs.mkdir()
        source.mkdir()
        (libs / "host.prx").write_bytes(exporting("shared"))
        self.module("sce_module/Game.prx", exporting("9E8ipSX3c9g"))
        self.module("Media/Plugins/plugin.prx", build_sectionless_elf([], ["Game.prx"]))
        self.module("child.prx", build_sectionless_elf([], ["host.prx"]))

        def relink(relinker, source, executable, *args):
            output = executable.parent
            write_registry(output / "app.registry.json", [])
            write_registry(output / "app.plugin.prx.guest.prx.registry.json", [("shared", "Game.prx")])
            write_registry(output / "app.child.prx.guest.prx.registry.json", [])
            plugins = output / "app0/Media/Plugins"
            plugins.mkdir(parents=True)
            (output / "app0/Game.prx.guest.prx").write_bytes(exporting("9E8ipSX3c9g"))
            (plugins / "plugin.prx.guest.prx").write_bytes(build_sectionless_elf([], needed))
            (output / "app0/child.prx.guest.prx").write_bytes(build_sectionless_elf([], ["host.prx"]))
            return subprocess.CompletedProcess([], 0)

        for needed in (["$ORIGIN/../../child.prx.guest.prx"], []):
            with self.subTest(needed=needed), mock.patch.object(audit_dump, "convert", side_effect=relink), \
                    mock.patch.object(audit_dump.import_audit, "PRX", source):
                code, err = self.run_main(self.dump, "--relinker", self.relinker, "--libs", libs, "--json", report)
                self.assertEqual((code, err), (int(not needed), ""))
                data = json.loads(report.read_text())
                record, = data["imports"]
                self.assertEqual((record["references"], record["providers"], record["symbol_mismatch"]),
                                 (1, ["host.prx" if needed else "Game.prx"], not needed))
                self.assertEqual([s["nid"] for s in data["stops"] if s["nid"]], [] if needed else ["shared"])

    def test_windows_pairs_converted_exports_with_their_source_modules(self):
        self.module("sce_module/skipped.prx")
        self.module("Media/Plugins/skipped.prx")
        self.module("beside.prx")
        self.module("Media/Plugins/first.prx")
        self.module("Media/Plugins/second.prx")
        work = self.root / "work"
        output = work / "output"
        app = output / "app0"

        def relink(command, **options):
            (output / "app.registry.json").write_text("[]")
            for name in converted:
                path = app / (name + ".guest.prx")
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"MZ")
            return subprocess.CompletedProcess(command, 0, "", "")

        for converted in (["beside.prx", "Media/Plugins/first.prx", "Media/Plugins/second.prx"], []):
            with self.subTest(converted=converted), mock.patch.object(subprocess, "run", side_effect=relink), \
                    mock.patch.object(audit_dump.import_audit, "main", return_value=1) as audit:
                code, _ = self.run_main(self.dump, "--windows", "--relinker", self.relinker, "--libs", "libs", "--work", work)
                self.assertEqual(code, 1)
                argv = audit.call_args.args[0]
                self.assertEqual(argv[:3], [str(output / "app.registry.json"), "--libs", "libs"])
                directories = [Path(path) for path in argv[4::2]]
                self.assertEqual(argv[3::2], ["--modules"] * (4 if converted else 0))
                files = sorted(path.name for directory in directories for path in directory.iterdir() if path.is_file())
                originals = [Path(name).name for name in converted]
                self.assertEqual(files, sorted(originals + [name + ".guest.prx" for name in originals]))

    def refusing(self, work, name, diagnostic=REFUSAL):
        commands = []

        def relink(command, **options):
            commands.append(list(command))
            output = Path(command[-1]).parent
            (output / "app.libc.prx.guest.prx.registry.json").write_text("[]")
            refused = work / "source" / name
            if refused.exists():
                (output / "app.stale.registry.json").write_text("[]")
                return subprocess.CompletedProcess(command, 2, "", f"{diagnostic}\nInput: {refused}\n")
            (output / "app.registry.json").write_text("[]")
            return subprocess.CompletedProcess(command, 0, "", "")

        return commands, relink

    def run_refusing(self, work, name, diagnostic=REFUSAL):
        commands, relink = self.refusing(work, name, diagnostic)
        errors = io.StringIO()
        printed = io.StringIO()
        with mock.patch.object(subprocess, "run", side_effect=relink), \
                mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit, \
                contextlib.redirect_stderr(errors), contextlib.redirect_stdout(printed):
            code = audit_dump.main([str(self.dump), "--relinker", str(self.relinker), "--libs", "libs", "--work", str(work)])
        return code, commands, audit, printed.getvalue(), errors.getvalue()

    def test_a_payload_the_relinker_refuses_is_skipped_and_the_conversion_repeats(self):
        self.module("sce_module/libc.prx")
        self.module("lapy.elf", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "lapy.elf")
        self.assertEqual(code, 0)
        self.assertEqual(errors, "")
        self.assertEqual(len(commands), 2)
        self.assertEqual(commands[0][1:4], ["--registry", "--module-dir", "."])
        self.assertNotIn("--module-dir", commands[1])
        self.assertFalse((work / "source" / "lapy.elf").exists())
        self.assertIn("skipped lapy.elf: Forbidden syscall instruction at code offset 0x52c7; "
                      "it is a ps5-payload-dev SDK syscall stub", printed)
        output = work / "output"
        argv = audit.call_args.args[0]
        self.assertEqual(argv[:2], [str(output / "app.libc.prx.guest.prx.registry.json"), str(output / "app.registry.json")])
        self.assertEqual(argv[2:], ["--libs", "libs", "--modules", str(work / "source" / "sce_module")])

    def test_a_refused_payload_leaves_the_other_modules_beside_eboot_in_place(self):
        self.module("plugin.prx")
        self.module("lapy.elf", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "lapy.elf")
        self.assertEqual(code, 0)
        self.assertEqual(commands[1][1:4], ["--registry", "--module-dir", "."])
        self.assertTrue((work / "source" / "plugin.prx").is_file())
        self.assertIn("--modules", audit.call_args.args[0])

    def test_a_refused_module_with_a_module_suffix_still_fails(self):
        self.module("sce_module/odd.prx", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "sce_module/odd.prx")
        self.assertEqual(code, 2)
        self.assertEqual(len(commands), 1)
        self.assertIn("relinker exited with 2", errors)
        self.assertIn("Forbidden syscall instruction", errors)
        self.assertTrue((work / "source" / "sce_module" / "odd.prx").is_file())
        audit.assert_not_called()

    def test_another_refusal_of_a_file_found_by_its_header_still_fails(self):
        self.module("sce_module/libc.prx")
        self.module("lapy.elf", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "lapy.elf", "FAIL: Unsupported relocation type 99")
        self.assertEqual(code, 2)
        self.assertEqual(len(commands), 1)
        self.assertIn("Unsupported relocation type 99", errors)
        self.assertTrue((work / "source" / "lapy.elf").is_file())
        audit.assert_not_called()

    def test_a_forbidden_syscall_that_is_not_an_sdk_stub_still_fails(self):
        self.module("sce_module/libc.prx")
        self.module("lapy.elf", PAYLOAD)
        work = self.root / "work"
        refusal = "FAIL: Forbidden syscall instruction at code offset 0x1a0: syscall number 20"
        code, commands, audit, printed, errors = self.run_refusing(work, "lapy.elf", refusal)
        self.assertEqual(code, 2)
        self.assertEqual(len(commands), 1)
        self.assertIn("Forbidden syscall instruction at code offset 0x1a0: syscall number 20", errors)
        self.assertTrue((work / "source" / "lapy.elf").is_file())
        audit.assert_not_called()

    def test_a_file_found_by_its_header_with_no_code_entry_points_is_skipped(self):
        self.module("sce_module/libc.prx")
        self.module("disc-helper.elf", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "disc-helper.elf", NO_ENTRY_REFUSAL)
        self.assertEqual(code, 0)
        self.assertEqual(errors, "")
        self.assertEqual(len(commands), 2)
        self.assertNotIn("--module-dir", commands[1])
        self.assertFalse((work / "source" / "disc-helper.elf").exists())
        self.assertIn("skipped disc-helper.elf: Code analysis: no code entry points", printed)
        self.assertEqual(audit.call_args.args[0][2:], ["--libs", "libs", "--modules", str(work / "source" / "sce_module")])

    def test_a_module_with_a_module_suffix_and_no_code_entry_points_still_fails(self):
        self.module("sce_module/odd.prx", PAYLOAD)
        work = self.root / "work"
        code, commands, audit, printed, errors = self.run_refusing(work, "sce_module/odd.prx", NO_ENTRY_REFUSAL)
        self.assertEqual(code, 2)
        self.assertEqual(len(commands), 1)
        self.assertIn("Code analysis: no code entry points", errors)
        self.assertTrue((work / "source" / "sce_module" / "odd.prx").is_file())
        audit.assert_not_called()

    def test_the_modules_beside_eboot_are_audited_without_the_executable(self):
        self.module("sce_module/libc.prx")
        self.module("libfmod.prx")
        self.module("guest.bin", ELF)
        work = self.root / "work"
        commands = []

        def relink(command, **options):
            commands.append(command)
            (Path(command[-1]).parent / "app.registry.json").write_text("[]")
            return subprocess.CompletedProcess(command, 0, "", "")

        with mock.patch.object(subprocess, "run", side_effect=relink), mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
            code, _ = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(code, 0)
        source = work / "source"
        self.assertEqual(commands[0][-4:], ["--module-dir", ".", str(source / "eboot.elf"), str(work / "output" / "app.elf")])
        argv = audit.call_args.args[0]
        modules = [Path(argv[index + 1]) for index, option in enumerate(argv) if option == "--modules"]
        self.assertEqual(len(modules), 2)
        self.assertEqual(modules[0], source / "sce_module")
        self.assertEqual(modules[1].parent, source)
        self.assertEqual(sorted(path.name for path in modules[1].iterdir()), ["guest.bin", "libfmod.prx"])
        for name in ("guest.bin", "libfmod.prx"):
            self.assertEqual((modules[1] / name).read_bytes(), (source / name).read_bytes())
        self.assertTrue((source / "eboot.elf").is_file())

    def test_modules_beside_eboot_that_cannot_be_gathered_stop_before_the_audit(self):
        self.module("libfmod.prx")

        def relink(command, **options):
            (Path(command[-1]).parent / "app.registry.json").write_text("[]")
            return subprocess.CompletedProcess(command, 0, "", "")

        with mock.patch.object(subprocess, "run", side_effect=relink), \
                mock.patch.object(audit_dump.os, "link", side_effect=OSError("no links")), \
                mock.patch.object(audit_dump.shutil, "copyfile", side_effect=OSError("no copies")), \
                mock.patch.object(audit_dump.import_audit, "main") as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", self.root / "work")
        self.assertEqual(code, 2)
        self.assertIn("cannot gather the modules beside eboot.bin: no copies", errors)
        audit.assert_not_called()

    def test_a_reused_work_directory_does_not_audit_registries_left_by_an_earlier_run(self):
        work = self.root / "work"
        stale = work / "output" / "app.old.prx.guest.prx.registry.json"
        stale.parent.mkdir(parents=True)
        stale.write_text("[]")
        (work / "source" / "sce_module").mkdir(parents=True)
        (work / "source" / "sce_module" / "gone.prx").write_bytes(ELF)

        def relink(command, **options):
            (Path(command[-1]).parent / "app.registry.json").write_text("[]")
            return subprocess.CompletedProcess(command, 0, "", "")

        with mock.patch.object(subprocess, "run", side_effect=relink), mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
            code, _ = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(code, 0)
        self.assertEqual(audit.call_args.args[0][:2], [str(work / "output" / "app.registry.json"), "--libs"])
        self.assertFalse((work / "source" / "sce_module" / "gone.prx").exists())

    def test_an_undeletable_stale_registry_stops_before_conversion(self):
        work = self.root / "work"
        stale = work / "output" / "locked" / "stale.registry.json"
        stale.parent.mkdir(parents=True)
        stale.write_text("[]")
        real_rmtree = audit_dump.shutil.rmtree

        def rmtree(path, ignore_errors=False, **kwargs):
            if Path(path) == work / "output":
                if ignore_errors:
                    return None
                raise PermissionError(13, "Permission denied", str(stale))
            return real_rmtree(path, ignore_errors=ignore_errors, **kwargs)

        with mock.patch.object(audit_dump.shutil, "rmtree", side_effect=rmtree), mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(code, 2)
        self.assertIn("cannot empty", errors)
        self.assertIn(str(work / "output"), errors)
        convert.assert_not_called()
        audit.assert_not_called()
        self.assertTrue(stale.exists())

    def test_output_directory_creation_failure_stops_before_conversion(self):
        work = self.root / "work"
        original_mkdir = Path.mkdir

        def mkdir(path, *args, **kwargs):
            if path == work / "output":
                raise PermissionError("permission denied")
            return original_mkdir(path, *args, **kwargs)

        with mock.patch.object(Path, "mkdir", mkdir), mock.patch.object(audit_dump, "prepare") as prepare, \
                mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main") as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(code, 2)
        self.assertIn("cannot create", errors)
        self.assertIn(str(work / "output"), errors)
        self.assertIn("permission denied", errors)
        prepare.assert_not_called()
        convert.assert_not_called()
        audit.assert_not_called()
        self.assertEqual((self.dump / "eboot.bin").read_bytes(), SELF)

    @unittest.skipIf(os.name == "nt" or (hasattr(os, "geteuid") and os.geteuid() == 0), "needs POSIX permissions and a non-root user")
    def test_a_non_writable_stale_directory_stops_before_conversion(self):
        work = self.root / "work"
        locked = work / "output" / "locked"
        locked.mkdir(parents=True)
        (locked / "stale.registry.json").write_text("[]")
        locked.chmod(0o500)
        try:
            with mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
                code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
            self.assertEqual(code, 2)
            self.assertIn("cannot empty", errors)
            convert.assert_not_called()
            audit.assert_not_called()
        finally:
            locked.chmod(0o700)

    def test_a_generated_directory_that_survives_removal_stops_before_conversion(self):
        work = self.root / "work"
        (work / "source").mkdir(parents=True)
        with mock.patch.object(audit_dump.shutil, "rmtree"), mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(code, 2)
        self.assertIn("still exists", errors)
        convert.assert_not_called()
        audit.assert_not_called()

    def directory_link(self, target, link):
        link.parent.mkdir(parents=True, exist_ok=True)
        if os.name == "nt":
            result = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            link.symlink_to(target, target_is_directory=True)

    def test_work_cleanup_preserves_modules_in_outward_directory_links(self):
        for generated in ("source", "output"):
            for relative in audit_dump.STANDARD_DIRECTORIES + audit_dump.EXTRA_DIRECTORIES:
                with self.subTest(generated=generated, relative=relative):
                    work = self.root / "work"
                    target = work / generated / "shared"
                    target.mkdir(parents=True, exist_ok=True)
                    module = target / "libc.prx"
                    module.write_bytes(SELF)
                    link = self.dump / relative
                    self.directory_link(target, link)
                    try:
                        with mock.patch.object(audit_dump, "convert") as convert, mock.patch.object(audit_dump.import_audit, "main") as audit:
                            with self.assertRaises(SystemExit) as error:
                                self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
                        self.assertEqual(error.exception.code, 2)
                        self.assertEqual(module.read_bytes(), SELF)
                        convert.assert_not_called()
                        audit.assert_not_called()
                    finally:
                        link.rmdir() if os.name == "nt" else link.unlink()

    def test_work_cleanup_preserves_outward_module_file_links(self):
        for relative in ("eboot.bin", "original.prx", "sce_module/original.prx"):
            with self.subTest(relative=relative):
                work = self.root / "work"
                target = work / "output" / "original.prx"
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(SELF)
                link = self.dump / relative
                link.parent.mkdir(parents=True, exist_ok=True)
                link.unlink(missing_ok=True)
                try:
                    link.symlink_to(target)
                except OSError:
                    self.skipTest("symbolic links unavailable")
                try:
                    with self.assertRaises(SystemExit) as error:
                        self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
                    self.assertEqual(error.exception.code, 2)
                    self.assertEqual(target.read_bytes(), SELF)
                finally:
                    link.unlink()
                    if relative == "eboot.bin":
                        link.write_bytes(SELF)

    def test_work_cleanup_preserves_nested_contents_of_linked_module_directories(self):
        shared = self.root / "shared"
        marker = shared / "work" / "source" / "original.dat"
        marker.parent.mkdir(parents=True)
        marker.write_bytes(b"original")
        link = self.dump / "sce_module"
        self.directory_link(shared, link)
        try:
            with self.assertRaises(SystemExit) as error:
                self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", shared / "work")
            self.assertEqual(error.exception.code, 2)
            self.assertEqual(marker.read_bytes(), b"original")
        finally:
            link.rmdir() if os.name == "nt" else link.unlink()

    def test_independent_outward_module_directory_links_are_staged(self):
        shared = self.root / "shared"
        shared.mkdir()
        original = shared / "libc.prx"
        original.write_bytes(SELF)
        link = self.dump / "sce_module"
        self.directory_link(shared, link)
        work = self.root / "work"
        try:
            with mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 0)) as convert, \
                    mock.patch.object(audit_dump.import_audit, "main", return_value=0):
                code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
            self.assertEqual(code, 0, errors)
            self.assertEqual(original.read_bytes(), SELF)
            self.assertEqual((work / "source" / "sce_module" / "libc.prx").read_bytes(), ELF + b"libc.prx")
            convert.assert_called_once()
        finally:
            link.rmdir() if os.name == "nt" else link.unlink()

    def test_work_cleanup_refuses_relinker_or_libraries_in_generated_directories(self):
        for generated in ("source", "output"):
            for kind in ("relinker", "libs"):
                with self.subTest(generated=generated, kind=kind), tempfile.TemporaryDirectory() as directory:
                    work = Path(directory)
                    target = work / generated / "nested"
                    target.mkdir(parents=True)
                    marker = target / "keep.prx"
                    marker.write_bytes(b"keep")
                    relinker = marker if kind == "relinker" else self.relinker
                    libs = target if kind == "libs" else self.root / "libs"
                    with mock.patch.object(audit_dump, "prepare") as prepare, \
                            mock.patch.object(audit_dump, "convert") as convert, \
                            self.assertRaises(SystemExit) as error:
                        self.run_main(self.dump, "--relinker", relinker, "--libs", libs, "--work", work)
                    self.assertEqual(error.exception.code, 2)
                    self.assertEqual(marker.read_bytes(), b"keep")
                    prepare.assert_not_called()
                    convert.assert_not_called()

    def test_work_cleanup_refuses_outward_input_links(self):
        for generated in ("source", "output"):
            for kind in ("relinker", "libs"):
                with self.subTest(generated=generated, kind=kind), tempfile.TemporaryDirectory() as directory:
                    work = Path(directory)
                    nested = work / generated / "nested"
                    nested.mkdir(parents=True)
                    outside = self.relinker if kind == "relinker" else self.root
                    link = nested / "input-link"
                    try:
                        os.symlink(outside, link, target_is_directory=kind == "libs")
                    except OSError:
                        self.skipTest("symbolic links unavailable")
                    relinker = link if kind == "relinker" else self.relinker
                    libs = link if kind == "libs" else self.root
                    with mock.patch.object(audit_dump, "prepare") as prepare, \
                            mock.patch.object(audit_dump, "convert") as convert, \
                            self.assertRaises(SystemExit) as error:
                        self.run_main(self.dump, "--relinker", relinker, "--libs", libs, "--work", work)
                    self.assertEqual(error.exception.code, 2)
                    self.assertTrue(link.is_symlink())
                    prepare.assert_not_called()
                    convert.assert_not_called()

    def test_symbolic_link_loops_are_usage_errors_before_input_is_removed(self):
        loop = self.root / "loop"
        try:
            os.symlink(loop, loop)
        except OSError:
            self.skipTest("symbolic links unavailable")
        for name, arguments, expected in (
            ("work", ("--relinker", self.relinker, "--work", loop), "cannot check work directory against the input dump"),
            ("relinker", ("--relinker", loop), "no such relinker"),
            ("json", ("--relinker", self.relinker, "--json", loop), "cannot check JSON output against the input dump"),
            ("libs", ("--relinker", self.relinker, "--libs", loop), "cannot check work directory against input"),
        ):
            with self.subTest(name=name):
                errors = io.StringIO()
                with mock.patch.object(audit_dump, "prepare", return_value=([], [])) as prepare, mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 0)) as convert:
                    with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                        audit_dump.main([str(argument) for argument in (self.dump, "--libs", "libs", *arguments)])
                self.assertEqual(error.exception.code, 2)
                self.assertIn(expected, errors.getvalue())
                prepare.assert_not_called()
                convert.assert_not_called()
                self.assertEqual((self.dump / "eboot.bin").read_bytes(), SELF)

    def assert_overlap_rejected(self, dump, work):
        marker = dump / "original-marker"
        marker.write_bytes(b"preserve original")
        original = (dump / "eboot.bin").read_bytes()
        with mock.patch.object(audit_dump, "prepare", return_value=([], [])) as prepare, mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 0)) as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0):
            with self.assertRaises(SystemExit) as error:
                self.run_main(dump, "--relinker", self.relinker, "--libs", "libs", "--work", work)
        self.assertEqual(error.exception.code, 2)
        prepare.assert_not_called()
        convert.assert_not_called()
        self.assertEqual((dump / "eboot.bin").read_bytes(), original)
        self.assertEqual(marker.read_bytes(), b"preserve original")

    def test_overlapping_work_paths_are_rejected_before_input_is_removed(self):
        for name, relative in (("source", "source"), ("output", "output"), ("nested-source", "source/nested"), ("nested-output", "output/nested"), ("work-is-dump", "."), ("work-in-dump", "ancestor")):
            with self.subTest(name=name):
                root = self.root / name
                dump = root / relative
                dump.mkdir(parents=True)
                (dump / "eboot.bin").write_bytes(SELF)
                work = dump / "work" if name == "work-in-dump" else root
                self.assert_overlap_rejected(dump, work)

    def assert_report_rejected(self, report, expected_error=None):
        work = self.root / "report-work"
        marker = work / "source" / "preserve"
        marker.parent.mkdir(parents=True, exist_ok=True)
        marker.write_bytes(b"previous work")
        original = (self.dump / "eboot.bin").read_bytes()
        errors = io.StringIO()
        with mock.patch.object(audit_dump, "prepare", return_value=([], [])) as prepare, mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 0)) as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
            with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                audit_dump.main([str(arg) for arg in (self.dump, "--relinker", self.relinker, "--libs", "libs", "--work", work, "--json", report)])
        self.assertEqual(error.exception.code, 2)
        if expected_error is not None:
            self.assertIn(expected_error, errors.getvalue())
        prepare.assert_not_called()
        convert.assert_not_called()
        audit.assert_not_called()
        self.assertEqual((self.dump / "eboot.bin").read_bytes(), original)
        self.assertEqual(marker.read_bytes(), b"previous work")

    def test_json_outputs_inside_the_dump_are_rejected_before_staging(self):
        for relative in (".", "eboot.bin", "report.json", "new/directory/report.json"):
            with self.subTest(relative=relative):
                self.assert_report_rejected(self.dump / relative, "JSON output overlaps the input dump")

    def test_json_outputs_inside_cleared_work_directories_are_rejected_before_cleanup(self):
        work = self.root / "report-work"
        for child in ("source", "output"):
            with self.subTest(child=child):
                directory = work / child / "previous"
                directory.mkdir(parents=True)
                report = directory / "report.json"
                report.write_bytes(b"previous report")
                self.assert_report_rejected(report, "JSON output overlaps a work directory that will be cleared")
                self.assertEqual(report.read_bytes(), b"previous report")

    def test_json_output_directory_or_missing_parent_is_rejected_before_staging(self):
        directory = self.root / "report-dir"
        directory.mkdir()
        self.assert_report_rejected(directory, "JSON output is a directory")
        missing_parent = self.root / "no-such-parent" / "report.json"
        self.assert_report_rejected(missing_parent, "no such directory")
        dangling_link = self.root / "dangling-report.json"
        try:
            os.symlink(self.root / "missing-parent-dir" / "report.json", dangling_link)
        except OSError:
            pass
        else:
            self.assert_report_rejected(dangling_link, "no such directory")

    def test_json_output_symlink_aliases_of_the_dump_are_rejected(self):
        for name, target, directory in (("file", self.dump / "eboot.bin", False), ("directory", self.dump, True), ("missing", self.dump / "not-created.json", False)):
            with self.subTest(name=name):
                link = self.root / ("report-link-" + name)
                try:
                    os.symlink(target, link, target_is_directory=directory)
                except OSError:
                    self.skipTest("symbolic links unavailable")
                self.assert_report_rejected(link / "new.json" if directory else link)

    def test_windows_resolved_path_spellings_protect_missing_reports(self):
        for normal, extended in (
            (PureWindowsPath("C:/dump"), PureWindowsPath("//?/C:/dump")),
            (PureWindowsPath("//server/share/dump"), PureWindowsPath("//?/UNC/server/share/dump")),
        ):
            for report_root, dump_root in ((normal, extended), (extended, normal)):
                with self.subTest(report_root=report_root, dump_root=dump_root):
                    dump = mock.Mock()
                    dump.resolve.return_value = dump_root
                    dump.absolute.return_value = normal
                    dump.rglob.return_value = ()
                    dump.parents = ()
                    dump.is_symlink.return_value = False
                    report = mock.Mock()
                    report.resolve.return_value = report_root / "not-created.json"
                    report.absolute.return_value = normal.parent / "outside-report.json"
                    report.parent.resolve.return_value = normal.parent
                    report.parents = ()
                    report.is_symlink.return_value = False
                    report.parent.parents = ()
                    report.parent.is_symlink.return_value = False
                    report.exists.return_value = False
                    self.assertTrue(audit_dump.report_overlaps_dump(report, dump))
                    report.resolve.return_value = report_root.parent / "outside-report.json"
                    self.assertFalse(audit_dump.report_overlaps_dump(report, dump))

    def test_json_report_links_are_checked_when_resolve_leaves_the_alias(self):
        resolve = Path.resolve
        for name, target, directory in (
            ("file", self.dump / "missing-report.json", False),
            ("directory", self.dump / "missing-directory", True),
        ):
            with self.subTest(name=name):
                link = self.root / ("unresolved-report-" + name)
                try:
                    os.symlink(target, link, target_is_directory=directory)
                except OSError:
                    self.skipTest("symbolic links unavailable")
                report = link / "report.json" if directory else link

                def unresolved_alias(path, *args, **kwargs):
                    if path == link or path.is_relative_to(link):
                        return path.absolute()
                    return resolve(path, *args, **kwargs)

                with mock.patch.object(Path, "resolve", unresolved_alias):
                    self.assert_report_rejected(report)

    def test_json_report_link_cycles_are_rejected_before_staging(self):
        first = self.root / "report-cycle-first"
        second = self.root / "report-cycle-second"
        try:
            os.symlink(second, first)
            os.symlink(first, second)
        except OSError:
            self.skipTest("symbolic links unavailable")
        self.assert_report_rejected(first)

    def test_repeated_parent_alias_in_link_target_is_not_a_cycle(self):
        alias = self.root / "parent-alias"
        link = self.root / "report-through-parent"
        target = self.root / "external-report.json"
        try:
            os.symlink(self.root, alias, target_is_directory=True)
            os.symlink(alias / target.name, link)
        except OSError:
            self.skipTest("symbolic links unavailable")
        self.assertEqual(audit_dump.comparison_path(alias / link.name), target.resolve())
        self.assertFalse(audit_dump.report_overlaps_dump(alias / link.name, self.dump))

    def test_json_output_hardlink_aliases_of_dump_files_are_rejected(self):
        self.module("Media/Plugins/libfmod.prx")
        for name in ("eboot.bin", "Media/Plugins/libfmod.prx"):
            with self.subTest(name=name):
                link = self.root / (Path(name).name + ".report")
                try:
                    os.link(self.dump / name, link)
                except OSError:
                    self.skipTest("hard links unavailable")
                self.assert_report_rejected(link)

    def test_json_output_inside_the_dump_cannot_escape_through_a_symlink(self):
        report = self.root / "outside-report.json"
        report.write_bytes(b"preserve report")
        link = self.dump / "report.json"
        try:
            os.symlink(report, link)
        except OSError:
            self.skipTest("symbolic links unavailable")
        self.assert_report_rejected(link)
        self.assertEqual(report.read_bytes(), b"preserve report")

    def test_json_output_cannot_replace_files_in_a_linked_dump_directory(self):
        modules = self.root / "shared-modules"
        modules.mkdir()
        module = modules / "libc.prx"
        module.write_bytes(ELF)
        try:
            os.symlink(modules, self.dump / "sce_module", target_is_directory=True)
        except OSError:
            self.skipTest("symbolic links unavailable")
        for report in (module, modules / "new-report.json"):
            with self.subTest(report=report):
                self.assert_report_rejected(report)
                self.assertEqual(module.read_bytes(), ELF)
        self.assertFalse((modules / "new-report.json").exists())

    def test_json_output_cannot_replace_files_in_a_junction_dump_directory(self):
        if os.name != "nt":
            self.skipTest("junctions are Windows-only")
        modules = self.root / "shared modules \u00e9\u754c"
        modules.mkdir()
        module = modules / "libc.prx"
        module.write_bytes(ELF)
        junction = self.dump / "sce_module"
        env = dict(os.environ, TARGET=str(modules), LINK=str(junction))
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        command = [
            "powershell.exe",
            "-NoProfile",
            "-NonInteractive",
            "-WindowStyle",
            "Hidden",
            "-Command",
            "New-Item -ItemType Junction -Path $env:LINK -Value $env:TARGET",
        ]
        try:
            result = subprocess.run(
                command,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=10,
                creationflags=flags,
            )
        except (OSError, subprocess.SubprocessError) as error:
            self.skipTest(f"powershell unavailable: {error}")
        if result.returncode != 0 or not junction.is_dir():
            self.skipTest(f"junction creation unavailable: {result.stderr.strip()}")
        def cleanup_junction():
            if junction.is_dir():
                junction.rmdir()
        self.addCleanup(cleanup_junction)
        try:
            self.assertTrue(self.root.is_dir())
            self.assertTrue(junction.is_relative_to(self.root))
            self.assertTrue(modules.is_relative_to(self.root))
            stat = os.lstat(junction)
            self.assertEqual(getattr(stat, "st_reparse_tag", 0), 0xa0000003)
            self.assertFalse(junction.is_symlink())
            self.assertTrue(junction.is_dir())
            self.assertEqual(audit_dump.comparison_path(junction), audit_dump.comparison_path(modules))
            unrelated = self.root / "outside" / "allowed.json"
            self.assertFalse(audit_dump.report_overlaps_dump(unrelated, self.dump))
            self.assertFalse(unrelated.exists())
            nested = modules / "nested" / "report.json"
            future = modules / "new-report.json"
            for report in (module, future, nested):
                with self.subTest(report=report):
                    errors = io.StringIO()
                    with mock.patch.object(audit_dump, "prepare", return_value=([], [])) as prepare, mock.patch.object(audit_dump, "convert", return_value=subprocess.CompletedProcess([], 0)) as convert, mock.patch.object(audit_dump.import_audit, "main", return_value=0) as audit:
                        with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                            audit_dump.main([str(self.dump), "--relinker", str(self.relinker), "--libs", "libs", "--json", str(report)])
                    self.assertEqual(error.exception.code, 2)
                    self.assertIn("JSON output overlaps the input dump", errors.getvalue())
                    prepare.assert_not_called()
                    convert.assert_not_called()
                    audit.assert_not_called()
                    self.assert_report_rejected(report)
                    self.assertEqual(module.read_bytes(), ELF)
            self.assertFalse(future.exists())
            self.assertFalse(nested.exists())
            self.assertFalse(unrelated.exists())
        finally:
            cleanup_junction()

    def test_a_dump_alias_still_protects_an_outward_report_link(self):
        original = self.dump
        alias = self.root / "dump-alias"
        report = original / "report.json"
        outside = self.root / "not-created.json"
        try:
            os.symlink(original, alias, target_is_directory=True)
            os.symlink(outside, report)
        except OSError:
            self.skipTest("symbolic links unavailable")
        self.dump = alias
        try:
            self.assert_report_rejected(report)
        finally:
            self.dump = original
        self.assertFalse(outside.exists())

    def test_symlinked_work_paths_are_checked_against_the_resolved_dump(self):
        for generated in ("source", "output"):
            with self.subTest(generated=generated):
                work = self.root / ("linked-" + generated)
                work.mkdir()
                try:
                    os.symlink(self.dump, work / generated, target_is_directory=True)
                except OSError:
                    self.skipTest("symbolic links unavailable")
                self.assert_overlap_rejected(self.dump, work)

    def test_a_broken_module_link_fails_instead_of_being_skipped(self):
        (self.dump / "sce_module").mkdir()
        try:
            os.symlink(self.dump / "sce_module" / "missing.prx", self.dump / "sce_module" / "libc.prx")
        except OSError:
            self.skipTest("symbolic links unavailable")
        with mock.patch.object(subprocess, "run") as run:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
        self.assertEqual(code, 2)
        self.assertIn("libc.prx", errors)
        run.assert_not_called()

    def test_a_relinker_failure_returns_2_with_its_message(self):
        with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 3, "", "bad input")), mock.patch.object(audit_dump.import_audit, "main") as audit:
            code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
        self.assertEqual(code, 2)
        self.assertIn("relinker exited with 3", errors)
        self.assertIn("bad input", errors)
        audit.assert_not_called()

    def test_relinker_launch_errors_return_2_without_auditing(self):
        for error in (PermissionError(13, "Permission denied", str(self.relinker)),
                      FileNotFoundError(2, "No such file or directory", str(self.relinker))):
            with self.subTest(error=type(error).__name__):
                with mock.patch.object(subprocess, "run", side_effect=error), mock.patch.object(audit_dump.import_audit, "main") as audit:
                    code, errors = self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
                self.assertEqual(code, 2)
                self.assertIn("cannot run relinker", errors)
                self.assertIn(str(self.relinker.resolve()), errors)
                self.assertIn(error.strerror, errors)
                audit.assert_not_called()
                self.assertEqual((self.dump / "eboot.bin").read_bytes(), SELF)

    def test_json_output_relinker_paths_are_rejected_before_staging(self):
        for report in (self.relinker, self.root / "missing" / ".." / self.relinker.name):
            with self.subTest(report=report):
                original = self.relinker.read_bytes()
                self.assert_report_rejected(report)
                self.assertEqual(self.relinker.read_bytes(), original)

    def test_json_output_hardlinked_to_the_relinker_is_rejected_before_staging(self):
        report = self.root / "relinker-report.json"
        os.link(self.relinker, report)
        self.assert_report_rejected(report)
        self.assertTrue(report.samefile(self.relinker))

    def test_actual_cli_rejects_a_relinker_report_before_work_cleanup(self):
        (self.dump / "eboot.bin").write_bytes(ELF)
        work = self.root / "cli-work"
        marker = work / "source" / "preserve"
        marker.parent.mkdir(parents=True)
        marker.write_bytes(b"preserve work")
        result = subprocess.run([sys.executable, audit_dump.__file__, str(self.dump),
                                 "--relinker", str(self.relinker), "--libs", "libs", "--work", str(work),
                                 "--json", str(self.relinker)], capture_output=True, text=True, encoding="utf-8", timeout=10)
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("JSON output would overwrite the relinker", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(marker.read_bytes(), b"preserve work")
        self.assertEqual((self.dump / "eboot.bin").read_bytes(), ELF)

    def test_an_invalid_relinker_executable_is_reported_without_a_traceback(self):
        (self.dump / "eboot.bin").write_bytes(ELF)
        result = subprocess.run([sys.executable, audit_dump.__file__, str(self.dump),
                                 "--relinker", str(self.relinker), "--libs", str(self.root / "missing-libs")],
                                capture_output=True, text=True, encoding="utf-8",
                                env=dict(os.environ, PYTHONIOENCODING="utf-8"))
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("cannot run relinker", result.stderr)
        self.assertIn(str(self.relinker.resolve()), result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual((self.dump / "eboot.bin").read_bytes(), ELF)

    def test_a_dump_without_eboot_or_a_missing_relinker_is_an_argument_error(self):
        (self.dump / "eboot.bin").unlink()
        with self.assertRaises(SystemExit):
            self.run_main(self.dump, "--relinker", self.relinker, "--libs", "libs")
        (self.dump / "eboot.bin").write_bytes(SELF)
        with self.assertRaises(SystemExit):
            self.run_main(self.dump, "--relinker", self.root / "missing.exe", "--libs", "libs")

    def test_errors_name_a_non_ascii_dump_on_a_cp1252_console(self):
        dump = self.root / "日本"
        dump.mkdir()
        env = {**os.environ, "PYTHONIOENCODING": "cp1252", "PYTHONUTF8": "0"}
        result = subprocess.run([sys.executable, "-X", "utf8=0", audit_dump.__file__, str(dump),
                                 "--relinker", str(self.relinker), "--libs", "libs"], env=env, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 2)
        self.assertIn(f"{dump}: no eboot.bin", result.stderr.decode("utf-8"))


class ModuleListTests(unittest.TestCase):
    def test_modules_of_keeps_regular_module_files_only(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'libA.prx').write_bytes(b'x')
            (root / 'notes.txt').write_text('x', encoding='utf-8')
            (root / 'folder.prx').mkdir()
            self.assertEqual(sorted(path.name for path in audit_dump.modules_of(root)), ['libA.prx'])

    def test_report_overlaps_dump_flags_paths_inside_or_aliasing_the_dump(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dump = root / 'dump'
            (dump / 'sce_module').mkdir(parents=True)
            (dump / 'eboot.bin').write_bytes(b'x')
            outside = root / 'report.json'
            self.assertFalse(audit_dump.report_overlaps_dump(outside, dump))
            self.assertTrue(audit_dump.report_overlaps_dump(dump / 'report.json', dump))
            self.assertTrue(audit_dump.report_overlaps_dump(dump / 'sce_module' / 'r.json', dump))
            self.assertTrue(audit_dump.report_overlaps_dump(dump / 'eboot.bin', dump))
            self.assertTrue(audit_dump.report_overlaps_dump(dump / 'sce_module', dump))
class StageRefusalTests(unittest.TestCase):
    def test_stage_refuses_a_non_elf_input_and_writes_nothing(self):
        import unwrap_self
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'junk.prx'
            source.write_bytes(b'nope' * 100)
            destination = root / 'out' / 'junk.prx'
            with self.assertRaises(unwrap_self.Refused):
                audit_dump.stage(source, destination)
            self.assertFalse(destination.exists())

class StageModulesTests(unittest.TestCase):
    def stage(self, modules, source, elf_types):
        def fake_stage(module, destination):
            destination.write_bytes(module.read_bytes())

        log = []
        with mock.patch.object(audit_dump, "stage", side_effect=fake_stage), \
                mock.patch.object(audit_dump, "elf_type", side_effect=lambda path: elf_types[path.name]):
            return audit_dump.stage_modules(modules, source, log.append), log

    def test_module_suffixes_are_staged_without_checking_the_elf_type(self):
        with tempfile.TemporaryDirectory() as directory:
            suffix = sorted(audit_dump.MODULE_SUFFIXES)[0]
            module = Path(directory) / f"a{suffix}"
            module.write_bytes(b"x")
            source = Path(directory) / "source"
            source.mkdir()
            staged, log = self.stage([module], source, {})
            self.assertEqual(staged, [module])
            self.assertEqual(log, [])
            self.assertTrue((source / module.name).is_file())

    def test_other_files_need_a_shared_module_elf_type(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            source.mkdir()
            names = ("shared.bin", "executable.bin", "plain.bin")
            modules = []
            for name in names:
                module = Path(directory) / name
                module.write_bytes(b"x")
                modules.append(module)
            types = {"shared.bin": audit_dump.SHARED_MODULE_TYPES[0], "executable.bin": 2, "plain.bin": None}
            staged, log = self.stage(modules, source, types)
            self.assertEqual([module.name for module in staged], ["shared.bin"])
            self.assertEqual(log, ["skipped executable.bin: not a shared module (ELF type 0x2)",
                                   "skipped plain.bin: not a shared module (ELF type unknown)"])
            self.assertEqual(sorted(path.name for path in source.iterdir()), ["shared.bin"])

class ElfTypeTests(unittest.TestCase):
    def test_reads_the_little_endian_type_field(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "m.elf"
            path.write_bytes(b"\x7fELF" + bytes(12) + (3).to_bytes(2, "little") + bytes(4))
            self.assertEqual(audit_dump.elf_type(path), 3)

    def test_file_shorter_than_the_type_field_has_no_type(self):
        with tempfile.TemporaryDirectory() as directory:
            for size in (0, 17):
                path = Path(directory) / f"short{size}"
                path.write_bytes(bytes(size))
                self.assertIsNone(audit_dump.elf_type(path))


class AuditDirectoriesTests(unittest.TestCase):
    def test_other_directories_pass_through_unchanged(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            other = Path(directory) / "other"
            source.mkdir()
            other.mkdir()
            self.assertEqual(audit_dump.audit_directories([other], source), [other])
            self.assertEqual(list(source.iterdir()), [])

    def test_source_directory_is_replaced_by_a_copy_without_the_eboot_or_subdirectories(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            other = Path(directory) / "other"
            source.mkdir()
            other.mkdir()
            (source / "a.prx").write_bytes(b"a")
            (source / "b.sprx").write_bytes(b"b")
            (source / "eboot.elf").write_bytes(b"e")
            (source / "nested").mkdir()
            audited = audit_dump.audit_directories([other, source], source)
            self.assertEqual(audited[0], other)
            self.assertNotEqual(audited[1], source)
            self.assertEqual(audited[1].parent, source)
            self.assertTrue(audited[1].name.startswith("modules-"))
            self.assertEqual(sorted(path.name for path in audited[1].iterdir()), ["a.prx", "b.sprx"])
            self.assertEqual((audited[1] / "a.prx").read_bytes(), b"a")

    def test_copies_when_hard_links_are_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            source.mkdir()
            (source / "a.prx").write_bytes(b"a")
            with mock.patch.object(audit_dump.os, "link", side_effect=OSError("no links")):
                audited = audit_dump.audit_directories([source], source)
            self.assertEqual((audited[0] / "a.prx").read_bytes(), b"a")


class WriteStdoutTests(unittest.TestCase):
    def test_write_stdout_ignores_absent_stdout(self):
        original = audit_dump.sys.stdout
        try:
            audit_dump.sys.stdout = None
            audit_dump.write_stdout("output")
        finally:
            audit_dump.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = audit_dump.sys.stdout
        try:
            broken = BrokenPipe()
            audit_dump.sys.stdout = broken
            with mock.patch.object(audit_dump.os, "open", side_effect=OSError(24, "too many open files")):
                audit_dump.write_stdout("output")
            self.assertIsNot(audit_dump.sys.stdout, broken)
            audit_dump.sys.stdout.flush()
        finally:
            audit_dump.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = audit_dump.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            audit_dump.sys.stdout = broken
            with mock.patch.object(audit_dump.os, "open", return_value=devnull), \
                    mock.patch.object(audit_dump.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                audit_dump.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(audit_dump.sys.stdout, broken)
            audit_dump.sys.stdout.flush()
        finally:
            audit_dump.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
