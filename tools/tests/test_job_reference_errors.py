import contextlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_job_manager_reference as runner
import test_import_audit as fixtures


class ResolveCliPathTests(unittest.TestCase):
    def test_symlink_loop_is_rejected_without_path_resolve(self):
        with tempfile.TemporaryDirectory() as directory:
            loop = Path(directory) / "loop"
            try:
                loop.symlink_to(loop)
            except OSError as error:
                self.skipTest(f"Symlinks unavailable: {error}")
            with self.assertRaises(ValueError) as error:
                runner.resolve_cli_path(loop)
            self.assertIn("symbolic link loop", str(error.exception))


class CaseSelectionTests(unittest.TestCase):
    def run_suite(self, *options, host=True):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            helper = root / "tests/job_manager_reference.prx"
            helper.parent.mkdir()
            helper.write_bytes(b"helper")
            relinker = root / "relinker"
            relinker.touch()
            output = root / "output"
            provider = ["--host"]
            if not host:
                module = root / "module"
                module.write_bytes(fixtures.build_elf([]))
                provider = ["--module", str(module)]
            argv = [runner.__file__, *provider, "--build", str(root), "--relinker", str(relinker),
                    "--output", str(output), *options]
            launched = []

            def process(command, **kwargs):
                if command[0] == str(relinker):
                    Path(command[-1]).touch()
                if "env" in kwargs:
                    launched.append(kwargs["env"]["ANYPS5_JOB_MANAGER_CASE"])
                return subprocess.CompletedProcess(command, 0, b"", b"")

            with mock.patch.object(sys, "platform", "linux"), mock.patch.object(sys, "argv", argv), \
                    mock.patch.object(runner.subprocess, "run", side_effect=process), \
                    mock.patch.object(runner, "read_host_imports", return_value=[]), \
                    mock.patch.object(runner, "stage_libraries"), contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(runner.main(), 0)
            summary = json.loads((output / "results.json").read_text(encoding="utf-8"))
            self.assertEqual([item["case"] for item in summary["cases"]], launched)
            return launched, summary["excluded_cases"]

    def test_host_suite_covers_registered_cases(self):
        guest = runner.ROOT / "core/libs/tests/GuestJobManager.cpp"
        dispatched = re.findall(r'name == "([a-z0-9_]+)"', guest.read_text(encoding="utf-8"))
        for options in ((), ("--suite", "all")):
            with self.subTest(options=options):
                launched, excluded = self.run_suite(*options)
                self.assertCountEqual(launched, dispatched)
                self.assertEqual(excluded, [])

    def test_unrecognized_registration_is_not_an_empty_suite(self):
        with mock.patch.object(Path, "read_text", return_value="foreach(testCase IN ITEMS memory)"):
            with self.assertRaisesRegex(ValueError, "CPU JobManager cases"):
                runner.host_cases()

    def test_module_suite_does_not_require_host_registration(self):
        with mock.patch.object(runner, "host_cases", side_effect=FileNotFoundError("missing registration")):
            self.assertEqual(self.run_suite(host=False), (list(runner.CASES), []))
            with self.assertRaises(SystemExit) as error:
                self.run_suite()
            self.assertEqual(error.exception.code, 2)

    def test_shared_host_selections_without_registration(self):
        with mock.patch.object(runner, "host_cases", side_effect=FileNotFoundError("missing registration")):
            for options, expected in ((("--suite", "parity"), list(runner.PARITY_CASES)), (("--cases", "memory"), ["memory"])):
                with self.subTest(options=options):
                    self.assertEqual(self.run_suite(*options), (expected, [case for case in runner.CASES if case not in expected]))
            with self.assertRaises(SystemExit) as error:
                self.run_suite("--suite", "all")
            self.assertEqual(error.exception.code, 2)

    def test_explicit_shutdown_case_selection(self):
        launched, excluded = self.run_suite("--cases", "shutdown_queued")
        self.assertEqual(launched, ["shutdown_queued"])
        self.assertCountEqual(excluded, [name for name in runner.host_cases() if name != "shutdown_queued"])
        with self.assertRaises(SystemExit) as error:
            self.run_suite("--cases", "shutdown_queued", host=False)
        self.assertEqual(error.exception.code, 2)

    def test_provider_suites_keep_shared_coverage(self):
        shared = "memory owned_state concurrent_wait validation dispatch ordering nested limits node_pool priority " \
                 "shutdown worker_policy worker_wake worker_wait worker_count worker_spin"
        self.assertEqual(self.run_suite(host=False), (shared.split(), []))
        for host in (False, True):
            launched, excluded = self.run_suite("--suite", "parity", host=host)
            self.assertEqual(launched, [case for case in shared.split() if case not in ("node_pool", "worker_wait")])
            self.assertCountEqual(excluded, [case for case in (runner.host_cases() if host else shared.split()) if case not in launched])


class CaseLogTests(unittest.TestCase):
    def run_cases(self, runs):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            helper = root / "tests/job_manager_reference.prx"
            helper.parent.mkdir()
            helper.write_bytes(b"helper")
            args = mock.Mock(build=root, module=None, host=True, relinker=root / "relinker",
                             toolchain=None, available=runner.CASES, cases=["memory", "memory"], timeout=1, suite=None)
            responses = iter(runs)

            def process(command, **kwargs):
                if command[0] == str(args.relinker):
                    Path(command[-1]).write_bytes(b"reference")
                    return subprocess.CompletedProcess(command, 0, b"", b"")
                if "env" not in kwargs:
                    return subprocess.CompletedProcess(command, 0, b"", b"")
                response = next(responses)
                if isinstance(response, BaseException):
                    raise response
                return response

            with mock.patch.object(runner.subprocess, "run", side_effect=process), \
                    mock.patch.object(runner, "read_host_imports", return_value=[]), \
                    mock.patch.object(runner, "stage_libraries"), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(runner.run(args, root), 1)
            summary = json.loads((root / "results.json").read_text(encoding="utf-8"))
            logs = {item["log"]: (root / item["log"]).read_bytes() for item in summary["cases"]}
            return logs, summary["cases"]

    def test_retry_preserves_the_first_case_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            helper = root / "tests/job_manager_reference.prx"
            helper.parent.mkdir()
            helper.write_bytes(b"helper")
            args = mock.Mock(build=root, module=None, host=True, relinker=root / "relinker",
                             toolchain=None, available=runner.CASES, cases=["memory", "memory"], timeout=1, suite=None)
            runs = iter([(1, b"first failure"), (0, b"retry passed")])

            def process(command, **kwargs):
                if command[0] == str(args.relinker):
                    Path(command[-1]).write_bytes(b"reference")
                    return subprocess.CompletedProcess(command, 0, b"", b"")
                if "env" not in kwargs:
                    return subprocess.CompletedProcess(command, 0, b"", b"")
                code, output = next(runs)
                return subprocess.CompletedProcess(command, code, output, b"")

            with mock.patch.object(runner.subprocess, "run", side_effect=process), \
                    mock.patch.object(runner, "read_host_imports", return_value=[]), \
                    mock.patch.object(runner, "stage_libraries"), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(runner.run(args, root), 1)
            cases = json.loads((root / "results.json").read_text(encoding="utf-8"))["cases"]
            self.assertEqual((root / "memory.log").read_bytes(), b"first failure")
            self.assertEqual([(case["status"], (root / case["log"]).read_bytes()) for case in cases],
                             [("failed", b"first failure"), ("passed", b"retry passed")])

    def test_retry_preserves_timeout_stderr_only_output(self):
        timeout = subprocess.TimeoutExpired("reference", 1, output=None, stderr=b"partial stderr")
        logs, cases = self.run_cases([timeout, subprocess.CompletedProcess("reference", 0, b"retry", b"")])
        self.assertEqual(logs["memory.log"], b"partial stderr")
        self.assertEqual((cases[0]["status"], cases[0]["returncode"], cases[0]["log"]),
                         ("timeout", None, "memory.log"))
        self.assertEqual((cases[1]["status"], cases[1]["returncode"], cases[1]["log"]),
                         ("passed", 0, "memory-2.log"))

    def test_retry_preserves_mixed_timeout_output(self):
        timeout = subprocess.TimeoutExpired("reference", 1, output=b"partial stdout", stderr=b"partial stderr")
        logs, cases = self.run_cases([timeout, subprocess.CompletedProcess("reference", 0, b"retry", b"")])
        self.assertEqual(logs["memory.log"], b"partial stdoutpartial stderr")
        self.assertEqual((cases[0]["status"], cases[0]["returncode"], cases[0]["log"]),
                         ("timeout", None, "memory.log"))
        self.assertEqual((cases[1]["status"], cases[1]["returncode"], cases[1]["log"]),
                         ("passed", 0, "memory-2.log"))


class RuntimeEnvironmentTests(unittest.TestCase):
    def test_library_search_path_has_no_empty_entry(self):
        for existing in (None, "", "system-libraries"):
            with self.subTest(existing=existing), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                build = root / "build"
                helper = build / "tests/job_manager_reference.prx"
                helper.parent.mkdir(parents=True)
                helper.write_bytes(b"helper")
                relinker = root / "relinker"
                relinker.write_bytes(b"relinker")
                output = root / "output"
                output.mkdir()
                args = mock.Mock(build=build, module=None, host=True, relinker=relinker, toolchain=None,
                                 available=runner.CASES, cases=["memory"], timeout=1, suite="all")
                calls = []

                def process(command, **kwargs):
                    calls.append((command, kwargs))
                    if Path(command[0]) == relinker:
                        Path(command[-1]).write_bytes(b"reference")
                    return mock.Mock(returncode=0, stdout=b"", stderr=b"")

                values = {"PATH": "system-path"}
                if existing is not None:
                    values["LD_LIBRARY_PATH"] = existing
                with mock.patch.dict(os.environ, values, clear=True), mock.patch.object(runner.sys, "platform", "linux"), \
                        mock.patch.object(runner, "executable", return_value=bytearray(0x5000)), \
                        mock.patch.object(runner, "read_host_imports", return_value=[]), \
                        mock.patch.object(runner, "stage_libraries"), \
                        mock.patch.object(runner.subprocess, "run", side_effect=process):
                    self.assertEqual(runner.run(args, output), 0)
                environment = calls[-1][1]["env"]
                libraries = output / "libs"
                self.assertEqual(environment["PATH"], str(libraries) + os.pathsep + "system-path")
                self.assertEqual(environment["LD_LIBRARY_PATH"],
                                 str(libraries) + (os.pathsep + existing if existing else ""))


class DependencyStagingTests(unittest.TestCase):
    def test_valid_transitive_dependencies_are_staged(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            providers = root / "build/core/libs/libs"
            providers.mkdir(parents=True)
            images = {"libc.prx": fixtures.build_elf([], needed=("libdep.prx",)), "libdep.prx": fixtures.build_elf([])}
            for name, data in images.items():
                (providers / name).write_bytes(data)
            destination = root / "staged"
            destination.mkdir()
            runner.stage_libraries(destination, root / "build", None, ["libc.prx"])
            self.assertEqual({path.name: path.read_bytes() for path in destination.iterdir()}, images)

    def test_cycles_and_case_variants_stage_each_provider_once(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            providers = root / "build/core/libs/libs"
            providers.mkdir(parents=True)
            toolchain = root / "toolchain"
            toolchain.mkdir()
            images = {"A.prx": b"A", "B.prx": b"B", "Shared.dll": b"shared"}
            for name in ("A.prx", "B.prx"):
                (providers / name).write_bytes(images[name])
            (toolchain / "Shared.dll").write_bytes(images["Shared.dll"])
            graph = {"A.prx": ["B.prx", "Shared.dll"], "B.prx": ["a.PRX", "SHARED.DLL"], "Shared.dll": []}
            scanned = []

            def imports(path):
                scanned.append(path.name)
                return graph[path.name]

            destination = root / "staged"
            destination.mkdir()
            with mock.patch.object(runner, "read_host_imports", side_effect=imports):
                runner.stage_libraries(destination, root / "build", toolchain, ["A.prx"])
            staged = {path.name: path.read_bytes() for path in destination.iterdir()}
            self.assertEqual(staged, images)
            self.assertCountEqual(scanned, graph)
            self.assertTrue(all(scanned.count(name) == 1 for name in graph))

    def test_missing_transitive_runtime_names_the_missing_provider(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            providers = root / "build/core/libs/libs"
            providers.mkdir(parents=True)
            (providers / "A.prx").write_bytes(b"A")
            destination = root / "staged"
            destination.mkdir()
            with mock.patch.object(runner, "read_host_imports", return_value=["Missing.PRX"]):
                with self.assertRaisesRegex(RuntimeError, "Missing patched runtime missing\\.prx"):
                    runner.stage_libraries(destination, root / "build", None, ["A.prx"])


@unittest.skipUnless(sys.platform in ("win32", "linux"), "reference CLI supports Windows and Linux")
class ReferenceErrorTests(unittest.TestCase):
    def check_main(self, image):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            providers = root / "build/core/libs/libs"
            providers.mkdir(parents=True)
            if image is not None:
                (providers / "libc.prx").write_bytes(image)
            artifact = root / "evidence"
            relinker = root / "relinker"
            relinker.write_bytes(b"relinker")

            def stage(args, output):
                destination = output / "libs"
                destination.mkdir()
                runner.stage_libraries(destination, args.build, args.toolchain, ["libc.prx"])
                return 0

            arguments = ["reference", "--host", "--build", str(root / "build"), "--relinker", str(relinker),
                         "--toolchain", str(root / "build"), "--output", str(artifact)]
            errors, output = io.StringIO(), io.StringIO()
            with mock.patch.object(sys, "argv", arguments), mock.patch.object(runner, "run", side_effect=stage), \
                    contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                code = runner.main()
            self.assertTrue(artifact.is_dir())
            self.assertIn(str(artifact.resolve()), output.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())
            return code, errors.getvalue()

    def test_truncated_elf_is_reported_as_a_cli_failure(self):
        code, error = self.check_main(b"\x7fELF")
        self.assertEqual(code, 2)
        self.assertIn("libc.prx", error)
        self.assertIn("ELF", error)

    def test_truncated_pe_is_reported_as_a_cli_failure(self):
        code, error = self.check_main(b"MZ")
        self.assertEqual(code, 2)
        self.assertIn("libc.prx", error)
        self.assertIn("PE", error)

    def test_missing_runtime_retains_the_existing_error_path(self):
        code, error = self.check_main(None)
        self.assertEqual(code, 2)
        self.assertIn("Missing patched runtime libc.prx", error)

    def test_a_valid_runtime_keeps_the_success_exit_status(self):
        code, error = self.check_main(fixtures.build_elf([]))
        self.assertEqual(code, 0, error)
        self.assertEqual(error, "")

    def test_an_artifact_path_outside_the_output_encoding_is_printed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build = root / "build"
            build.mkdir()
            artifact = root / "вывод"
            result = subprocess.run([sys.executable, runner.__file__, "--host", "--build", str(build), "--relinker", sys.executable,
                                     "--toolchain", str(build), "--output", str(artifact)],
                                    capture_output=True, encoding="utf-8", timeout=20, env={**os.environ, "PYTHONIOENCODING": "ascii"})
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn(f"Artifacts: {artifact.resolve()}", result.stdout)
            self.assertIn("Build the job_manager_reference target first", result.stderr)


if __name__ == "__main__":
    unittest.main()
