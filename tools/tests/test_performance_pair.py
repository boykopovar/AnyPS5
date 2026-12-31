import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import performance_pair
import pr_labels


MAIN, CHANGE = "a" * 12, "b" * 12

RELINKER = r'''#!{python}
import pathlib, sys
target = pathlib.Path(sys.argv[-1])
target.write_text(pathlib.Path(__file__).with_name("title.py").read_text())
target.chmod(0o755)
'''

TITLE = r'''#!{python}
import gzip, json, os, pathlib, signal, sys, time
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
directory = pathlib.Path(os.environ["APS5_TRACE_DIR"])
save = pathlib.Path("_sd/slot")
failure = pathlib.Path({failure!r})
if "APS5_TRACE_FRAMES" in os.environ and failure.exists():
    failure.unlink()
    sys.exit(3)
if "APS5_TRACE_FRAMES" in os.environ:
    pid, commit, interval = os.getpid(), "{commit}", {interval}
    name = f"aps5-trace-{{commit}}-{{pid}}.json.gz"
    events = [
        {{"name": "process_name", "ph": "M", "ts": 0.0, "pid": pid, "tid": 0, "args": {{"name": "AnyPS5"}}}},
        {{"name": "thread_name", "ph": "M", "ts": 0.0, "pid": pid, "tid": 1, "args": {{"name": "presenter"}}}},
        {{"name": "Driver.Present", "ph": "X", "ts": -10.0, "dur": 20.0, "pid": pid, "tid": 1}},
        {{"name": "present", "ph": "i", "ts": 0.0, "pid": pid, "tid": 1, "args": {{"present": 3}}}},
        {{"name": "present", "ph": "i", "ts": interval * 1000, "pid": pid, "tid": 1, "args": {{"present": 4}}}}]
    (directory / name).write_bytes(gzip.compress(json.dumps({{"traceEvents": events}}).encode()))
    summary = {{
        "commit": commit, "dirty": False,
        "env": {{key: "<path>" if "/" in value else value for key, value in os.environ.items() if key.startswith("APS5_")}},
        "gpu": "GPU", "driver": "Driver", "os": "OS", "resolution": "1920x1080", "title_id": "PPSA00001", "title": save.read_text() + pathlib.Path("_sd_mem/u1/slot0.bin").read_text() if save.exists() else "Fixture",
        "content_version": "01.000.000", "window": {{"spec": "frames 3:2", "first_present": 3, "ms": interval * 2}}, "presents": 2,
        "frame_ms": {{"p50": interval, "p90": interval, "p99": interval, "max": interval}}, "gpu_busy_ms_per_present": 5.0,
        "worker_busy_pct": {{}}, "phase_totals_ms": {{}}, "top_phases_ms_per_frame": {{}}, "trace_dropped": False, "trace": name}}
    (directory / "aps5-summary.jsonl").write_text(json.dumps(summary) + "\n")
time.sleep(60)
'''


def summary(commit, interval=20.0, **changes):
    return {"commit": commit, "dirty": False, "env": {"APS5_TRACE_FRAMES": "3:2"}, "gpu": "GPU", "driver": "Driver", "os": "OS",
            "resolution": "1920x1080", "title_id": "PPSA00001", "title": "Fixture", "content_version": "01.000.000",
            "window": {"spec": "frames 3:2", "first_present": 3, "ms": interval * 2}, "presents": 2,
            "frame_ms": {"p50": interval, "p90": interval, "p99": interval, "max": interval}, "gpu_busy_ms_per_present": 5.0,
            "worker_busy_pct": {}, "phase_totals_ms": {}, "top_phases_ms_per_frame": {}, "trace_dropped": False,
            "trace": f"aps5-trace-{commit}-42.json.gz", **changes}


def run(commit, interval=20.0, **changes):
    record = summary(commit, interval, **changes)
    return {"line": json.dumps(record), "summary": record, "trace": Path(record["trace"]), "warnings": [], "commit": commit}


def pair(before=(20.0, 21.0), after=(10.0, 11.0)):
    return {"main": [run(MAIN, value) for value in before], "change": [run(CHANGE, value) for value in after]}


def repository(root):
    def git(*args):
        return subprocess.run(["git", "-C", str(root), "-c", "user.name=T", "-c", "user.email=t@example.com", "-c", "commit.gpgsign=false",
                               *args], check=True, capture_output=True, text=True).stdout.strip()

    root.mkdir(parents=True)
    git("init", "-q", "-b", "main")
    git("commit", "-q", "--allow-empty", "-m", "initial")
    return git


class OrderAndChecks(unittest.TestCase):
    def test_order_alternates_which_build_runs_first(self):
        self.assertEqual(performance_pair.capture_order(3), ["main", "change", "change", "main", "main", "change"])

    def test_matching_captures_pass(self):
        performance_pair.check_captures(pair(), {"main": MAIN + "0" * 28, "change": CHANGE + "0" * 28})

    def test_capture_from_another_commit_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "change capture 1 ran commit b+, not c+"):
            performance_pair.check_captures(pair(), {"main": MAIN, "change": "c" * 40})

    def test_unknown_commit_is_rejected(self):
        captures = pair()
        captures["main"][0] = run("")
        with self.assertRaisesRegex(ValueError, "main capture 1 ran commit"):
            performance_pair.check_captures(captures, {"main": MAIN, "change": CHANGE})

    def test_dirty_or_unknown_tree_is_rejected(self):
        for dirty in (True, None):
            captures = pair()
            captures["change"][1] = run(CHANGE, dirty=dirty)
            with self.subTest(dirty=dirty), self.assertRaisesRegex(ValueError, "change capture 2 ran a build with local changes"):
                performance_pair.check_captures(captures, {})

    def test_first_capture_alone_is_checked(self):
        performance_pair.check_captures({"main": [run(MAIN)], "change": []}, {"main": MAIN})
        with self.assertRaisesRegex(ValueError, "main capture 1 ran commit"):
            performance_pair.check_captures({"main": [run(MAIN)], "change": []}, {"main": CHANGE})

    def test_other_machine_is_rejected(self):
        captures = pair()
        captures["change"][1] = run(CHANGE, gpu="Other")
        with self.assertRaisesRegex(ValueError, "change capture 2 differs from main capture 1 in gpu"):
            performance_pair.check_captures(captures, {})

    def test_same_commit_on_both_sides_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "both sides ran commit"):
            performance_pair.check_captures({"main": [run(MAIN)] * 2, "change": [run(MAIN)] * 2}, {})


class Report(unittest.TestCase):
    def test_report_passes_the_label_check_with_one_line_of_each_build(self):
        captures = pair()
        text = performance_pair.render(captures, "menu | <b>", performance_pair.capture_order(2))
        self.assertTrue(pr_labels.has_numbers(text))
        self.assertEqual([line for line in text.splitlines() if line.startswith("{")],
                         [captures[side][0]["line"] for side in performance_pair.SIDES])
        self.assertIn("menu &#124; &lt;b&gt;", text)
        self.assertIn("| p50 frame interval | 20.50 (20.00 to 21.00) | 10.50 (10.00 to 11.00) | -10.00 (-48.8%) | separate |", text)

    def test_overlapping_ranges_are_named(self):
        text = performance_pair.render(pair((20.0, 24.0), (19.0, 21.0)), "menu", ["main"])
        self.assertIn("-2.00 (-9.1%) | overlap |", text)

    def test_chance_of_separate_ranges_is_stated(self):
        for count, chance in ((2, "33.3%"), (4, "2.9%")):
            with self.subTest(count=count):
                text = performance_pair.render(pair((20.0,) * count, (10.0,) * count), "menu", ["main"])
                self.assertIn(f"is separate by chance {chance} of the time", text)

    def test_zero_baseline_has_no_percentage(self):
        captures = {"main": [run(MAIN, gpu_busy_ms_per_present=0.0)] * 2, "change": [run(CHANGE)] * 2}
        self.assertIn("| +5.00 | separate |", performance_pair.render(captures, "menu", ["main"]))


class Commits(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        self.project = repository(root / "project")
        self.base = self.project("rev-parse", "HEAD")
        self.project("checkout", "-q", "-b", "topic")
        self.project("commit", "-q", "--allow-empty", "-m", "change")
        self.changed = self.project("rev-parse", "HEAD")
        self.project("update-ref", "refs/pull/7/head", self.changed)
        self.project("checkout", "-q", "main")
        self.project("branch", "-q", "-D", "topic")
        self.project("commit", "-q", "--allow-empty", "-m", "later")
        limit = mock.patch.object(performance_pair, "WINDOWS_SOURCE_LIMIT", 1000)
        limit.start()
        self.addCleanup(limit.stop)
        self.clone = root / "clone"
        repository(self.clone)("remote", "add", "upstream", str(root / "project"))

    def test_pull_request_is_compared_with_its_merge_base(self):
        self.assertEqual(performance_pair.resolve_commits(self.clone, "upstream", 7, None, None), (self.base, self.changed))

    def test_named_baseline_replaces_the_merge_base(self):
        later = self.project("rev-parse", "main")
        self.assertEqual(performance_pair.resolve_commits(self.clone, "upstream", 7, None, "upstream/main"), (later, self.changed))

    def test_change_without_commits_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "same commit"):
            performance_pair.resolve_commits(self.clone, "upstream", None, "upstream/main", None)

    def test_missing_remote_is_named(self):
        with self.assertRaisesRegex(ValueError, "no remote named origin"):
            performance_pair.resolve_commits(self.clone, "origin", 7, None, None)

    def test_remote_without_the_pull_request_is_named(self):
        with self.assertRaisesRegex(ValueError, "has no pull request 8; add the project repository as a remote named upstream"):
            performance_pair.resolve_commits(self.clone, "upstream", 8, None, None)

    def test_origin_is_the_default_without_an_upstream_remote(self):
        subprocess.run(["git", "-C", str(self.clone), "remote", "rename", "upstream", "origin"], check=True, capture_output=True)
        self.assertEqual(performance_pair.resolve_commits(self.clone, None, 7, None, None), (self.base, self.changed))

    def commit_file(self, name):
        tracked = Path(self.project("rev-parse", "--show-toplevel")) / name
        tracked.parent.mkdir(exist_ok=True)
        tracked.write_text("one\n")
        self.project("add", name)
        self.project("commit", "-q", "-m", "file")

    def test_sparse_repository_gets_a_complete_checkout(self):
        self.commit_file("cmake/file")
        _, commit = performance_pair.resolve_commits(self.clone, "upstream", None, "upstream/main", "upstream/main~1")
        for command in (("checkout", "-q", "--detach", commit), ("sparse-checkout", "set", "tools")):
            subprocess.run(["git", "-C", str(self.clone), *command], check=True, capture_output=True)
        self.assertFalse((self.clone / "cmake").exists())
        root = self.clone.parent / "out"
        root.mkdir()
        self.assertTrue((performance_pair.checkout(self.clone, root, commit) / "cmake/file").is_file())

    def test_deleted_checkout_is_created_again(self):
        root = self.clone.parent / "out"
        root.mkdir()
        _, commit = performance_pair.resolve_commits(self.clone, "upstream", 7, None, None)
        source = performance_pair.checkout(self.clone, root, commit)
        source.rename(root / "elsewhere")
        self.assertEqual(performance_pair.checkout(self.clone, root, commit), source)
        self.assertTrue(source.is_dir())

    def test_shallow_clone_without_a_merge_base_is_named(self):
        shallow = self.clone.parent / "shallow"
        subprocess.run(["git", "clone", "-q", "--depth", "1", (self.clone.parent / "project").resolve().as_uri(), str(shallow)],
                       check=True, capture_output=True)
        with self.assertRaisesRegex(ValueError, "no common commit .* git fetch --unshallow"):
            performance_pair.resolve_commits(shallow, None, 7, None, None)

    def test_checkout_is_reused_and_rejects_local_changes(self):
        self.commit_file("file")
        _, commit = performance_pair.resolve_commits(self.clone, "upstream", None, "upstream/main", "upstream/main~1")
        root = self.clone.parent / "out"
        root.mkdir()
        source = performance_pair.checkout(self.clone, root, commit)
        self.assertEqual(performance_pair.checkout(self.clone, root, commit), source)
        (source / "file").write_text("two\n")
        with self.assertRaisesRegex(ValueError, "local changes"):
            performance_pair.checkout(self.clone, root, commit)
        subprocess.run(["git", "-C", str(source), "checkout", "-q", "--", "file"], check=True, capture_output=True)
        performance_pair.checkout(self.clone, root, commit)
        (source / "added.cpp").touch()
        with self.assertRaisesRegex(ValueError, "files of its own"):
            performance_pair.checkout(self.clone, root, commit)


class Build(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(temporary.name)

    def test_build_with_other_options_starts_afresh(self):
        sources = {"main": Path("one"), "change": Path("two")}
        with (mock.patch.object(performance_pair.subprocess, "run", return_value=mock.Mock(returncode=0)),
              contextlib.redirect_stdout(io.StringIO())):
            performance_pair.build(sources, ["-DA=1"])
            for name in ("one", "two"):
                (Path(name) / "build/CMakeCache.txt").touch()
            performance_pair.build(sources, ["-DA=1"])
            self.assertTrue(Path("one/build/CMakeCache.txt").exists() and Path("two/build/CMakeCache.txt").exists())
            performance_pair.build(sources, [])
            self.assertFalse(Path("one/build/CMakeCache.txt").exists() or Path("two/build/CMakeCache.txt").exists())
            Path("one/build/performance-pair-options.json").unlink()
            Path("one/build/CMakeCache.txt").touch()
            performance_pair.build(sources, [])
            self.assertFalse(Path("one/build/CMakeCache.txt").exists())

    def test_long_source_path_is_rejected_on_windows(self):
        commit = "a" * 40
        for length, message in ((57, "stop"), (58, "71 characters.*shorter --out")):
            root = Path("r" * length)
            with (self.subTest(length=length), mock.patch.object(performance_pair, "os") as system,
                  mock.patch.object(performance_pair, "git", side_effect=ValueError("stop")),
                  self.assertRaisesRegex(ValueError, message)):
                system.name = "nt"
                performance_pair.checkout(Path("repo"), root, commit)

    def test_cmake_arguments_follow_the_defaults(self):
        with (mock.patch.object(performance_pair.subprocess, "run", return_value=mock.Mock(returncode=0)) as called,
              contextlib.redirect_stdout(io.StringIO())):
            builds = performance_pair.build({"main": Path("one"), "change": Path("two")}, ["-DCMAKE_CXX_COMPILER=clang++"])
        self.assertEqual(builds, {"main": Path("one/build"), "change": Path("two/build")})
        commands = [call.args[0] for call in called.call_args_list]
        self.assertEqual([command[2] for command in commands[:2]], ["one", "two"])
        for configure in commands[:2]:
            self.assertEqual(configure[-1], "-DCMAKE_CXX_COMPILER=clang++")
            self.assertIn("-DCMAKE_CXX_COMPILER=g++", configure)
        one, two = str(Path("one/build")), str(Path("two/build"))
        self.assertEqual([command[2:-1] for command in commands[2:]],
                         [[one], [one, "--target", "libs"], [two], [two, "--target", "libs"]])

    def test_first_failure_stops_the_build_and_names_the_side(self):
        for codes, message in (([0, 1], "the change build failed: cmake -S two .*OFF$"),
                               ([0, 0, 0, 1], "the main build failed: cmake --build .* libs --parallel; if a newer main builds, merge it")):
            with (self.subTest(message), contextlib.redirect_stdout(io.StringIO()),
                  mock.patch.object(performance_pair.subprocess, "run", side_effect=[mock.Mock(returncode=code) for code in codes]),
                  self.assertRaisesRegex(RuntimeError, message)):
                performance_pair.build({"main": Path("one"), "change": Path("two")}, [])


class Preflight(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        package = self.root / "games/PPSA00001"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").touch()
        (package / "sce_sys/param.json").write_text(json.dumps({"titleId": "PPSA00001", "contentVersion": "01.000.000"}))
        environment = mock.patch.dict(os.environ)
        environment.start()
        self.addCleanup(environment.stop)
        for name in ("ANYPS5_NO_SHADER_CACHE", "MESA_SHADER_CACHE_DISABLE", "__GL_SHADER_DISK_CACHE"):
            os.environ.pop(name, None)
        for target, name, value in ((sys.stdout, "isatty", True), (sys.stderr, "isatty", True)):
            patch = mock.patch.object(target, name, return_value=value, create=True)
            patch.start()
            self.addCleanup(patch.stop)

    def refused(self, *extra, title="PPSA00001", scene="menu", window=("--trace-frames", "3:2"), out="out", found=lambda name: name):
        errors = io.StringIO()
        errors.isatty = lambda: True
        with mock.patch.object(performance_pair, "resolve_commits", side_effect=RuntimeError("started the build")), \
                mock.patch.object(performance_pair.shutil, "which", side_effect=found), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as stop:
            performance_pair.main([title, "--games", str(self.root / "games"), "--pull", "7", "--scene", scene, *window,
                                   "--out", str(self.root / out), *extra])
        self.assertEqual(stop.exception.code, 2)
        return errors.getvalue()

    def test_valid_request_reaches_the_build(self):
        self.assertIn("started the build", self.refused())
        self.assertIn("started the build", self.refused(window=("--trace-seconds", "30:10"), out="."))

    def test_mistakes_are_named_before_the_build(self):
        (self.root / "titles.json").write_text(json.dumps({"PPSA00001": {"files": {"_sd/slot": {"content": "slot"}}}}))
        (self.root / "empty").mkdir()
        for message, options in (
                ("no extracted package of PPSA00002", {"title": "PPSA00002"}),
                ("--scene needs", {"scene": " "}),
                ("not found on PATH: ninja", {"found": lambda name: None if name == "ninja" else name}),
                ("window ends after 70 s but the title is closed after 60 s", {"window": ("--trace-seconds", "60:10")}),
                ("is inside --games", {"out": "games"}),
                ("is inside --games", {"out": "games/pair"})):
            with self.subTest(message):
                self.assertIn(message, self.refused(**options))
        for message, extra in (("does not hold: slot", ("--titles", str(self.root / "titles.json"))),
                               ("has no files under _sd or _sd_mem", ("--saves", str(self.root / "empty")))):
            with self.subTest(message):
                self.assertIn(message, self.refused(*extra))

    def test_disabled_shader_cache_is_refused_before_the_build(self):
        with mock.patch.dict(os.environ, {"ANYPS5_NO_SHADER_CACHE": "1"}):
            self.assertIn("requires enabled shader caches", self.refused())
        (self.root / "titles.json").write_text(json.dumps({"PPSA00001": {"env": {"MESA_SHADER_CACHE_DISABLE": "true"}}}))
        self.assertIn("requires enabled shader caches", self.refused("--titles", str(self.root / "titles.json")))

    @unittest.skipIf(os.name == "nt", "Windows has no such file names")
    def test_save_name_that_a_run_refuses_is_named_before_the_build(self):
        (self.root / "saves/_sd").mkdir(parents=True)
        (self.root / "saves/_sd/slot:1").touch()
        self.assertIn("_sd/slot:1 must be a relative path", self.refused("--saves", str(self.root / "saves")))

    def test_replaced_compiler_is_not_required(self):
        self.assertIn("started the build", self.refused("--cmake-arg=-DCMAKE_C_COMPILER=clang", "--cmake-arg=-DCMAKE_CXX_COMPILER:STRING=clang++",
                                                        found=lambda name: None if name in ("gcc", "g++") else name))

    @unittest.skipIf(os.name == "nt", "Windows opens its own console")
    def test_redirected_output_is_refused_before_the_build(self):
        with mock.patch.object(sys.stdout, "isatty", return_value=False, create=True):
            self.assertIn("without redirecting", self.refused())


class Arguments(unittest.TestCase):
    def rejected(self, *extra, title="PPSA00001"):
        output = io.StringIO()
        with contextlib.redirect_stderr(output), self.assertRaises(SystemExit) as raised:
            performance_pair.main([title, "--games", "games", "--out", "out", "--scene", "menu", *extra])
        self.assertEqual(raised.exception.code, 2)
        return output.getvalue()

    def test_invalid_arguments_are_named(self):
        window = ("--trace-frames", "3:2")
        self.assertIn("--rounds must be at least 2", self.rejected("--pull", "7", *window, "--rounds", "1"))
        self.assertIn("need --pull or --candidate", self.rejected("--builds", "a", "b", *window, "--baseline", "main"))
        for option in ("--seconds", "--warmup-seconds"):
            self.assertIn(f"argument {option}: ", self.rejected("--pull", "7", *window, option, "0"))
        self.assertIn("--retries must not be negative", self.rejected("--pull", "7", *window, "--retries", "-1"))
        self.assertIn("is not a title ID", self.rejected("--pull", "7", *window, title="../x"))
        self.assertIn("window must be", self.rejected("--pull", "7", "--trace-frames", "3"))


@unittest.skipUnless(sys.platform == "linux", "the fixture title is a Linux script")
class EndToEnd(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve() / "dossier \u00e9t\u00e9"
        package = self.root / "games" / "PPSA00001"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").write_bytes(b"\x7fELF" + bytes(60))
        (package / "sce_sys/param.json").write_text(json.dumps({
            "titleId": "PPSA00001", "contentVersion": "01.000.000",
            "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": "Fixture"}}}))
        self.builds = [self.make_build("one", 20.0), self.make_build("two", 10.0)]

    def make_build(self, name, interval, commit=None):
        git = repository(self.root / name)
        git("commit", "-q", "--allow-empty", "-m", name)
        directory = self.root / name / "build"
        relinker = directory / "core/relinker/relinker"
        relinker.parent.mkdir(parents=True)
        (directory / "core/libs/libs").mkdir(parents=True)
        (directory / "core/libs/libs/libmimalloc.so").touch()
        (directory / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={self.root / name}\n")
        relinker.write_text(RELINKER.format(python=sys.executable))
        relinker.chmod(0o755)
        commit = commit or git("rev-parse", "--short=12", "HEAD")
        relinker.with_name("title.py").write_text(TITLE.format(python=sys.executable, commit=commit, interval=interval, failure=str(self.root / "fail")))
        return directory

    def result(self):
        directory, = (self.root / "out").glob("result-*")
        return directory

    def invoke(self, *extra):
        command = [sys.executable, str(performance_pair.TOOLS / "performance_pair.py"), "PPSA00001", "--games", str(self.root / "games"),
                   "--builds", *map(str, self.builds), "--trace-frames", "3:2", "--rounds", "2", "--warmup-seconds", "1", "--seconds", "20",
                   "--scene", "main menu", "--out", str(self.root / "out"), *extra]
        controller, terminal = os.openpty()
        with os.fdopen(controller, "rb", buffering=0) as reader:
            process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=terminal, stderr=terminal)
            os.close(terminal)
            output = b""
            while True:
                try:
                    block = reader.read(65536)
                except OSError:
                    break
                if not block:
                    break
                output += block
            return process.wait(timeout=30), output.decode(errors="replace")

    def test_two_builds_produce_a_report_that_passes_the_label_check(self):
        code, output = self.invoke()
        self.assertEqual(code, 0, output)
        text = (self.result() / "report.md").read_text()
        self.assertTrue(pr_labels.has_numbers(text))
        self.assertIn("| p50 frame interval | 20.00 (20.00 to 20.00) | 10.00 (10.00 to 10.00) | -10.00 (-50.0%) | separate |", text)
        self.assertIn("in the order main, change, change, main", text)
        self.assertNotIn("Repeated", text)
        self.assertEqual(len(list(self.result().glob("digest-*.md"))), 4)
        self.assertEqual(output.count("aps5-trace-"), 4)
        commits = [json.loads(line)["commit"] for line in (self.result() / "summaries.txt").read_text().splitlines()]
        self.assertEqual([commits[0], commits[2]], [commits[1], commits[3]])
        self.assertNotEqual(commits[0], commits[2])

    def test_saves_reach_every_capture_and_one_failed_capture_is_repeated(self):
        for name, text in (("_sd/slot", "Level "), ("_sd_mem/u1/slot0.bin", "3")):
            path = self.root / "saves" / name
            path.parent.mkdir(parents=True)
            path.write_text(text)
        (self.root / "fail").touch()
        code, output = self.invoke("--saves", str(self.root / "saves"))
        self.assertEqual(code, 0, output)
        lines = (self.result() / "summaries.txt").read_text().splitlines()
        self.assertEqual([json.loads(line)["title"] for line in lines], ["Level 3"] * 4)
        self.assertIn("Repeated because the attempt did not complete: main capture 1.", (self.result() / "report.md").read_text())

    def test_failed_capture_is_named_when_no_retry_is_left(self):
        (self.root / "fail").touch()
        code, output = self.invoke("--retries", "0")
        self.assertEqual(code, 2, output)
        self.assertRegex(output, r"main capture 1 is (incomplete|invalid): .* \(the title ended with exit code 3\); see run1")
        self.assertNotIn("capture 2 of 4", output)

    def test_stale_library_is_rejected(self):
        self.builds[1] = self.make_build("three", 10.0, commit="0" * 12)
        code, output = self.invoke()
        self.assertEqual(code, 2, output)
        self.assertIn("change capture 1 ran commit 000000000000", output)
        self.assertNotIn("capture 3 of 4", output)
        self.assertEqual(list(self.result().iterdir()), [])


if __name__ == "__main__":
    unittest.main()
