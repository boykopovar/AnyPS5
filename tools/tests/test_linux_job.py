import contextlib
import importlib.util
import io
import re
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (ROOT / ".github" / "workflows" / "build-linux.yml").read_text(encoding="utf-8")


def load(name):
    spec = importlib.util.spec_from_file_location(f"linux_job_{name}", ROOT / "tools" / "linux-job" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


run = load("run")
inside = load("inside")

LOG = """98% tests passed, 3 tests failed out of 200

Total Test time (real) =  12.00 sec

The following tests FAILED:
\t 12 - slow_one (Timeout)                                 agc
\t 40 - broken (Failed)
\t 41 - crashed (Subprocess aborted)
Errors while running CTest
"""


def junit(*cases):
    return "<testsuite>" + "".join(f'<testcase name="{name}" status="{status}">{body}</testcase>' for name, status, body in cases) + "</testsuite>"


class Runs(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.results = Path(folder.name)
        patch = mock.patch.object(inside, "RESULTS", self.results)
        patch.start()
        self.addCleanup(patch.stop)
        self.commands = []

    def job(self, *reports, save_cache=False):
        reports = iter(reports)
        job = inside.Job(mock.Mock(commit="c" * 40, parallel=3, save_cache=save_cache))

        def execute(name, *command, environment=None, **_):
            self.commands.append((name, command, environment))
            if name.startswith("skips-"):
                with (self.results / f"{name}.log").open("wb") as log:
                    return subprocess.run([sys.executable, ROOT / "tools" / "check_skips.py", command[-1]], stdout=log, stderr=subprocess.STDOUT).returncode
            status, log, report = next(reports)
            (self.results / f"{name}-ctest.log").write_text(log, encoding="utf-8")
            if report is not None:
                (self.results / f"{name}.xml").write_text(report, encoding="utf-8")
            return status
        job.run = execute
        return job

    def verdict(self, job):
        with contextlib.redirect_stdout(io.StringIO()):
            try:
                job.test()
            except inside.Stop as stop:
                return stop.status, str(stop)
        return inside.PASSED, None

    def listed(self, *lines):
        return "The following tests FAILED:\n" + "".join(f"\t{line}\n" for line in lines)


class VerdictTests(Runs):
    def test_reads_the_failed_tests(self):
        self.assertEqual(inside.failures(LOG), {"slow_one": (12, "Timeout"), "broken": (40, "Failed"), "crashed": (41, "Subprocess aborted")})

    def test_passes(self):
        job = self.job((0, "", junit(("a", "run", ""))))
        self.assertEqual(self.verdict(job), (inside.PASSED, None))
        self.assertEqual([name for name, *_ in self.commands], ["tests", "skips-tests"])

    def test_a_timeout_that_passes_alone_is_reported_and_passes(self):
        job = self.job((8, self.listed("12 - slow (Timeout)"), junit(("slow", "fail", "<failure/>"))), (0, "", junit(("slow", "run", ""))))
        self.assertEqual(self.verdict(job), (inside.PASSED, None))
        self.assertEqual(job.summary["passed_when_run_alone"], ["slow"])
        name, command, environment = self.commands[1]
        self.assertEqual(name, "timeouts-alone")
        self.assertIn("0,0,0,12", command)
        self.assertEqual(environment["CTEST_PARALLEL_LEVEL"], "1")

    def test_a_timeout_that_repeats_fails(self):
        log = self.listed("12 - slow (Timeout)")
        job = self.job((8, log, junit(("slow", "fail", "<failure/>"))), (8, log, junit(("slow", "fail", "<failure/>"))))
        self.assertEqual(self.verdict(job)[0], inside.FAILED)
        self.assertEqual(job.summary["failed"], {"slow": "Timeout"})

    def test_a_timeout_that_is_skipped_alone_fails(self):
        job = self.job((8, self.listed("12 - slow (Timeout)"), junit(("slow", "fail", "<failure/>"))),
                       (0, "", junit(("slow", "notrun", '<skipped message="SKIP_RETURN_CODE=77"/><system-out>skipped, no display</system-out>'))))
        self.assertEqual(self.verdict(job), (inside.FAILED, "failed tests"))
        self.assertEqual(job.summary["passed_when_run_alone"], [])
        self.assertEqual(job.summary["failed"], {"slow": "Timeout, then skipped alone"})

    def test_a_failed_download_is_not_a_failed_commit(self):
        for text, status in (("CMake Error at cmake/FfmpegPackage.cmake:20 (message):\n  Could not\n  download the FFmpeg package", inside.NOT_TESTED), ("CMake Error: broken", inside.FAILED)):
            job = self.job()
            job.run = lambda name, *_, **__: (self.results / f"{name}.log").write_text(text, encoding="utf-8")
            with self.subTest(text), contextlib.redirect_stdout(io.StringIO()), self.assertRaises(inside.Stop) as stop:
                job.need("configure", "cmake")
            self.assertEqual(stop.exception.status, status)

    def test_a_failure_is_not_run_again(self):
        job = self.job((8, self.listed("12 - slow (Timeout)", "40 - broken (Failed)"), junit(("slow", "fail", "<failure/>"), ("broken", "fail", "<failure/>"))),
                       (0, "", junit(("slow", "run", ""))))
        self.assertEqual(self.verdict(job)[0], inside.FAILED)
        self.assertEqual(job.summary["failed"], {"broken": "Failed"})
        self.assertIn("0,0,0,12", self.commands[1][1])

    def test_an_unexpected_skip_fails(self):
        job = self.job((0, "", junit(("a", "notrun", '<skipped message="SKIP_RETURN_CODE=77"/><system-out>skipped, not in the mood</system-out>'))))
        self.assertEqual(self.verdict(job), (inside.FAILED, "unexpected skips"))

    def test_an_unexpected_skip_in_the_second_run_fails(self):
        job = self.job((8, self.listed("12 - slow (Timeout)"), junit(("slow", "fail", "<failure/>"))),
                       (0, "", junit(("slow", "notrun", '<skipped message="SKIP_RETURN_CODE=77"/><system-out>skipped, not in the mood</system-out>'))))
        self.assertEqual(self.verdict(job), (inside.FAILED, "failed tests and unexpected skips"))

    def test_a_ctest_error_without_a_failed_test_fails(self):
        self.assertEqual(self.verdict(self.job((1, "No tests were found!!!", junit())))[0], inside.FAILED)

    def test_a_missing_report_fails(self):
        self.assertEqual(self.verdict(self.job((1, "", None)))[0], inside.FAILED)

    def test_a_killed_ctest_is_not_a_failed_commit(self):
        for status in (-9, 137, 247):
            with self.subTest(status):
                self.assertEqual(self.verdict(self.job((status, "", None)))[0], inside.NOT_TESTED)

    def test_only_a_run_that_saves_writes_the_cache(self):
        self.assertEqual(self.job().environment["CCACHE_READONLY"], "1")
        self.assertNotIn("CCACHE_READONLY", self.job(save_cache=True).environment)


class ContainerTests(unittest.TestCase):
    def command(self, **settings):
        options = mock.Mock(**{"engine": "docker", "save_cache": False, "parallel": None, **settings})
        return run.container(options, "image", "name", "c" * 40, "/inputs", ["--device", "/dev/udmabuf"])

    def test_has_no_privileges_or_secrets(self):
        command = self.command()
        self.assertNotIn("--privileged", command)
        self.assertNotIn("--env", command)
        self.assertEqual(command[command.index("--cap-drop") + 1], "ALL")
        volumes = [command[index + 1] for index, word in enumerate(command) if word == "--volume"]
        self.assertEqual(len(volumes), 2)
        self.assertTrue(all(volume.endswith(":ro") for volume in volumes), volumes)

    def test_passes_the_device_the_dma_buf_tests_need(self):
        with tempfile.NamedTemporaryFile() as file, mock.patch.object(run, "DEVICE", Path(file.name)):
            group = str(Path(file.name).stat().st_gid)
            self.assertEqual(run.device("docker"), ["--device", file.name, "--group-add", group])
            self.assertEqual(run.device("/usr/bin/podman"), ["--device", file.name, "--group-add", "keep-groups"])
            with mock.patch.object(run.os, "access", return_value=False), self.assertRaises(run.NotTested):
                run.device("podman")
        with mock.patch.object(run, "DEVICE", Path(file.name)), self.assertRaises(run.NotTested):
            run.device("docker")

    def test_save_cache_makes_only_the_cache_writable(self):
        command = self.command(save_cache=True)
        writable = [command[index + 1] for index, word in enumerate(command) if word == "--volume" and not command[index + 1].endswith(":ro")]
        self.assertEqual(writable, [f"{run.CACHE}:/ccache"])
        self.assertEqual(command[-1], "--save-cache")

    def test_the_container_gets_the_commit_without_the_local_configuration(self):
        with tempfile.TemporaryDirectory() as folder:
            repo, inputs = Path(folder) / "repo", Path(folder) / "inputs"
            inputs.mkdir(mode=0o700)
            git = ["git", "-c", "user.name=test", "-c", "user.email=test@localhost", "-C", str(repo)]
            subprocess.run(["git", "init", "--quiet", str(repo)], check=True)
            (repo / "file").write_text("tested", encoding="utf-8")
            subprocess.run([*git, "add", "file"], check=True)
            subprocess.run([*git, "commit", "--quiet", "-m", "tested"], check=True)
            commit = run.output("git", "rev-parse", "HEAD", cwd=repo)
            subprocess.run([*git, "commit", "--quiet", "--amend", "--allow-empty", "-m", "newer"], check=True)
            subprocess.run([*git, "remote", "add", "origin", "https://user:secret@example.invalid/repo"], check=True)
            run.stage(repo, commit, inputs)
            self.assertEqual(run.output("git", "rev-parse", "tested", cwd=inputs / "repo.git"), commit)
            self.assertEqual(run.output("git", "show", "tested:file", cwd=inputs / "repo.git"), "tested")
            self.assertFalse([path for path in inputs.rglob("*") if path.is_file() and b"secret" in path.read_bytes()])
            self.assertTrue(all(path.stat().st_mode & 0o004 for path in [inputs, *inputs.rglob("*")]))

    def test_the_results_go_to_a_folder_that_does_not_exist_yet(self):
        with tempfile.TemporaryDirectory() as folder:
            engine, results = Path(folder) / "engine", Path(folder) / "missing" / "results"
            engine.write_text('#!/bin/sh\ncase $1 in run) exit 1;; cp) mkdir "$3" && echo {} > "$3/summary.json";; esac\n', encoding="utf-8")
            engine.chmod(0o755)
            with mock.patch.object(run, "device", return_value=[]), mock.patch.object(run, "stage"), mock.patch.object(run, "output", return_value="c" * 40), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(run.main(["--engine", str(engine), "--output", str(results)]), run.FAILED)
            self.assertTrue((results / "summary.json").exists())

    def test_a_stopped_run_removes_its_container(self):
        with tempfile.TemporaryDirectory() as folder:
            engine, started, removed = (Path(folder) / name for name in ("engine", "started", "removed"))
            engine.write_text(f'#!/bin/sh\ncase $1 in run) touch "{started}"; exec sleep 20;; rm) touch "{removed}";; esac\n', encoding="utf-8")
            engine.chmod(0o755)
            script = ("import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); import run; run.device = lambda *_: []; run.stage = lambda *_: None; "
                      "run.output = lambda *_, **__: 'c' * 40; sys.exit(run.main(['--engine', sys.argv[2], '--output', sys.argv[3]]))")
            process = subprocess.Popen([sys.executable, "-c", script, ROOT / "tools" / "linux-job", engine, Path(folder) / "results"], stderr=subprocess.PIPE)
            end = time.monotonic() + 15
            while not started.exists() and process.poll() is None and time.monotonic() < end:
                time.sleep(0.01)
            process.terminate()
            message = process.communicate(timeout=15)[1]
            self.assertTrue(removed.exists())
            self.assertEqual((process.returncode, message), (run.NOT_TESTED, b"not tested: stopped by SIGTERM\n"))

    def test_keeps_the_bytes_of_a_path(self):
        self.assertEqual(run.output("printf", r"caf\351").encode("utf-8", "surrogateescape"), b"caf\xe9")

    def test_an_unknown_commit_is_not_tested(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors:
            self.assertEqual(run.main(["not-a-commit", "--repo", str(ROOT)]), run.NOT_TESTED)
        self.assertIn("not tested", errors.getvalue())


class WorkflowTests(unittest.TestCase):
    def test_reads_the_linker_version(self):
        self.assertEqual(set(run.wild(WORKFLOW)), {"WILD_VERSION", "WILD_SHA256"})
        with self.assertRaises(run.NotTested):
            run.wild("nothing")

    def test_configures_like_the_linux_job(self):
        configure = re.search(r"^  CONFIGURE: >-\n((?:    .*\n)+)", WORKFLOW, re.MULTILINE)[1].split()
        command = re.search(r"^      - run: cmake -S \. -B build \$CONFIGURE (.*)$", WORKFLOW, re.MULTILINE)[1]
        flags = configure + [flag.strip('"').replace("$LINKER_FLAGS", inside.LINKER) for flag in command.split()]
        self.assertEqual(sorted(flags), sorted(inside.CONFIGURE))

    def test_tests_like_the_linux_job(self):
        step = WORKFLOW[WORKFLOW.index("- name: Run the tests"):WORKFLOW.index("- run: python3 tools/check_skips.py")]
        environment = dict(re.findall(r"^          (\w+): (\S+)$", step[step.index("        env:"):], re.MULTILINE))
        self.assertEqual(environment, inside.TEST_ENVIRONMENT)
        command = re.search(r"python3 tools/select_tests\.py ctest build (.*)$", step, re.MULTILINE)[1]
        self.assertEqual(command.split(), ['"${test_load[@]}"', *inside.CTEST, "--output-log", "ctest.log", "--output-junit", "ctest.xml"])

    def test_has_every_check_of_the_linux_job(self):
        source = (ROOT / "tools" / "linux-job" / "inside.py").read_text(encoding="utf-8")
        for tool in set(re.findall(r"tools/\w+\.(?:py|sh)", WORKFLOW)) - {"tools/compile_slot.sh"}:
            self.assertIn(tool, source)
        checks = re.findall(r"python3 (tools/check_\w+\.py)(.*)$", WORKFLOW, re.MULTILINE)
        self.assertEqual(checks, [("tools/check_test_registration.py", " build"), ("tools/check_skips.py", " build/ctest.xml")])


if __name__ == "__main__":
    unittest.main()
