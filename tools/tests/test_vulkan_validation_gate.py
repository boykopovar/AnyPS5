import argparse
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import vulkan_validation_gate as gate
from test_check_compile import spawnable_python


def probe_command():
    interpreter = spawnable_python()
    if interpreter is None:
        return None
    return " ".join(f'"{part}"' for part in (Path(interpreter[0]).as_posix(), *interpreter[1:]))


PYTHON = probe_command()


class ReportTests(unittest.TestCase):
    def test_cache_decode_error_names_the_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            cache = build / "CMakeCache.txt"
            cache.write_bytes(b"\xff\xfe")
            with self.assertRaises(ValueError) as raised:
                gate.cache_values(build)
            self.assertIn(str(cache), str(raised.exception))

    def test_oversized_ctest_listing_retains_incomplete_report(self):
        for value in (10 ** 400, -(10 ** 400)):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary).resolve()
                source, output = root / "source", root / "evidence"
                source.mkdir()
                arguments = ["--baseline", str(source), "a" * 40, "--candidate", str(source), "a" * 40,
                             "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture"]

                def run(command, log, environment, timeout):
                    if command[0] == "ctest":
                        log.write_text(json.dumps({"tests": [{"name": "probe", "properties": [
                            {"name": "TIMEOUT", "value": value}]}]}), encoding="utf-8")
                    return 0

                with unittest.mock.patch.object(gate, "identity", return_value={}), \
                        unittest.mock.patch.object(gate, "cache_values", return_value={"CMAKE_HOME_DIRECTORY": str(source)}), \
                        unittest.mock.patch.object(gate, "run", side_effect=run) as execute, \
                        contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(gate.main(arguments), 2)
                saved = json.loads((output / "report.json").read_text(encoding="utf-8"))
                self.assertEqual(saved["status"], "incomplete")
                self.assertEqual(saved["exit_code"], 2)
                self.assertIn("probe: TIMEOUT", saved["error"])
                self.assertEqual(saved["iterations"], [])
                self.assertEqual(execute.call_count, 3)
                self.assertEqual(execute.call_args.args[0][-1], "--show-only=json-v1")

    def test_oversized_timeouts_are_configuration_errors(self):
        for value in (10 ** 400, -(10 ** 400)):
            with self.subTest(value=value), self.assertRaisesRegex(gate.GateError, "probe: TIMEOUT"):
                gate.check_timeouts([{"name": "probe", "properties": [{"name": "TIMEOUT", "value": value}]}], 1)

    def test_effective_timeouts_cannot_override_the_requested_limit(self):
        for value in (0, 2, -1, float("inf"), float("nan"), "1", True):
            with self.subTest(value=value), self.assertRaisesRegex(gate.GateError, "probe: TIMEOUT"):
                gate.check_timeouts([{"name": "probe", "properties": [{"name": "TIMEOUT", "value": value}]}], 1)
        for value in (.05, 1):
            gate.check_timeouts([{"name": "probe", "properties": [{"name": "TIMEOUT", "value": value}]}], 1)
        gate.check_timeouts([{"name": "default", "properties": []}], 1)
        with self.assertRaisesRegex(gate.GateError, "TIMEOUT_AFTER_MATCH"):
            gate.check_timeouts([{"name": "probe", "properties": [{"name": "TIMEOUT_AFTER_MATCH", "value": ["1", "ready"]}]}], 1)

    def report(self, text):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "junit.xml"
            path.write_text(text, encoding="utf-8")
            return gate.parse_report(path, {"probe"})

    def test_ctest_failure_status_cannot_pass_without_a_failure_element(self):
        for status in ("fail", "notrun", "disabled", "None"):
            with self.subTest(status=status):
                tests, problems = self.report(
                    f'<testsuite><testcase name="probe" status="{status}"><system-out>{gate.INSERTED_LAYER}'
                    '</system-out></testcase></testsuite>')
                self.assertTrue(tests["probe"]["failed_or_skipped"])
                self.assertEqual(problems, ["probe"])

    def test_validation_identifier_counts_exclude_prose_and_spec_links(self):
        tests, problems = self.report(
            '<testsuite><testcase name="probe"><system-out>' + gate.INSERTED_LAYER + '\n'
            'Validation Error: [ VUID-Actual-1 ] see VUID-Other-2 and https://example.test/#VUID-Actual-1\n'
            'VUID-Legacy-3 (ERROR / SPEC): refers to VUID-Other-2\n'
            'Validation Error: [ SYNC-HAZARD-WRITE_AFTER_WRITE ] related [ UNASSIGNED-Other ]\n'
            '</system-out></testcase></testsuite>')
        self.assertEqual(problems, [])
        self.assertEqual(tests["probe"]["diagnostics"], {
            "VUID-Actual-1": 1, "VUID-Legacy-3": 1, "SYNC-HAZARD-WRITE_AFTER_WRITE": 1})

    def test_test_body_messages_are_distinct_from_configuration_echoes(self):
        text = '<testsuite><testcase name="probe"><system-out>'
        text += 'environment: VK_INSTANCE_LAYERS=VUID-Fake-1\n'
        text += 'Validation Error: [ VUID-Real-1 ] message\n'
        text += 'Validation Warning: [ SYNC-HAZARD-WRITE_AFTER_WRITE ] message\n'
        text += 'VUID-Old-2 (ERROR / SPEC): msgNum: 1\n'
        text += '</system-out><system-err>WARNING: [Loader Message] layer was not found but was requested by env var VK_INSTANCE_LAYERS</system-err></testcase></testsuite>'
        tests, problems = self.report(text)
        self.assertEqual(tests["probe"]["diagnostics"], {"VUID-Real-1": 1, "SYNC-HAZARD-WRITE_AFTER_WRITE": 1, "VUID-Old-2": 1})
        self.assertEqual(len(tests["probe"]["missing_layers"]), 1)
        self.assertEqual(problems, ["probe"])

    def test_unassigned_validation_errors_are_compared(self):
        inserted = 'Insert instance layer "VK_LAYER_KHRONOS_validation"'
        text = ('<testsuite><testcase name="probe"><system-err>' + inserted + '\n'
                'Validation Error: [ UNASSIGNED-Threading-Info ] invalid image handle\n'
                'Validation Error: [ UNASSIGNED-Device address out of bounds ] invalid address\n'
                'environment: UNASSIGNED-Fake-Configuration'
                '</system-err></testcase></testsuite>')
        tests, problems = self.report(text)
        self.assertEqual(tests["probe"]["diagnostics"], {
            "UNASSIGNED-Threading-Info": 1,
            "UNASSIGNED-Device address out of bounds": 1,
        })
        self.assertEqual(problems, [])
        report = gate.compare([
            {"side": "baseline", "iteration": 1, "returncode": 0, "problems": [],
             "tests": {"probe": {"diagnostics": {}}}},
            {"side": "candidate", "iteration": 1, "returncode": 0, "problems": [], "tests": tests},
        ])
        self.assertEqual(report["new_diagnostics"], {
            "probe": ["UNASSIGNED-Device address out of bounds", "UNASSIGNED-Threading-Info"]})
        self.assertEqual(report["exit_code"], 1)

    def test_validation_messages_with_any_id_are_compared(self):
        inserted = 'Insert instance layer "VK_LAYER_KHRONOS_validation"'
        text = ('<testsuite><testcase name="probe"><system-err>' + inserted + '\n'
                'Validation Error: [ Undefined-Value-ShaderFragmentOutputMismatch ] pStages[1] writes to location 2\n'
                'Validation Performance Warning: [ BestPractices-vkBindBufferMemory-small-dedicated-allocation ] | MessageID = 0x10b59d4b\n'
                'Validation Warning: [ WARNING-Shader-OutputNotConsumed ] vertex output [ 3 ] is not consumed\n'
                'Validation Error: [ SubmitValidation-WaitEvents-WrongQueue ] wrong queue\n'
                'Validation Error: [ SubmitValidation-WaitEvents-WrongQueue ] wrong queue\n'
                'Validation Error: [ VUID-Real-1 ] pAttachments[0] is invalid\n'
                'environment: Validation-Fake-Configuration [ Fake-Id ]'
                '</system-err></testcase></testsuite>')
        tests, problems = self.report(text)
        self.assertEqual(tests["probe"]["diagnostics"], {
            "BestPractices-vkBindBufferMemory-small-dedicated-allocation": 1,
            "Undefined-Value-ShaderFragmentOutputMismatch": 1,
            "WARNING-Shader-OutputNotConsumed": 1,
            "SubmitValidation-WaitEvents-WrongQueue": 2,
            "VUID-Real-1": 1,
        })
        self.assertEqual(problems, [])
        report = gate.compare([
            {"side": "baseline", "iteration": 1, "returncode": 0, "problems": [],
             "tests": {"probe": {"diagnostics": {"VUID-Real-1": 1}}}},
            {"side": "candidate", "iteration": 1, "returncode": 0, "problems": [], "tests": tests},
        ])
        self.assertEqual(report["new_diagnostics"], {
            "probe": ["BestPractices-vkBindBufferMemory-small-dedicated-allocation", "SubmitValidation-WaitEvents-WrongQueue", "Undefined-Value-ShaderFragmentOutputMismatch", "WARNING-Shader-OutputNotConsumed"]})
        self.assertEqual(report["exit_code"], 1)

    def test_a_test_without_the_layer_insertion_line_is_not_a_success(self):
        inserted = '[Vulkan Loader] INFO | LAYER:   Insert instance layer "VK_LAYER_KHRONOS_validation" (layer.json)'
        for line, problems in ((inserted, []), ('Insert instance layer "VK_LAYER_OTHER" (layer.json)', ["probe"]), ("", ["probe"])):
            with self.subTest(line=line):
                tests, found = self.report('<testsuite><testcase name="probe"><system-err>' + line + '</system-err></testcase></testsuite>')
                self.assertEqual(tests["probe"]["layer_inserted"], not problems)
                self.assertEqual(found, problems)

    def test_skip_disabled_failure_and_missing_tests_are_not_successes(self):
        for body in ('<testcase name="probe"><skipped/></testcase>',
                     '<testcase name="probe" status="disabled"/>',
                     '<testcase name="probe"><failure/></testcase>', ''):
            with self.subTest(body=body):
                self.assertTrue(self.report('<testsuite>' + body + '</testsuite>')[1])

    def test_invalid_or_duplicate_test_names_are_setup_errors(self):
        for body in ('<testcase/>', '<testcase name="probe"/><testcase name="probe"/>'):
            with self.subTest(body=body), self.assertRaises(gate.GateError):
                self.report('<testsuite>' + body + '</testsuite>')

    def test_new_ids_are_compared_per_test_and_counts_are_retained(self):
        def iteration(side, test, messages):
            return {"side": side, "iteration": 1, "returncode": 0, "problems": [],
                    "tests": {test: {"diagnostics": messages}}}
        report = gate.compare([iteration("baseline", "probe", {"VUID-A-1": 1}),
                               iteration("candidate", "probe", {"VUID-A-1": 3})])
        self.assertEqual(report["exit_code"], 0)
        self.assertEqual(report["counts"]["candidate"]["probe"]["VUID-A-1"], 3)
        report = gate.compare([iteration("baseline", "other", {"VUID-A-1": 1}),
                               iteration("candidate", "probe", {"VUID-A-1": 1})])
        self.assertEqual(report["new_diagnostics"], {"probe": ["VUID-A-1"]})
        self.assertEqual(report["exit_code"], 1)

    def test_nested_runtime_directory_link_tracks_artifact_changes(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory).resolve()
            runtime = build / "runtime"
            runtime.mkdir()
            plugins = build / "plugins"
            plugins.mkdir()
            artifact = plugins / "example.dll"
            artifact.write_bytes(b"before")
            for link, target in ((runtime / "primary", plugins), (runtime / "alias", plugins),
                                 (plugins / "back", runtime)):
                if os.name == "nt":
                    junction = subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(link), str(target)],
                                              capture_output=True, timeout=10)
                    if junction.returncode:
                        self.skipTest(f"junctions unavailable: {junction.stderr!r}")
                else:
                    link.symlink_to(target, target_is_directory=True)
            before = gate.artifact_hashes(build, [], ["runtime"])
            self.assertEqual(set(before), {str(artifact)})
            artifact.write_bytes(b"after")
            after = gate.artifact_hashes(build, [], ["runtime"])
            self.assertNotEqual(before[str(artifact)], after[str(artifact)])

    def test_nested_runtime_link_cannot_add_an_artifact_outside_the_build(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            build = root / "build"
            runtime = build / "runtime" / "nested"
            runtime.mkdir(parents=True)
            external = root / "external"
            external.mkdir()
            (external / "runtime.dll").write_bytes(b"external runtime")
            internal = runtime / "internal.dll"
            internal.write_bytes(b"internal runtime")
            self.assertEqual(set(gate.artifact_hashes(build, [], ["runtime"])), {str(internal)})
            link = runtime / "linked"
            if os.name == "nt":
                junction = subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(link), str(external)],
                                          capture_output=True, timeout=10)
                if junction.returncode:
                    self.skipTest(f"junctions unavailable: {junction.stderr!r}")
            else:
                link.symlink_to(external, target_is_directory=True)
            with self.assertRaisesRegex(gate.GateError, "linked"):
                gate.artifact_hashes(build, [], ["runtime"])

    def test_relative_executable_follows_the_test_working_directory(self):
        for mode in ("default", "absolute", "relative"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as directory:
                build = Path(directory).resolve()
                working = build if mode == "default" else build / "working directory"
                working.mkdir(exist_ok=True)
                executable = working / "probe"
                executable.write_bytes(b"original executable")
                properties = [] if mode == "default" else [{"name": "WORKING_DIRECTORY",
                    "value": str(working if mode == "absolute" else working.relative_to(build))}]
                tests = [{"name": "probe", "command": ["./probe"], "properties": properties}]
                before = gate.artifact_hashes(build, tests, [])
                self.assertIn(str(executable), before)
                executable.write_bytes(b"changed executable")
                self.assertNotEqual(before, gate.artifact_hashes(build, tests, []))

    def test_relative_command_files_follow_the_test_working_directory(self):
        for mode in ("default", "absolute", "relative"):
            for definition in (False, True):
                with self.subTest(mode=mode, definition=definition), tempfile.TemporaryDirectory() as directory:
                    build = Path(directory).resolve()
                    working = build if mode == "default" else build / "working directory"
                    working.mkdir(exist_ok=True)
                    script = working / "probe.py"
                    script.write_text("original", encoding="utf-8")
                    argument = "-DINPUT=probe.py" if definition else "probe.py"
                    properties = [] if mode == "default" else [{
                        "name": "WORKING_DIRECTORY",
                        "value": str(working if mode == "absolute" else working.relative_to(build)),
                    }]
                    command = build / "probe-command"
                    command.write_bytes(b"probe")
                    tests = [{"name": "probe", "command": [str(command), argument], "properties": properties}]
                    before = gate.artifact_hashes(build, tests, [])
                    self.assertIn(str(script.resolve()), before)
                    script.write_text("changed", encoding="utf-8")
                    self.assertNotEqual(before, gate.artifact_hashes(build, tests, []))

    def test_unsupported_platforms_are_refused_before_output_creation(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "evidence"
            arguments = ["--baseline", directory, "0" * 40, "--candidate", directory, "0" * 40,
                         "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture"]
            for module, attribute, value in ((sys, "platform", "cygwin"), (sys, "platform", "msys"), (os, "name", "java")):
                with self.subTest(attribute=attribute, value=value):
                    stderr = io.StringIO()
                    with unittest.mock.patch.object(module, attribute, value), contextlib.redirect_stderr(stderr), \
                            self.assertRaises(SystemExit) as raised:
                        gate.main(arguments)
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn("Cygwin and MSYS", stderr.getvalue())
                    self.assertFalse(output.exists())


@unittest.skipUnless(shutil.which("git"), "requires Git")
class EncodingTests(unittest.TestCase):
    def test_a_non_ascii_source_path_error_reports_as_utf8(self):
        with tempfile.TemporaryDirectory() as temporary:
            repository = Path(temporary).resolve() / "界"
            source = repository / "sub"
            source.mkdir(parents=True)
            subprocess.run(["git", "init", "-q", str(repository)], check=True)
            output = Path(temporary) / "evidence"
            arguments = ["--baseline", str(source), "0" * 40, "--candidate", str(source), "0" * 40,
                         "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture"]
            stderr = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
            with contextlib.redirect_stderr(stderr):
                code = gate.main(arguments)
                stderr.flush()
            self.assertEqual(code, 2)
            self.assertIn(f"validation gate: {source}: must be a source worktree root",
                          stderr.buffer.getvalue().decode("utf-8"))
            self.assertFalse(output.exists())

    def test_a_source_root_outside_the_ansi_code_page_is_accepted(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary).resolve() / "исходники"
            source.mkdir()
            subprocess.run(["git", "init", "-q", str(source)], check=True)
            (source / "file").write_text("fixture\n", encoding="utf-8")
            subprocess.run(["git", "-C", str(source), "add", "."], check=True)
            subprocess.run(["git", "-C", str(source), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                            "commit", "-qm", "fixture"], check=True)
            commit = subprocess.run(["git", "-C", str(source), "rev-parse", "HEAD"], capture_output=True,
                                    check=True).stdout.decode("ascii").strip()
            self.assertEqual(gate.identity(source, commit), {"source": str(source), "commit": commit})


@unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja") and shutil.which("ctest"), "requires CMake, Ninja and CTest")
class FixtureTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()

    def source(self, name, message="pass", test="probe", property_text="", layer=True):
        if PYTHON is None:
            self.skipTest("needs a Python interpreter that is not an App Execution Alias")
        source = self.root / name
        source.mkdir()
        program = 'import os, sys\nfrom pathlib import Path\n'
        program += 'assert os.environ["ANYPS5_REQUIRE_VULKAN"] == "1"\n'
        program += 'assert os.environ["ANYPS5_NO_SHADER_CACHE"] == "1"\n'
        program += 'assert os.environ["VK_INSTANCE_LAYERS"] == "VK_LAYER_KHRONOS_validation"\n'
        program += 'assert os.environ["VK_LOADER_DEBUG"] == "layer"\n'
        program += 'assert os.environ["ANYPS5_GPU"] == "fixture"\n'
        if layer:
            program += 'print(\'[Vulkan Loader] INFO | LAYER:   Insert instance layer "VK_LAYER_KHRONOS_validation" (fixture)\', file=sys.stderr)\n'
        if message == "skip":
            program += 'print("skipped, synthetic unavailable device")\nsys.exit(77)\n'
        elif message == "fail":
            program += 'sys.exit(7)\n'
        elif message == "mutate":
            program += 'with Path(__file__).open("a") as output: output.write("\\n")\n'
        elif message == "large":
            program += 'print("Validation Error: [ VUID-Early-00001 ] synthetic")\n'
            program += 'print("x" * 131072)\n'
            program += 'print("Validation Error: [ VUID-Late-00002 ] synthetic")\n'
        else:
            program += 'print(' + repr(message) + ')\n'
        (source / "probe.py").write_text(program, encoding="utf-8")
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(gate_fixture NONE)\nenable_testing()\n'
            'add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/probe.py" COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/probe.py" "${CMAKE_BINARY_DIR}/probe.py" DEPENDS "${CMAKE_SOURCE_DIR}/probe.py")\n'
            'add_custom_target(fixture DEPENDS "${CMAKE_BINARY_DIR}/probe.py")\n'
            'add_test(NAME ' + test + ' COMMAND ' + PYTHON + ' "${CMAKE_BINARY_DIR}/probe.py")\n'
            'set_tests_properties(' + test + ' PROPERTIES SKIP_RETURN_CODE 77 ' + property_text + ')\n', encoding="utf-8")
        subprocess.run(["git", "init", "-q", str(source)], check=True)
        subprocess.run(["git", "-C", str(source), "add", "."], check=True)
        subprocess.run(["git", "-C", str(source), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                        "-c", "commit.gpgSign=false", "commit", "-qm", "fixture"], check=True)
        return source, gate.git(source, "rev-parse", "HEAD")

    def execute(self, baseline, candidate, *extra):
        output = self.root / "evidence"
        arguments = ["--baseline", str(baseline[0]), baseline[1], "--candidate", str(candidate[0]), candidate[1],
                     "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture", *extra]
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            code = gate.main(arguments)
        report = json.loads((output / "report.json").read_text()) if (output / "report.json").is_file() else None
        return code, report


class TimeoutTests(FixtureTests):
    def test_timeout_reset_property_is_refused_before_running_tests(self):
        baseline = self.source("base-reset")
        candidate = self.source("head-reset", property_text='TIMEOUT_AFTER_MATCH "1;ready"')
        code, report = self.execute(baseline, candidate, "--repeat", "1", "--test-timeout", "1")
        self.assertEqual(code, 2, report)
        self.assertIn("TIMEOUT_AFTER_MATCH", report["error"])
        self.assertEqual(report["iterations"], [])

    def test_a_shorter_ctest_property_remains_usable(self):
        baseline = self.source("base-short", property_text="TIMEOUT 0.5")
        candidate = self.source("head-short", property_text="TIMEOUT 0.5")
        report_text = ('<testsuite><testcase name="probe"><system-err>' + gate.INSERTED_LAYER
                       + '</system-err></testcase></testsuite>')
        ctest_runs = []
        real_run = gate.run

        def run(command, log, environment, timeout):
            if "--output-junit" not in command:
                return real_run(command, log, environment, timeout)
            ctest_runs.append(command)
            Path(command[command.index("--output-junit") + 1]).write_text(report_text, encoding="utf-8")
            return 0

        with unittest.mock.patch.object(gate, "run", run):
            code, report = self.execute(baseline, candidate, "--repeat", "1", "--test-timeout", "1")
        self.assertEqual(code, 0, report)
        self.assertEqual(report["status"], "complete")
        self.assertEqual(len(ctest_runs), 2)
        for command in ctest_runs:
            self.assertEqual(command[command.index("--timeout") + 1], "1.0")

    def test_request_above_thirty_seconds_is_refused_before_output_creation(self):
        with self.assertRaises(SystemExit) as raised:
            self.execute(self.source("base-limit"), self.source("head-limit"), "--test-timeout", "31")
        self.assertEqual(raised.exception.code, 2)
        self.assertFalse((self.root / "evidence").exists())

    def test_ctest_timeout_property_is_checked_before_running_tests(self):
        for value in ("0", "2"):
            with self.subTest(value=value):
                baseline = self.source("base-" + value)
                candidate = self.source("head-" + value, property_text="TIMEOUT " + value)
                code, report = self.execute(baseline, candidate, "--repeat", "1", "--test-timeout", ".05")
                self.assertEqual(code, 2, report)
                self.assertIn("probe: TIMEOUT", report["error"])
                self.assertEqual(report["iterations"], [])
                self.assertEqual(report["status"], "incomplete")
                (self.root / "evidence").rename(self.root / ("evidence-" + value))


class IntegrationTests(FixtureTests):
    def test_pass_builds_both_targets_and_alternates_with_attribution(self):
        code, report = self.execute(self.source("base"), self.source("head"))
        self.assertEqual(code, 0, report)
        self.assertEqual([entry["side"] for entry in report["iterations"]], ["baseline", "candidate", "candidate", "baseline"])
        self.assertEqual(report["status"], "complete")
        for side in ("baseline", "candidate"):
            files = report["builds"][side]["artifact_sha256"]
            self.assertTrue(any(path.endswith("probe.py") for path in files))
            self.assertTrue((self.root / "evidence" / side / "iteration-1.xml").is_file())


    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        baseline = self.source("base-pipe")
        candidate = self.source("head-pipe")
        output = self.root / "evidence"
        arguments = ["--baseline", str(baseline[0]), baseline[1], "--candidate", str(candidate[0]), candidate[1],
                     "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture"]
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        stream = os.fdopen(write_fd, "w", encoding="utf-8")
        errors = io.StringIO()
        try:
            with contextlib.redirect_stdout(stream), contextlib.redirect_stderr(errors):
                code = gate.main(arguments)
            stream.close()
            self.assertEqual(code, 0, errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())
        finally:
            if not stream.closed:
                try:
                    stream.close()
                except OSError:
                    pass

    def test_write_stdout_ignores_absent_stdout(self):
        original = gate.sys.stdout
        try:
            gate.sys.stdout = None
            gate.write_stdout("output")
        finally:
            gate.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = gate.sys.stdout
        try:
            broken = BrokenPipe()
            gate.sys.stdout = broken
            with unittest.mock.patch.object(gate.os, "open", side_effect=OSError(24, "too many open files")):
                gate.write_stdout("output")
            self.assertIsNot(gate.sys.stdout, broken)
            gate.sys.stdout.flush()
        finally:
            gate.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = gate.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            gate.sys.stdout = broken
            with unittest.mock.patch.object(gate.os, "open", return_value=devnull), \
                    unittest.mock.patch.object(gate.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                gate.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(gate.sys.stdout, broken)
            gate.sys.stdout.flush()
        finally:
            gate.sys.stdout = original


class ValidationTests(FixtureTests):
    def test_ctest_success_with_validation_errors_is_a_gate_failure(self):
        code, report = self.execute(self.source("base"), self.source("head", "Validation Error: [ VUID-Fixture-00001 ] synthetic"), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertTrue(all(entry["returncode"] == 0 for entry in report["iterations"]))
        self.assertEqual(report["new_diagnostics"], {"probe": ["VUID-Fixture-00001"]})


class LayerTests(FixtureTests):
    def test_ctest_success_with_missing_layer_is_a_gate_failure(self):
        message = "WARNING: [Loader Message] layer was not found but was requested by env var VK_INSTANCE_LAYERS"
        code, report = self.execute(self.source("base", message), self.source("head"), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertTrue(all(entry["returncode"] == 0 for entry in report["iterations"]))
        self.assertTrue(report["problems"])

    def test_missing_layer_without_severity_is_a_gate_failure(self):
        message = "Layer VK_LAYER_KHRONOS_validation was not found but was requested by env var VK_INSTANCE_LAYERS"
        code, report = self.execute(self.source("base"), self.source("head", message), "--repeat", "1")
        self.assertEqual(code, 1, report)

    def test_ctest_success_without_layer_insertion_is_a_gate_failure(self):
        code, report = self.execute(self.source("base"), self.source("head", layer=False), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertTrue(all(entry["returncode"] == 0 for entry in report["iterations"]))
        self.assertEqual({entry["side"]: entry["tests"]["probe"]["layer_inserted"] for entry in report["iterations"]},
                         {"baseline": True, "candidate": False})


class OutputTests(FixtureTests):
    def test_large_passed_output_retains_early_and_late_validation_messages(self):
        code, report = self.execute(self.source("base"), self.source("head", "large"), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertEqual(report["new_diagnostics"], {"probe": ["VUID-Early-00001", "VUID-Late-00002"]})

    def test_configuration_like_text_does_not_create_a_validation_error(self):
        text = "VUID-Fixture-00001 was not found but was requested by env var VK_INSTANCE_LAYERS"
        code, report = self.execute(self.source("base"), self.source("head", property_text='ENVIRONMENT "GATE_CONFIGURATION_ECHO=' + text + '"'), "--repeat", "1")
        self.assertEqual(code, 0, report)
        self.assertIn(text, (self.root / "evidence/candidate/iteration-1.log").read_text())

    def test_a_skipped_selected_test_is_not_accepted(self):
        code, report = self.execute(self.source("base"), self.source("head", "skip"), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertTrue(report["problems"])


class AttributionTests(FixtureTests):
    def test_relative_script_mutation_invalidates_successful_ctest_results(self):
        baseline, candidate = self.source("base"), self.source("head", "mutate")
        cmake = candidate[0] / "CMakeLists.txt"
        text = cmake.read_text(encoding="utf-8")
        absolute = 'add_test(NAME probe COMMAND ' + PYTHON + ' "${CMAKE_BINARY_DIR}/probe.py")'
        self.assertIn(absolute, text)
        cmake.write_text(text.replace(absolute, 'add_test(NAME probe COMMAND ' + PYTHON + ' probe.py)'), encoding="utf-8")
        subprocess.run(["git", "-C", str(candidate[0]), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                        "-c", "commit.gpgSign=false", "commit", "-qam", "relative fixture"], check=True)
        candidate = candidate[0], gate.git(candidate[0], "rev-parse", "HEAD")
        code, report = self.execute(baseline, candidate, "--repeat", "1")
        self.assertTrue(all(iteration["returncode"] == 0 for iteration in report["iterations"]), report)
        self.assertEqual(report["builds"]["candidate"]["tests"][0]["command"][-1], "probe.py")
        self.assertNotEqual((self.root / "evidence/candidate/build/probe.py").read_bytes(), (candidate[0] / "probe.py").read_bytes())
        self.assertEqual(code, 2, report)
        self.assertIn("artifacts changed", report["error"])

    def test_different_selected_names_stop_before_iterations(self):
        code, report = self.execute(self.source("base"), self.source("head", test="other"))
        self.assertEqual(code, 2, report)
        self.assertEqual(report["iterations"], [])
        self.assertIn("test-name sets differ", report["error"])

    def test_changed_artifact_invalidates_completed_test_results(self):
        code, report = self.execute(self.source("base"), self.source("head", "mutate"), "--repeat", "1")
        self.assertEqual(code, 2, report)
        self.assertIn("artifacts changed", report["error"])


class SetupTests(FixtureTests):
    def test_test_properties_cannot_disable_required_validation(self):
        code, report = self.execute(self.source("base"), self.source("head", property_text='ENVIRONMENT "ANYPS5_REQUIRE_VULKAN=0"'))
        self.assertEqual(code, 2, report)
        self.assertIn("overrides required environment", report["error"])

    def test_test_properties_cannot_override_driver_selection(self):
        code, report = self.execute(self.source("base"), self.source("head", property_text='ENVIRONMENT "VK_DRIVER_FILES=/different/driver.json"'))
        self.assertEqual(code, 2, report)
        self.assertIn("overrides required environment", report["error"])

    def test_mixed_case_environment_follows_host_semantics(self):
        properties = 'ENVIRONMENT "anyps5_no_shader_cache=1;anyps5_require_vulkan=0"'
        code, report = self.execute(self.source("base"), self.source("head", property_text=properties), "--repeat", "1")
        self.assertEqual(code, 2 if os.name == "nt" else 0, report)
        if os.name == "nt":
            self.assertEqual(report["iterations"], [])
            self.assertIn("overrides required environment ANYPS5_REQUIRE_VULKAN", report["error"])

    def test_mixed_case_environment_modification_follows_host_semantics(self):
        properties = 'ENVIRONMENT_MODIFICATION "aNyPs5_GpU=set:different"'
        code, report = self.execute(self.source("base"), self.source("head", property_text=properties), "--repeat", "1")
        self.assertEqual(code, 2 if os.name == "nt" else 0, report)
        if os.name == "nt":
            self.assertEqual(report["iterations"], [])
            self.assertIn("overrides required environment ANYPS5_GPU", report["error"])

    def test_dirty_source_is_rejected_before_output_creation(self):
        baseline, candidate = self.source("base"), self.source("head")
        (candidate[0] / "untracked.txt").write_text("dirty")
        code, report = self.execute(baseline, candidate)
        self.assertEqual(code, 2)
        self.assertIsNone(report)

    def test_wrong_expected_commit_is_rejected_before_output_creation(self):
        baseline, candidate = self.source("base"), self.source("head")
        code, report = self.execute(baseline, (candidate[0], "0" * 40))
        self.assertEqual(code, 2)
        self.assertIsNone(report)

    def test_existing_output_is_preserved(self):
        output = self.root / "evidence"
        output.mkdir()
        marker = output / "keep"
        marker.write_text("existing data")
        code, report = self.execute(self.source("base"), self.source("head"))
        self.assertEqual(code, 2)
        self.assertIsNone(report)
        self.assertEqual(marker.read_text(), "existing data")

    def test_empty_selection_is_a_setup_error(self):
        code, report = self.execute(self.source("base"), self.source("head"), "--tests", "^missing$")
        self.assertEqual(code, 2, report)
        self.assertIn("nonempty unique test names", report["error"])


class CommandTests(FixtureTests):
    def test_unexpected_command_failure_is_retained(self):
        code, report = self.execute(self.source("base"), self.source("head", "fail"), "--repeat", "1")
        self.assertEqual(code, 1, report)
        self.assertTrue(any(entry["returncode"] != 0 for entry in report["iterations"]))

    def test_command_cleanup_removes_descendant_after_parent_exit_and_timeout(self):
        for timeout in (True, False):
            with self.subTest(timeout=timeout):
                marker = self.root / ("timeout-marker" if timeout else "exit-marker")
                ready = marker.with_suffix(".ready")
                deadline = time.time() + 4
                child = f"import time; from pathlib import Path; Path({str(ready)!r}).touch(); time.sleep(max(0, {deadline!r} - time.time())); Path({str(marker)!r}).touch()"
                parent = f"import subprocess,sys,time; from pathlib import Path; subprocess.Popen([sys.executable,'-c',{child!r}])\nwhile not Path({str(ready)!r}).exists(): time.sleep(.01)\n"
                if timeout:
                    parent += "time.sleep(30)\n"
                    with self.assertRaises(subprocess.TimeoutExpired):
                        gate.run([sys.executable, "-c", parent], self.root / "timeout.log", os.environ, 3)
                else:
                    self.assertEqual(gate.run([sys.executable, "-c", parent], self.root / "exit.log", os.environ, 5), 0)
                self.assertTrue(ready.exists())
                time.sleep(max(0, deadline - time.time()) + .1)
                self.assertFalse(marker.exists())

    @contextlib.contextmanager
    def denied_group_kill(self, platform, denied_probes, drain):
        real_killpg = os.killpg
        signals = []

        def killpg(group, number):
            signals.append(number)
            if number == signal.SIGKILL or denied_probes is None or len(signals) <= denied_probes + 1:
                raise PermissionError("not allowed")
            real_killpg(group, number)

        with unittest.mock.patch.object(gate.sys, "platform", platform), \
                unittest.mock.patch.object(gate.os, "killpg", killpg), \
                unittest.mock.patch.object(gate, "DRAIN_SECONDS", drain):
            yield signals

    def run_finished_command(self):
        return gate.run([sys.executable, "-c", "pass"], self.root / "denied.log", os.environ, 5)

    @unittest.skipIf(os.name == "nt", "POSIX process groups")
    def test_darwin_denied_group_kill_reaps_the_command_and_waits_for_its_group(self):
        command = [sys.executable, "-c", "import time; time.sleep(30)"]
        with self.denied_group_kill("darwin", denied_probes=2, drain=5) as signals:
            with self.assertRaises(subprocess.TimeoutExpired):
                gate.run(command, self.root / "denied.log", os.environ, 0.2)
        self.assertEqual(signals, [signal.SIGKILL, 0, 0, 0])

    @unittest.skipIf(os.name == "nt", "POSIX process groups")
    def test_darwin_denied_group_kill_fails_while_the_group_remains(self):
        with self.denied_group_kill("darwin", denied_probes=None, drain=0.2) as signals:
            with self.assertRaisesRegex(gate.GateError, "process group remains after termination"):
                self.run_finished_command()
        self.assertEqual(signals[0], signal.SIGKILL)
        self.assertTrue(signals[1:])
        self.assertEqual(set(signals[1:]), {0})

    @unittest.skipIf(os.name == "nt", "POSIX process groups")
    def test_denied_group_kill_outside_darwin_still_fails(self):
        with self.denied_group_kill("linux", denied_probes=None, drain=0.2) as signals:
            with self.assertRaises(PermissionError):
                self.run_finished_command()
        self.assertEqual(signals, [signal.SIGKILL])

    def test_symlink_loops_are_setup_errors(self):
        try:
            (self.root / "first").symlink_to("second")
            (self.root / "second").symlink_to("first")
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        loop, source = self.root / "first", self.source("base")
        for baseline, output in ((source, loop / "evidence"), ((loop, source[1]), self.root / "evidence")):
            with self.subTest(baseline=baseline[0], output=output):
                arguments = ["--baseline", str(baseline[0]), baseline[1], "--candidate", str(source[0]), source[1],
                             "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture"]
                stderr = io.StringIO()
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                    self.assertEqual(gate.main(arguments), 2)
                self.assertIn("validation gate:", stderr.getvalue())
                self.assertFalse((self.root / "evidence").exists())


@unittest.skipUnless(os.name == "nt", "Windows job containment")
class ContainmentTests(unittest.TestCase):
    def setUp(self):
        import ctypes
        from ctypes import wintypes
        self.ctypes = ctypes
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        self.kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self.kernel32.OpenProcess.restype = wintypes.HANDLE
        self.kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        self.kernel32.WaitForSingleObject.restype = wintypes.DWORD
        self.kernel32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
        self.kernel32.TerminateProcess.restype = wintypes.BOOL
        self.kernel32.TerminateProcess.argtypes = (wintypes.HANDLE, wintypes.UINT)
        self.kernel32.CloseHandle.restype = wintypes.BOOL
        self.kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)

    def watch(self, pid):
        handle = self.kernel32.OpenProcess(0x00100001, False, pid)
        if not handle:
            raise self.ctypes.WinError(self.ctypes.get_last_error())
        self.addCleanup(self.kernel32.CloseHandle, handle)
        self.addCleanup(self.kill, handle)
        return handle

    def kill(self, handle):
        self.kernel32.TerminateProcess(handle, 1)
        self.kernel32.WaitForSingleObject(handle, 2000)

    def is_dead(self, handle, timeout):
        return self.kernel32.WaitForSingleObject(handle, int(timeout * 1000)) == 0

    def wait_for_file(self, path, timeout=10.0):
        deadline = time.monotonic() + timeout
        while not path.exists():
            if time.monotonic() >= deadline:
                self.fail(f"timed out waiting for {path}")
            time.sleep(0.01)

    def read_pid(self, path, timeout=10.0):
        deadline = time.monotonic() + timeout
        while True:
            with contextlib.suppress(OSError, ValueError):
                text = path.read_text(encoding="utf-8")
                if text.endswith("\n"):
                    return int(text)
            if time.monotonic() >= deadline:
                self.fail(f"timed out reading {path}")
            time.sleep(0.01)

    def repo(self, name):
        source = self.root / name
        source.mkdir()
        (source / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.20)\nproject(p NONE)\n", encoding="utf-8")
        subprocess.run(["git", "init", "-q", str(source)], check=True)
        subprocess.run(["git", "-C", str(source), "add", "."], check=True)
        subprocess.run(["git", "-C", str(source), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                        "-c", "commit.gpgSign=false", "commit", "-qm", "fixture"], check=True)
        return source, gate.git(source, "rev-parse", "HEAD")

    def test_job_assignment_failure_kills_suspended_child_and_propagates(self):
        if hasattr(gate, "guard"):
            gate.guard()
        marker = self.root / "assign-marker"
        spawned = []
        real_popen = subprocess.Popen
        real_win32 = gate.win32
        current = gate.KERNEL32.GetCurrentProcess() if hasattr(gate.KERNEL32, "GetCurrentProcess") else None

        def popen(*args, **kwargs):
            process = real_popen(*args, **kwargs)
            if kwargs.get("creationflags") == gate.CREATE_SUSPENDED:
                spawned.append(self.watch(process.pid))
            return process

        def win32(name, *arguments, **kwargs):
            if name == "AssignProcessToJobObject" and arguments[1] != current:
                raise OSError("synthetic assign failure")
            return real_win32(name, *arguments, **kwargs)

        with unittest.mock.patch.object(subprocess, "Popen", popen), unittest.mock.patch.object(gate, "win32", win32):
            with self.assertRaisesRegex(OSError, "synthetic assign failure"):
                gate.run([sys.executable, "-c", f"from pathlib import Path; Path({str(marker)!r}).touch()"],
                         self.root / "assign.log", os.environ, 5)
            self.assertEqual(len(spawned), 1)
            self.assertTrue(self.is_dead(spawned[0], 2.0))
            self.assertFalse(marker.exists())
            if shutil.which("git"):
                baseline, candidate = self.repo("assign-base"), self.repo("assign-head")
                output = self.root / "assign-evidence"
                arguments = ["--baseline", str(baseline[0]), baseline[1], "--candidate", str(candidate[0]), candidate[1],
                             "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture",
                             "--cmake", sys.executable]
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(gate.main(arguments), 2)
                report = json.loads((output / "report.json").read_text(encoding="utf-8"))
                self.assertIn("synthetic assign failure", report["error"])
                self.assertEqual(len(spawned), 2)
                self.assertTrue(self.is_dead(spawned[1], 2.0))

    def test_keyboard_interrupt_during_sliced_wait_cleans_up_tree(self):
        ready = self.root / "interrupt.ready"
        marker = self.root / "interrupt.marker"
        child = f"import time; from pathlib import Path; Path({str(ready)!r}).touch(); time.sleep(1); Path({str(marker)!r}).touch()"
        parent = (f"import subprocess, sys, time; from pathlib import Path; subprocess.Popen([sys.executable, '-c', {child!r}])\n"
                  f"while not Path({str(ready)!r}).exists(): time.sleep(.01)\ntime.sleep(30)\n")
        calls = 0
        real_wait = subprocess.Popen.wait

        def sliced_wait(process, timeout=None):
            nonlocal calls
            calls += 1
            if calls == 1:
                self.wait_for_file(ready)
                return real_wait(process, timeout=0.05)
            if calls == 2:
                raise KeyboardInterrupt
            return real_wait(process, timeout=timeout)

        with unittest.mock.patch.object(subprocess.Popen, "wait", sliced_wait):
            with self.assertRaises(KeyboardInterrupt):
                gate.run([sys.executable, "-c", parent], self.root / "interrupt.log", os.environ, 30)
        self.assertTrue(ready.exists())
        time.sleep(1.2)
        self.assertFalse(marker.exists())

    def test_surviving_job_processes_fail_normal_exit_and_preserve_timeout(self):
        real_popen = subprocess.Popen
        real_win32 = gate.win32
        real_close = getattr(gate, "close", None)
        ignore_terminate = False
        jobs = set()
        processes = []

        def cleanup_process(process):
            self.kill(int(process._handle))
            with contextlib.suppress(OSError, subprocess.TimeoutExpired):
                process.wait(timeout=2)

        def popen(*args, **kwargs):
            process = real_popen(*args, **kwargs)
            processes.append(process)
            self.addCleanup(cleanup_process, process)
            return process

        def close(handle):
            if ignore_terminate and handle in jobs:
                return
            real_close(handle)

        def win32(name, *arguments, **kwargs):
            if name == "TerminateJobObject" and ignore_terminate:
                return 1
            if name == "CloseHandle" and ignore_terminate and arguments[0] in jobs:
                return 1
            if name == "QueryInformationJobObject":
                if hasattr(gate, "Accounting"):
                    self.ctypes.cast(arguments[2], self.ctypes.POINTER(gate.Accounting)).contents.active = 1
                return 1
            result = real_win32(name, *arguments, **kwargs)
            if name == "CreateJobObjectW":
                jobs.add(result)
                self.addCleanup(self.kernel32.CloseHandle, result)
            return result

        with contextlib.ExitStack() as stack:
            stack.enter_context(unittest.mock.patch.object(gate, "DRAIN_SECONDS", 0.2, create=True))
            stack.enter_context(unittest.mock.patch.object(subprocess, "Popen", popen))
            stack.enter_context(unittest.mock.patch.object(gate, "win32", win32))
            if real_close is not None:
                stack.enter_context(unittest.mock.patch.object(gate, "close", close))
            with self.assertRaisesRegex(gate.GateError, "survived job termination"):
                gate.run([sys.executable, "-c", "pass"], self.root / "survive.log", os.environ, 5)
            ignore_terminate = True
            started = time.monotonic()
            with self.assertRaises(subprocess.TimeoutExpired):
                gate.run([sys.executable, "-c", "import time; time.sleep(5)"], self.root / "survive-timeout.log", os.environ, 0.2)
            self.assertLess(time.monotonic() - started, 2.0)

    def test_killing_gate_process_terminates_active_command_tree(self):
        ready = self.root / "killed-gate.ready"
        marker = self.root / "killed-gate.marker"
        pids = self.root / "killed-gate.pids"
        tools_dir = str(Path(__file__).resolve().parents[1])
        child = f"import time; from pathlib import Path; Path({str(ready)!r}).touch(); time.sleep(1); Path({str(marker)!r}).touch()"
        parent = (f"import os, subprocess, sys, time; from pathlib import Path\n"
                  f"descendant = subprocess.Popen([sys.executable, '-c', {child!r}])\n"
                  f"Path({str(pids)!r}).write_text(f'{{os.getpid()}} {{descendant.pid}}', encoding='utf-8')\n"
                  f"while not Path({str(ready)!r}).exists(): time.sleep(.01)\ntime.sleep(30)\n")
        runner_code = (f"import os, sys; from pathlib import Path; sys.path.insert(0, {tools_dir!r}); "
                       f"import vulkan_validation_gate as gate; "
                       f"gate.run([sys.executable, '-c', {parent!r}], Path({str(self.root / 'killed-gate.log')!r}), os.environ, 30)")
        runner = subprocess.Popen([sys.executable, "-c", runner_code])
        self.watch(runner.pid)
        self.wait_for_file(ready)
        self.wait_for_file(pids)
        for pid in map(int, pids.read_text(encoding="utf-8").split()):
            self.watch(pid)
        self.kernel32.TerminateProcess(int(runner._handle), 1)
        runner.wait(timeout=5)
        time.sleep(2.0)
        self.assertFalse(marker.exists())

    def test_guard_job_kills_suspended_child_when_gate_dies_before_containment(self):
        tools_dir = str(Path(__file__).resolve().parents[1])
        script = self.root / "guard_probe.py"
        script.write_text(
            "import os, sys, time\nfrom pathlib import Path\n"
            f"sys.path.insert(0, {tools_dir!r})\nimport vulkan_validation_gate as gate\n"
            "if sys.argv[1] == '0':\n    gate.guard = lambda: None\n"
            "def stop_before_job(pid):\n"
            "    Path(sys.argv[2]).write_text(f'{pid}\\n', encoding='utf-8')\n"
            "    deadline = time.monotonic() + 30\n"
            "    while time.monotonic() < deadline and not Path(sys.argv[4]).exists():\n"
            "        time.sleep(.01)\n"
            "    os._exit(1)\n"
            "gate.contain = stop_before_job\n"
            "gate.run([sys.executable, '-c', 'import time; time.sleep(60)'], Path(sys.argv[3]), os.environ, 30)\n",
            encoding="utf-8")
        for guarded in ("1", "0"):
            with self.subTest(guarded=guarded):
                pid_file = self.root / f"guard-{guarded}.pid"
                release = self.root / f"guard-{guarded}.release"
                probe = subprocess.Popen([sys.executable, str(script), guarded, str(pid_file),
                                          str(self.root / f"guard-{guarded}.log"), str(release)])
                self.watch(probe.pid)
                child = self.watch(self.read_pid(pid_file))
                release.touch()
                self.assertEqual(probe.wait(timeout=10), 1)
                if guarded == "1":
                    self.assertTrue(self.is_dead(child, 2.0))
                else:
                    self.assertFalse(self.is_dead(child, 0.3))
                    self.kill(child)
                    self.assertTrue(self.is_dead(child, 2.0))

    def test_replay_comparison_guard_kills_child_before_trial_containment(self):
        tools_dir = str(Path(__file__).resolve().parents[1])
        script = self.root / "replay_guard_probe.py"
        script.write_text(
            "import os, sys, time\nfrom pathlib import Path\n"
            f"sys.path.insert(0, {tools_dir!r})\nimport frame_replay_compare as replay\n"
            "def stop_before_job(pid):\n"
            "    Path(sys.argv[1]).write_text(f'{pid}\\n', encoding='utf-8')\n"
            "    deadline = time.monotonic() + 15\n"
            "    while time.monotonic() < deadline and not Path(sys.argv[2]).exists():\n"
            "        time.sleep(.01)\n"
            "    os._exit(19)\n"
            "replay.processes.contain = stop_before_job\n"
            "replay.execute_replay_trial([sys.executable, '-c', 'pass'], Path(sys.argv[3]), os.environ.copy(), 5, 1024)\n",
            encoding="utf-8")
        pid_file, release = self.root / "replay.pid", self.root / "replay.release"
        probe = subprocess.Popen([sys.executable, str(script), str(pid_file), str(release), str(self.root / "trial")])
        self.watch(probe.pid)
        child = self.watch(self.read_pid(pid_file))
        release.touch()
        self.assertEqual(probe.wait(timeout=10), 19)
        self.assertTrue(self.is_dead(child, 2.0), "suspended replay survived comparison runner exit")

    def test_unexpected_resume_suspend_count_fails_and_kills_child(self):
        spawned = []
        real_popen = subprocess.Popen
        real_win32 = gate.win32

        def popen(*args, **kwargs):
            process = real_popen(*args, **kwargs)
            if kwargs.get("creationflags") == gate.CREATE_SUSPENDED:
                spawned.append(self.watch(process.pid))
            return process

        def win32(name, *arguments, **kwargs):
            if name == "ResumeThread":
                return 2
            return real_win32(name, *arguments, **kwargs)

        with unittest.mock.patch.object(subprocess, "Popen", popen), unittest.mock.patch.object(gate, "win32", win32):
            with self.assertRaisesRegex(gate.GateError, r"\b2\b"):
                gate.run([sys.executable, "-c", "pass"], self.root / "resume.log", os.environ, 0.5)
        self.assertEqual(len(spawned), 1)
        self.assertTrue(self.is_dead(spawned[0], 2.0))

    def test_job_information_structures_match_win32_layout(self):
        pointer = self.ctypes.sizeof(self.ctypes.c_void_p)
        self.assertEqual(self.ctypes.sizeof(gate.Limits), 144 if pointer == 8 else 112)
        self.assertEqual(gate.Limits.flags.offset, 16)
        self.assertEqual(gate.Limits.io.offset, 64 if pointer == 8 else 48)
        self.assertEqual(gate.Limits.memory.offset, 112 if pointer == 8 else 96)
        self.assertEqual(self.ctypes.sizeof(gate.Accounting), 48)
        self.assertEqual(gate.Accounting.active.offset, 40)


@unittest.skipUnless(os.name == "nt", "Windows job containment")
class NestedContainmentTests(FixtureTests):
    def probe_source(self, name, body):
        source, _ = self.source(name)
        program = ('import os, subprocess, sys, time\nfrom pathlib import Path\n'
                   'print(\'[Vulkan Loader] INFO | LAYER:   Insert instance layer "VK_LAYER_KHRONOS_validation" (fixture)\', file=sys.stderr)\n'
                   + body)
        (source / "probe.py").write_text(program, encoding="utf-8")
        subprocess.run(["git", "-C", str(source), "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                        "-c", "commit.gpgSign=false", "commit", "-qam", "custom probe"], check=True)
        return source, gate.git(source, "rev-parse", "HEAD")

    def unlink_once_released(self, path, timeout=30.0):
        deadline = time.monotonic() + timeout
        while True:
            try:
                path.unlink()
                return
            except PermissionError:
                if time.monotonic() >= deadline:
                    return
            time.sleep(0.01)

    def test_ctest_descendant_with_devnull_stdio_is_terminated_after_test_exit(self):
        ready = self.root / "nested.ready"
        marker = self.root / "nested.marker"
        child = f"import time; from pathlib import Path; held = open({str(marker)!r}, 'w'); Path({str(ready)!r}).touch(); time.sleep(300)"
        body = (f"subprocess.Popen([sys.executable, '-c', {child!r}], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
                f"while not Path({str(ready)!r}).exists(): time.sleep(.01)\n")
        code, report = self.execute(self.source("nested-base"), self.probe_source("nested-head", body), "--repeat", "1")
        self.assertEqual(code, 0, report)
        self.assertTrue(ready.exists())
        self.unlink_once_released(marker)
        self.assertFalse(marker.exists())

    def test_breakaway_is_refused_directly_and_contained_under_ctest(self):
        direct_marker = self.root / "breakaway-direct.marker"
        direct_status = self.root / "breakaway-direct.status"
        direct_child = f"from pathlib import Path; Path({str(direct_marker)!r}).touch()"
        direct_parent = (
            f"import subprocess, sys; from pathlib import Path\n"
            f"try:\n"
            f"    subprocess.Popen([sys.executable, '-c', {direct_child!r}], stdin=subprocess.DEVNULL, "
            f"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=0x01000000)\n"
            f"    Path({str(direct_status)!r}).write_text('spawned', encoding='utf-8')\n"
            f"except OSError as error:\n"
            f"    Path({str(direct_status)!r}).write_text(str(error.winerror), encoding='utf-8')\n")
        interpreter = getattr(sys, "_base_executable", sys.executable)
        self.assertEqual(gate.run([interpreter, "-c", direct_parent], self.root / "breakaway-direct.log", os.environ, 10), 0)
        self.assertEqual(direct_status.read_text(encoding="utf-8"), "5")
        self.assertFalse(direct_marker.exists())

        ready = self.root / "breakaway-ctest.ready"
        ctest_marker = self.root / "breakaway-ctest.marker"
        ctest_child = f"import time; from pathlib import Path; held = open({str(ctest_marker)!r}, 'w'); Path({str(ready)!r}).touch(); time.sleep(300)"
        body = (f"subprocess.Popen([sys.executable, '-c', {ctest_child!r}], stdin=subprocess.DEVNULL, "
                f"stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=0x01000000)\n"
                f"while not Path({str(ready)!r}).exists(): time.sleep(.01)\n")
        code, report = self.execute(self.source("breakaway-base"), self.probe_source("breakaway-head", body), "--repeat", "1")
        self.assertEqual(code, 0, report)
        self.assertTrue(ready.exists())
        self.unlink_once_released(ctest_marker)
        self.assertFalse(ctest_marker.exists())



class ArgumentTests(unittest.TestCase):
    def test_positive_accepts_finite_positive_numbers(self):
        self.assertEqual(gate.positive("2.5"), 2.5)

    def test_positive_refuses_zero_negative_and_non_finite_values(self):
        for value in ("0", "-1", "nan", "inf"):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                gate.positive(value)

    def refuse(self, extra, message):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "evidence"
            arguments = ["--baseline", directory, "0" * 40, "--candidate", directory, "0" * 40,
                         "--output", str(output), "--target", "fixture", "--tests", ".*", "--gpu", "fixture", *extra]
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                gate.main(arguments)
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(f"error: {message}", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_repeat_below_one_is_refused_before_output_creation(self):
        for value in ("0", "-3"):
            with self.subTest(value=value):
                self.refuse(["--repeat", value], "--repeat must be positive")

    def test_cmake_arguments_other_than_cache_definitions_are_refused_before_output_creation(self):
        for value in ("-GNinja", "-DNAME", "-D1NAME=value", "-Dname:bool=ON", "CMAKE_BUILD_TYPE=Debug"):
            with self.subTest(value=value):
                self.refuse([f"--cmake-arg={value}"], "--cmake-arg accepts only -D cache definitions")
        self.refuse(["--cmake-arg=-DNAME=ON", "--cmake-arg=-UNAME"], "--cmake-arg accepts only -D cache definitions")



class IdentityTests(unittest.TestCase):
    def make_repo(self, directory):
        root = Path(directory).resolve()
        subprocess.run(["git", "-C", str(root), "init", "-q"], check=True)
        subprocess.run(["git", "-C", str(root), "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                        "commit", "-q", "--allow-empty", "-m", "base"], check=True)
        head = subprocess.run(["git", "-C", str(root), "rev-parse", "HEAD"], capture_output=True,
                              text=True, check=True).stdout.strip()
        return root, head

    def test_identity_refuses_an_abbreviated_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            root, _ = self.make_repo(directory)
            with self.assertRaisesRegex(gate.GateError, "full lowercase"):
                gate.identity(root, "abc123")

    def test_identity_refuses_an_uppercase_non_hex_or_short_commit(self):
        for expected in ("A" * 40, "g" * 40, "0" * 39):
            with self.subTest(expected=expected), self.assertRaisesRegex(gate.GateError, "full lowercase"):
                gate.identity(Path("."), expected)

    def test_identity_refuses_a_head_that_differs(self):
        with tempfile.TemporaryDirectory() as directory:
            root, _ = self.make_repo(directory)
            with self.assertRaisesRegex(gate.GateError, "HEAD differs"):
                gate.identity(root, "0" * 40)

    def test_identity_accepts_the_expected_clean_head(self):
        with tempfile.TemporaryDirectory() as directory:
            root, head = self.make_repo(directory)
            self.assertEqual(gate.identity(root, head), {"source": str(root), "commit": head})

    def test_identity_accepts_a_root_that_ends_in_whitespace(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source "
            source.mkdir()
            root, head = self.make_repo(source)
            self.assertEqual(gate.identity(root, head), {"source": str(root), "commit": head})



class CacheTests(unittest.TestCase):
    def test_cache_values_reads_typed_entries_and_skips_comments(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            (build / "CMakeCache.txt").write_text(
                "\ufeff# comment: ignored\n"
                "CMAKE_BUILD_TYPE:STRING=Release\n"
                "ANYPS5_GPU:BOOL=ON\n"
                "//doc:STRING=skipped\n", encoding="utf-8")
            self.assertEqual(gate.cache_values(build),
                             {"CMAKE_BUILD_TYPE": "Release", "ANYPS5_GPU": "ON"})



class SaveTests(unittest.TestCase):
    def test_save_writes_a_newline_terminated_json_report(self):
        with tempfile.TemporaryDirectory() as directory:
            gate.save(Path(directory), {"exit_code": 0})
            text = (Path(directory) / "report.json").read_text(encoding="utf-8")
            self.assertTrue(text.endswith("\n"))
            self.assertEqual(json.loads(text), {"exit_code": 0})
class WaitTests(unittest.TestCase):
    class FinishingProcess:
        def __init__(self):
            self.calls = 0
            self.args = ["cmd"]

        def wait(self, timeout):
            self.calls += 1
            if self.calls == 1:
                raise subprocess.TimeoutExpired(self.args, timeout)
            return 3

    class StuckProcess(FinishingProcess):
        def wait(self, timeout):
            raise subprocess.TimeoutExpired(self.args, timeout)

    def test_wait_in_slices_returns_the_exit_code_after_a_slice_times_out(self):
        process = self.FinishingProcess()
        self.assertEqual(gate.wait_in_slices(process, 5), 3)
        self.assertEqual(process.calls, 2)

    def test_wait_in_slices_raises_once_the_deadline_passes(self):
        with self.assertRaises(subprocess.TimeoutExpired):
            gate.wait_in_slices(self.StuckProcess(), 0.05)

class ParseReportTests(unittest.TestCase):
    def report(self, text):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        path = Path(directory.name) / "report.xml"
        path.write_text(text, encoding="utf-8")
        return path

    def test_parse_report_flags_expected_tests_that_did_not_run(self):
        path = self.report('<testsuite><testcase name="a"><system-out>'
                           'Insert instance layer "VK_LAYER_KHRONOS_validation"</system-out></testcase></testsuite>')
        results, problems = gate.parse_report(path, ["a", "b"])
        self.assertEqual(sorted(results), ["a"])
        self.assertTrue(any("missing=['b']" in problem for problem in problems))

    def test_parse_report_refuses_a_duplicate_test_name(self):
        path = self.report('<testsuite><testcase name="a"/><testcase name="a"/></testsuite>')
        with self.assertRaisesRegex(gate.GateError, "duplicate testcase name"):
            gate.parse_report(path, ["a"])


if __name__ == "__main__":
    unittest.main()
