import contextlib
import io
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from datetime import date
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import progress
import progress_history

OPCODES = Path("core/shader/recompiler/RdnaDecoder/include/RdnaDecoder/RdnaOpcode.hpp")
PROGRESS_HISTORY_TEST_SHARDS = 6


def commit(root, day, message, body, time="12:00:00Z"):
    library = root / "core/libs/prx/libSceExample"
    library.mkdir(parents=True, exist_ok=True)
    (library / "Export.cpp").write_text(body, encoding="utf-8")
    (root / OPCODES).parent.mkdir(parents=True, exist_ok=True)
    (root / OPCODES).write_text("enum class RdnaOpcode : int {\n    SEndpgm,\n};\n", encoding="utf-8")
    env = {**os.environ, "GIT_AUTHOR_DATE": f"{day}T{time}", "GIT_COMMITTER_DATE": f"{day}T{time}"}
    subprocess.run(["git", "-C", str(root), "-c", "core.safecrlf=false", "add", "-A"], check=True)
    subprocess.run(["git", "-C", str(root), "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", message],
                   check=True, env=env)


class HistoryCsvTests(unittest.TestCase):
    def test_invalid_destinations_preserve_existing_report_set(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            names = ("history.json", "history.svg", "history.html", "badge-week.svg", "history.csv")
            metric = {"done": 1, "total": 2, "percent": 50}
            points = [{"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric}]
            for index, blocked_name in enumerate(names):
                with self.subTest(destination=blocked_name):
                    output = root / str(index)
                    output.mkdir()
                    previous = {}
                    for name in names:
                        path = output / name
                        if name == blocked_name:
                            path.mkdir()
                        else:
                            path.write_bytes(("preserved " + name).encode())
                            previous[path] = (path.read_bytes(), path.stat().st_mtime_ns)
                    stdout, stderr = io.StringIO(), io.StringIO()
                    with patch.object(progress_history, "collect", return_value=points) as collect, contextlib.redirect_stdout(stdout), \
                            contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                        progress_history.main([str(output), "--csv"])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn(str(output / blocked_name), stderr.getvalue())
                    self.assertNotIn("Traceback", stderr.getvalue())
                    self.assertEqual(stdout.getvalue(), "")
                    self.assertTrue((output / blocked_name).is_dir())
                    self.assertEqual({path: (path.read_bytes(), path.stat().st_mtime_ns) for path in previous}, previous)
                    collect.assert_not_called()

    def test_dangling_csv_link_preserves_reports_and_allows_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            destination = output / "history.csv"
            target = output / "missing.csv"
            try:
                destination.symlink_to(target.name)
            except OSError as error:
                self.skipTest(f"cannot create filesystem symlink: {error}")
            previous = {}
            for name in ("history.json", "history.svg", "history.html", "badge-week.svg"):
                path = output / name
                path.write_bytes(("preserved " + name).encode())
                previous[path] = (path.read_bytes(), path.stat().st_mtime_ns)
            stderr = io.StringIO()
            metric = {"done": 1, "total": 2, "percent": 50}
            points = [{"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric}]
            with patch.object(progress_history, "collect", return_value=points) as collect, contextlib.redirect_stderr(stderr), \
                    self.assertRaises(SystemExit) as raised:
                progress_history.main([str(output), "--csv"])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(destination), stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            collect.assert_not_called()
            self.assertTrue(destination.is_symlink())
            self.assertFalse(target.exists())
            self.assertEqual({path: (path.read_bytes(), path.stat().st_mtime_ns) for path in previous}, previous)
            destination.unlink()
            with patch.object(progress_history, "collect", return_value=points), contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([str(output), "--csv"])
            self.assertEqual(json.loads((output / "history.json").read_text(encoding="utf-8")), points)
            self.assertIn("2026-01-01," + "a" * 40, destination.read_text(encoding="utf-8"))

    def test_valid_csv_link_is_preserved_when_its_target_is_replaced(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            target = output / "published.csv"
            target.write_bytes(b"old report")
            destination = output / "history.csv"
            try:
                destination.symlink_to(target.name)
            except OSError as error:
                self.skipTest(f"cannot create filesystem symlink: {error}")
            metric = {"done": 1, "total": 2, "percent": 50.0}
            points = [{"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric}]
            with patch.object(progress_history, "collect", return_value=points), contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([str(output), "--csv"])
            self.assertTrue(destination.is_symlink())
            self.assertEqual(destination.resolve(), target)
            self.assertIn("2026-01-01," + "a" * 40, target.read_text(encoding="utf-8"))

    def test_csv_staging_failure_preserves_every_report_and_allows_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            names = ("history.json", "history.svg", "history.html", "badge-week.svg", "history.csv")
            for name in names:
                (output / name).write_bytes(("previous " + name).encode("utf-8"))
            previous = {path: path.read_bytes() for path in output.iterdir()}
            metric = {"done": 1, "total": 2, "percent": 50.0}
            points = [{"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric}]
            original_writer = progress_history.csv.writer

            class FailingWriter:
                def __init__(self, stream):
                    self.writer = original_writer(stream)
                    self.rows = 0

                def writerow(self, row):
                    self.rows += 1
                    if self.rows == 2:
                        raise OSError("final CSV row failed")
                    return self.writer.writerow(row)

            stderr = io.StringIO()
            with patch.object(progress_history, "collect", return_value=points), \
                    patch.object(progress_history.csv, "writer", side_effect=FailingWriter), \
                    contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                progress_history.main([str(output), "--csv"])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("final CSV row failed", stderr.getvalue())
            self.assertEqual({path: path.read_bytes() for path in previous}, previous)
            self.assertEqual(list(output.glob(".history-*")), [])

            with patch.object(progress_history, "collect", return_value=points), contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([str(output), "--csv"])
            self.assertEqual(json.loads((output / "history.json").read_text(encoding="utf-8")), points)
            self.assertIn("2026-01-01," + "a" * 40, (output / "history.csv").read_text(encoding="utf-8"))
            self.assertTrue(all(path.read_bytes() != content for path, content in previous.items()))

    def test_csv_alias_and_write_failure_are_usage_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            commit(root, "2026-01-01", "one", "int APS5_VABI A() { return 0; }\n")
            output = root / "reports"
            output.mkdir()
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                (output / "history.csv").mkdir()
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                    progress_history.main([str(output), "--csv"])
                self.assertEqual(error.exception.code, 2)
                (output / "history.csv").rmdir()
                (output / "history.json").write_bytes(b"preserve original")
                os.link(output / "history.json", output / "history.csv")
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                    progress_history.main([str(output), "--csv"])
                self.assertEqual(error.exception.code, 2)
                self.assertEqual((output / "history.json").read_bytes(), b"preserve original")

    def test_csv_matches_real_git_json_and_cache_alias(self):
        import csv
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            commit(root, "2026-01-01", "one", "int APS5_VABI A() { return 0; }\n")
            commit(root, "2026-01-02", "two", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n")
            commit(root, "2026-01-03", "empty", "")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                output = root / "reports"
                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main([str(output)])
                self.assertFalse((output / "history.csv").exists())
                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main([str(output), "--csv", "--cache", str(root / "cache.json")])
                points = json.loads((output / "history.json").read_text())
                self.assertEqual(ET.parse(output / "badge-week.svg").getroot().tag, "{http://www.w3.org/2000/svg}svg")
                with (output / "history.csv").open(newline="") as stream:
                    rows = list(csv.DictReader(stream))
                self.assertEqual(len(rows), 3)
                self.assertEqual(points[-1]["libraries"], {"done": 0, "total": 0, "percent": 0})
                for row, point in zip(rows, points):
                    self.assertEqual(row["date"], point["date"])
                    self.assertEqual(row["commit"], point["commit"])
                    for name in ("libraries", "shaders"):
                        for key in ("done", "total", "percent"):
                            self.assertEqual(float(row[f"{name}_{key}"]), point[name][key])
                    self.assertEqual(row["shader_metric"], point["shader_metric"])
                original = (output / "history.csv").read_bytes()
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                    progress_history.main([str(output), "--csv", "--cache", str(output / "history.csv")])
                self.assertEqual((output / "history.csv").read_bytes(), original)

    def test_csv_includes_optional_gfx1013_counts(self):
        import csv
        metric = {"done": 1, "total": 2, "percent": 50.0}
        points = [
            {"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric},
            {"date": "2026-01-02", "commit": "b" * 40, "libraries": metric, "shaders": metric,
             "gfx1013": {"done": 0, "total": 8, "percent": 0.0}},
            {"date": "2026-01-03", "commit": "c" * 40, "libraries": metric, "shaders": metric,
             "gfx1013": {"done": 5, "total": 8, "percent": 62.5}},
        ]
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(progress_history, "collect", return_value=points), contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([directory, "--csv"])
            with (Path(directory) / "history.csv").open(newline="", encoding="utf-8") as stream:
                reader = csv.DictReader(stream)
                columns = ["gfx1013_done", "gfx1013_total", "gfx1013_percent"]
                self.assertEqual(reader.fieldnames[-4:], ["shader_metric", *columns])
                self.assertEqual([[row[column] for column in columns] for row in reader],
                                 [["", "", ""], ["0", "8", "0.0"], ["5", "8", "62.5"]])


class HistoryReportOutputTests(unittest.TestCase):
    def test_file_output_is_rejected_before_history_collection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "reports"
            output.write_bytes(b"preserve original")
            stderr = io.StringIO()
            with patch.object(progress_history, "collect", side_effect=AssertionError("history was collected")) as collect, \
                    contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                progress_history.main([str(output), "--cache", str(root / "counts.json")])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(output), stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse(collect.called)
            self.assertEqual(output.read_bytes(), b"preserve original")

    def test_report_output_errors_are_usage_errors_and_allow_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "fixture", "int APS5_VABI A() { return 0; }\n")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                for index, name in enumerate((None, "history.json", "history.svg", "history.html")):
                    with self.subTest(name=name):
                        output = root / f"reports-{index}"
                        if name is None:
                            output.write_bytes(b"preserve original")
                            blocked = output
                        else:
                            output.mkdir()
                            blocked = output / name
                            blocked.mkdir()
                        stdout, stderr = io.StringIO(), io.StringIO()
                        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                            progress_history.main([str(output), "--cache", str(root / "counts.json")])
                        self.assertEqual(raised.exception.code, 2)
                        self.assertIn(str(blocked), stderr.getvalue())
                        self.assertEqual(stdout.getvalue(), "")
                        self.assertNotIn("Traceback", stderr.getvalue())
                        if name is None:
                            self.assertEqual(blocked.read_bytes(), b"preserve original")
                            blocked.unlink()
                        else:
                            blocked.rmdir()
                        with contextlib.redirect_stdout(stdout):
                            progress_history.main([str(output), "--cache", str(root / "counts.json")])
                        data = json.loads((output / "history.json").read_text(encoding="utf-8"))
                        self.assertEqual(data[0]["libraries"]["done"], 1)
                        for filename in ("history.json", "history.svg", "history.html"):
                            self.assertGreater((output / filename).stat().st_size, 0)


class HistoryDateWindowTests(unittest.TestCase):
    def test_window_filters_days_before_measurement_and_reuses_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            for day, time, name in (("2026-01-01", "23:59:59Z", "A"), ("2026-01-02", "00:00:00Z", "B"), ("2026-01-02", "23:59:59Z", "C"), ("2026-01-03", "00:00:00Z", "D")):
                commit(root, day, name, f"int APS5_VABI {name}() {{ return 0; }}\n", time)
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                all_days = progress_history.daily_commits("HEAD")
                expected = [all_days[1][1]]
                actual_measure = progress_history.measure
                with patch.object(progress_history, "measure", wraps=actual_measure) as measure:
                    selected = progress_history.collect("HEAD", root / "cache", "2026-01-02", "2026-01-02")
                    self.assertEqual([c.args[0] for c in measure.call_args_list], expected)
                self.assertEqual([p["date"] for p in selected], ["2026-01-02"])
                with patch.object(progress_history, "measure", side_effect=AssertionError("cache missed")):
                    self.assertEqual(progress_history.collect("HEAD", root / "cache", "2026-01-02", "2026-01-02"), selected)
                self.assertEqual(len(progress_history.collect("HEAD", root / "cache")), 3)
                self.assertEqual(progress_history.collect("HEAD", since="2027-01-01"), [])

    def test_invalid_cli_bounds(self):
        for options in (("--since", "20260201"), ("--until", "2026-02-30"), ("--since", "2026-02-02", "--until", "2026-02-01")):
            with self.subTest(options=options), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                progress_history.main(["unused-output", *options])
            self.assertEqual(error.exception.code, 2)



class ProgressHistoryTests(unittest.TestCase):
    def test_cache_symlink_updates_target_without_replacing_link(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / "shared" / "counts.json"
            target.parent.mkdir()
            progress_history.save_cache(target, "old", {})
            alias = root / "counts-link.json"
            try:
                alias.symlink_to(target)
            except OSError as error:
                self.skipTest(f"cannot create a cache symlink: {error}")
            progress_history.save_cache(alias, "new", {})
            self.assertTrue(alias.is_symlink())
            self.assertEqual(json.loads(target.read_text(encoding="utf-8"))["rules"], "new")
            self.assertEqual(json.loads(alias.read_text(encoding="utf-8"))["rules"], "new")
            self.assertEqual(list(target.parent.iterdir()), [target])

    def test_cache_symlink_loop_is_not_replaced(self):
        with tempfile.TemporaryDirectory() as directory:
            loop = Path(directory) / "counts-link.json"
            try:
                loop.symlink_to(loop)
            except OSError as error:
                self.skipTest(f"cannot create a cache symlink: {error}")
            with self.assertRaisesRegex(ValueError, "symbolic link loop"):
                progress_history.save_cache(loop, "rules", {})
            self.assertTrue(loop.is_symlink())
            self.assertEqual(list(Path(directory).iterdir()), [loop])
    def test_git_measurement_failure_preserves_reports_and_cache_until_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "reports"
            cache = root / "counts.json"
            args = [str(output), "--cache", str(cache)]
            subprocess.run(["git", "init", "-q", directory], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main(args)
                previous = {path: path.read_bytes() for path in (cache, *output.iterdir())}
                commit(root, "2026-01-02", "second", "int APS5_VABI B() { return 0; }\n")
                sha = progress_history.daily_commits("HEAD")[-1][1]
                run = subprocess.run

                for command in ("ls-tree", "archive"):
                    def fail_once(argv, **kwargs):
                        if argv[3] == command:
                            raise subprocess.CalledProcessError(128, argv, stderr=b"object unavailable")
                        return run(argv, **kwargs)

                    with self.subTest(command=command):
                        stderr = io.StringIO()
                        with patch.object(subprocess, "run", side_effect=fail_once), \
                                contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                            progress_history.main(args)
                        self.assertEqual(raised.exception.code, 2)
                        self.assertIn(f"git {command}", stderr.getvalue())
                        self.assertIn(sha, stderr.getvalue())
                        self.assertIn("object unavailable", stderr.getvalue())
                        self.assertEqual({path: path.read_bytes() for path in previous}, previous)

                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main(args)
                points = json.loads((output / "history.json").read_text(encoding="utf-8"))
                self.assertEqual([point["date"] for point in points], ["2026-01-01", "2026-01-02"])
                self.assertEqual(points[-1]["commit"], sha)

    def test_transient_scan_failure_preserves_cache_and_reports_until_retry(self):
        for scanner in ("collect_libraries", "collect_shader_source", "collect_shaders"):
            with self.subTest(scanner=scanner):
                self.check_scan_failure_retry(scanner)

    def check_scan_failure_retry(self, scanner):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "reports"
            cache = root / "counts.json"
            args = [str(output), "--cache", str(cache)]
            subprocess.run(["git", "init", "-q", directory], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main(args)
                previous = {path: path.read_bytes() for path in (cache, *output.iterdir())}
                commit(root, "2026-01-02", "second", "int APS5_VABI B() { return 0; }\n")
                sha = progress_history.daily_commits("HEAD")[-1][1]
                stderr = io.StringIO()
                with patch.object(progress, scanner, side_effect=OSError("temporary read failure")), \
                        contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                    progress_history.main(args)
                self.assertEqual(raised.exception.code, 2)
                self.assertIn(sha, stderr.getvalue())
                self.assertIn("temporary read failure", stderr.getvalue())
                self.assertEqual({path: path.read_bytes() for path in previous}, previous)

                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main(args)
                points = json.loads((output / "history.json").read_text(encoding="utf-8"))
                self.assertEqual([point["date"] for point in points], ["2026-01-01", "2026-01-02"])
                self.assertEqual(points[-1]["commit"], sha)

    @unittest.skipUnless(os.name == "nt", "requires Windows read-only replacement semantics")
    def test_readonly_cache_failure_cleans_temporary_and_can_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "history.json"
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                first = progress_history.collect("HEAD", cache)
                previous = cache.read_bytes()
                cache.chmod(stat.S_IREAD)
                commit(root, "2026-01-02", "second", "int APS5_VABI B() { return 0; }\n")
                try:
                    with self.assertRaises(PermissionError):
                        progress_history.collect("HEAD", cache)
                    self.assertEqual(cache.read_bytes(), previous)
                    self.assertEqual(list(root.glob(".history-*")), [])
                finally:
                    cache.chmod(stat.S_IREAD | stat.S_IWRITE)
                    for path in root.glob(".history-*"):
                        path.chmod(stat.S_IREAD | stat.S_IWRITE)
                retried = progress_history.collect("HEAD", cache)
                self.assertEqual(len(retried), 2)
                self.assertEqual(retried[0], first[0])
                self.assertEqual(len(json.loads(cache.read_text(encoding="utf-8"))["commits"]), 2)
                self.assertEqual(list(root.glob(".history-*")), [])

    @unittest.skipIf(os.name == "nt", "POSIX permission bits are not supported on Windows")
    def test_cache_replacement_retains_posix_permissions(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "history.json"
            cache.write_bytes(b"previous cache")
            cache.chmod(0o640)
            progress_history.save_cache(cache, "rules", {})
            self.assertEqual(stat.S_IMODE(cache.stat().st_mode), 0o640)
            self.assertEqual(json.loads(cache.read_text(encoding="utf-8"))["rules"], "rules")
            self.assertEqual(list(cache.parent.iterdir()), [cache])

    def test_cache_reuses_immutable_commits_and_invalidates_changed_rules(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            cache = root / "cache" / "history.json"
            isa = root / "isa.txt"
            isa.write_bytes(progress.ISA.read_bytes())
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES, ISA=isa):
                with patch.object(progress_history, "measure", wraps=progress_history.measure) as measure:
                    first = progress_history.collect("HEAD", cache)
                    self.assertEqual(measure.call_count, 1)
                    before = cache.read_bytes()
                    measure.reset_mock()
                    self.assertEqual(progress_history.collect("HEAD", cache), first)
                    measure.assert_not_called()
                    self.assertEqual(cache.read_bytes(), before)
                    commit(root, "2026-01-02", "second", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n")
                    measure.reset_mock()
                    second = progress_history.collect("HEAD", cache)
                    self.assertEqual(measure.call_count, 1)
                    self.assertEqual(second[0], first[0])
                    isa.write_bytes(isa.read_bytes() + b"\n# changed rules input\n")
                    measure.reset_mock()
                    self.assertEqual(progress_history.collect("HEAD", cache), second)
                    self.assertEqual(measure.call_count, 2)
                uncached = progress_history.collect("HEAD")
                self.assertEqual(uncached, second)
                self.assertEqual(progress_history.page(uncached), progress_history.page(second))
            self.assertFalse(any(path.name.startswith(".history-") for path in cache.parent.iterdir()))

    def test_invalid_cache_is_not_overwritten(self):
        import json
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "history.json"
            for contents in (b"{", b"[]", json.dumps({"schema_version": 1, "rules": progress_history.cache_signature(),
                                                   "commits": {"a" * 40: {"libraries": {"done": True, "total": 1, "percent": 100},
                                                                               "shaders": {"done": 0, "total": 0, "percent": 0}}}}).encode()):
                with self.subTest(contents=contents):
                    cache.write_bytes(contents)
                    with patch.object(progress_history, "measure", side_effect=AssertionError("measurement started")), \
                            self.assertRaises(ValueError):
                        progress_history.collect("HEAD", cache)
                    self.assertEqual(cache.read_bytes(), contents)

    def test_cache_rejects_invalid_shader_metric(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "history.json"
            signature = progress_history.cache_signature()
            record = {
                "libraries": {"done": 1, "total": 1, "percent": 100.0},
                "shaders": {"done": 0, "total": 0, "percent": 0},
            }
            for metric in ("bogus", "gfx1013", [], {}):
                with self.subTest(metric=metric):
                    cache.write_text(json.dumps({
                        "schema_version": 2,
                        "rules": signature,
                        "commits": {"a" * 40: {**record, "shader_metric": metric}},
                    }), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, "invalid cached shader metric"):
                        progress_history.load_cache(cache, signature)
                    stderr = io.StringIO()
                    with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
                        progress_history.main([str(root / "site"), "--cache", str(cache)])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertNotIn("Traceback", stderr.getvalue())

    def test_measure_legacy_fallback_uses_archived_opcode_table(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            current_prx = root / "current" / "prx"
            current_opcodes = root / "current" / "opcodes.txt"
            current_prx.mkdir(parents=True)
            current_opcodes.write_text("current", encoding="utf-8")

            class Archive:
                def extractall(self, destination, **kwargs):
                    (destination / "current" / "prx").mkdir(parents=True)
                    (destination / "current" / "opcodes.txt").write_text("archived", encoding="utf-8")

            def collect_shaders():
                self.assertNotEqual(progress.OPCODES, current_opcodes)
                self.assertEqual(progress.OPCODES.read_text(encoding="utf-8"), "archived")
                return {"done": 1, "total": 2, "percent": 50.0}

            def git_output(*args):
                return b"current/prx/file.cpp\ncurrent/opcodes.txt\n" if args[0] == "ls-tree" else b"archive"

            with patch.multiple(progress, ROOT=root, PRX=current_prx, OPCODES=current_opcodes), \
                    patch.object(progress_history, "git", side_effect=git_output), \
                    patch.object(progress_history.tarfile, "open", return_value=Archive()), \
                    patch.object(progress, "collect_libraries", return_value={"done": 1, "total": 1, "percent": 100.0}), \
                    patch.object(progress, "collect_shader_source", side_effect=progress.shader_scan.ScanError("unsupported")), \
                    patch.object(progress, "collect_shaders", side_effect=collect_shaders):
                result = progress_history.measure("HEAD")

            self.assertEqual(result["shaders"], {"done": 1, "total": 2, "percent": 50.0})
            self.assertEqual(result["shader_metric"], "legacy")

    def test_measure_source_scan_is_tagged_as_decoded(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            current_prx = root / "current" / "prx"
            current_opcodes = root / "current" / "opcodes.txt"
            current_prx.mkdir(parents=True)
            current_opcodes.write_text("current", encoding="utf-8")

            class Archive:
                def extractall(self, destination, **kwargs):
                    (destination / "current" / "prx").mkdir(parents=True)
                    (destination / "current" / "opcodes.txt").write_text("archived", encoding="utf-8")

            def git_output(*args):
                return b"current/prx/file.cpp\ncurrent/opcodes.txt\n" if args[0] == "ls-tree" else b"archive"

            with patch.multiple(progress, ROOT=root, PRX=current_prx, OPCODES=current_opcodes), \
                    patch.object(progress_history, "git", side_effect=git_output), \
                    patch.object(progress_history.tarfile, "open", return_value=Archive()), \
                    patch.object(progress, "collect_libraries", return_value={"done": 1, "total": 1, "percent": 100.0}), \
                    patch.object(progress, "collect_shader_source", return_value={"instructions": {"decoded": 3, "total": 4}}):
                result = progress_history.measure("HEAD")

            self.assertEqual(result["shaders"], {"done": 3, "total": 4, "percent": 75.0})
            self.assertEqual(result["shader_metric"], "decoded")
            self.assertNotIn("gfx1013", result)

    def test_measure_retains_rdna2_and_adds_the_gfx1013_profile(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            current_prx = root / "current" / "prx"
            current_opcodes = root / "current" / "opcodes.txt"
            current_prx.mkdir(parents=True)
            current_opcodes.write_text("current", encoding="utf-8")

            class Archive:
                def extractall(self, destination, **kwargs):
                    (destination / "current" / "prx").mkdir(parents=True)
                    (destination / "current" / "opcodes.txt").write_text("archived", encoding="utf-8")

            def git_output(*args):
                return b"current/prx/file.cpp\ncurrent/opcodes.txt\n" if args[0] == "ls-tree" else b"archive"

            source = {"instructions": {"decoded": 3, "total": 4},
                      "profiles": {"gfx1013": {"instructions": {"decoded": 5, "total": 8}}}}
            with patch.multiple(progress, ROOT=root, PRX=current_prx, OPCODES=current_opcodes), \
                    patch.object(progress_history, "git", side_effect=git_output), \
                    patch.object(progress_history.tarfile, "open", return_value=Archive()), \
                    patch.object(progress, "collect_libraries", return_value={"done": 1, "total": 1, "percent": 100.0}), \
                    patch.object(progress, "collect_shader_source", return_value=source):
                result = progress_history.measure("HEAD")

        self.assertEqual(result["shaders"], {"done": 3, "total": 4, "percent": 75.0})
        self.assertEqual(result["shader_metric"], "decoded")
        self.assertEqual(result["gfx1013"], {"done": 5, "total": 8, "percent": 62.5})

    def test_profile_counts_are_validated_in_the_history_cache(self):
        record = {"libraries": {"done": 1, "total": 1, "percent": 100.0},
                  "shaders": {"done": 3, "total": 4, "percent": 75.0}, "shader_metric": "decoded"}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "history.json"
            valid = {**record, "gfx1013": {"done": 5, "total": 8, "percent": 62.5}}
            progress_history.save_cache(path, "rules", {"a" * 40: valid, "b" * 40: record})
            self.assertEqual(progress_history.load_cache(path, "rules"), {"a" * 40: valid, "b" * 40: record})
            for profile in (None, {}, {"done": True, "total": 8, "percent": 12.5},
                            {"done": 9, "total": 8, "percent": 112.5}, {"done": 5, "total": 8, "percent": 75.0}):
                with self.subTest(profile=profile):
                    progress_history.save_cache(path, "rules", {"a" * 40: {**record, "gfx1013": profile}})
                    with self.assertRaisesRegex(ValueError, "cached metric"):
                        progress_history.load_cache(path, "rules")

    def test_profile_inventory_and_parser_changes_invalidate_cached_measurements(self):
        record = {"libraries": {"done": 1, "total": 1, "percent": 100.0},
                  "shaders": {"done": 3, "total": 4, "percent": 75.0}, "shader_metric": "decoded",
                  "gfx1013": {"done": 5, "total": 8, "percent": 62.5}}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            table = root / "gfx1013.txt"
            module = root / "isa_profiles.py"
            table.write_text("inventory", encoding="utf-8")
            module.write_text("parser", encoding="utf-8")
            cache = root / "history.json"
            with patch.object(progress, "ISA_GFX1013", table), \
                    patch.object(progress.isa_profiles, "__file__", str(module)), \
                    patch.object(progress_history, "daily_commits", return_value=[("2026-01-01", "a" * 40)]), \
                    patch.object(progress_history, "measure", return_value=record) as measure:
                expected = progress_history.collect("HEAD", cache)
                self.assertEqual(measure.call_count, 1)
                measure.reset_mock()
                self.assertEqual(progress_history.collect("HEAD", cache), expected)
                measure.assert_not_called()
                for changed in (table, module):
                    changed.write_text(changed.read_text(encoding="utf-8") + "changed", encoding="utf-8")
                    self.assertEqual(progress_history.collect("HEAD", cache), expected)
                    self.assertEqual(measure.call_count, 1)
                    measure.reset_mock()

    def test_mixed_shader_metrics_are_tagged_and_rendered_separately(self):
        def point(day, metric, done, total):
            return {"date": day, "commit": "a" * 40, "shader_metric": metric,
                    "libraries": {"done": 1, "total": 2, "percent": 50.0},
                    "shaders": {"done": done, "total": total, "percent": round(100 * done / total, 2)}}

        points = [
            point("2026-01-01", "legacy", 1000, 1166),
            point("2026-01-02", "legacy", 1166, 1166),
            point("2026-01-03", "decoded", 1400, 1460),
            point("2026-01-04", "decoded", 1460, 1460),
        ]
        svg = progress_history.chart(points)
        html = progress_history.page(points)
        ET.fromstring(svg)
        decoded_panel = svg.split(">RDNA2 reference shader forms</text>", 1)[1].split(">Legacy shader opcode names</text>", 1)[0]
        legacy_panel = svg.split(">Legacy shader opcode names</text>", 1)[1]
        self.assertEqual([len(polyline.split()) for polyline in re.findall(r'<polyline points="([^"]*)"', decoded_panel)], [2, 2])
        self.assertEqual([len(polyline.split()) for polyline in re.findall(r'<polyline points="([^"]*)"', legacy_panel)], [2, 2])
        self.assertNotIn("1,166", decoded_panel)
        self.assertNotIn("1,460", legacy_panel)
        self.assertNotIn("gfx1013 reference shader forms", svg)
        self.assertIn("compare points only within the same shader panel", html)
        self.assertIn("<tr><td>2026-01-04</td><td>1/2</td><td>50.0%</td><td>+0</td><td>1460/1460</td><td>100.0%</td><td>—</td><td>—</td></tr>", html)
        self.assertIn("<tr><td>2026-01-02</td><td>1/2</td><td>50.0%</td><td>+0</td><td>—</td><td>—</td><td>1166/1166</td><td>100.0%</td></tr>", html)
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            with patch.object(progress_history, "collect", return_value=points):
                progress_history.main([str(output)])
            data = json.loads((output / "history.json").read_text(encoding="utf-8"))
        self.assertEqual([item["shader_metric"] for item in data], ["legacy", "legacy", "decoded", "decoded"])

    def test_gfx1013_points_have_a_separate_panel_and_table(self):
        points = [
            {"date": "2026-01-01", "commit": "a" * 40, "shader_metric": "legacy",
             "libraries": {"done": 1, "total": 2, "percent": 50.0},
             "shaders": {"done": 1166, "total": 1166, "percent": 100.0}},
            {"date": "2026-01-02", "commit": "b" * 40, "shader_metric": "decoded",
             "libraries": {"done": 1, "total": 2, "percent": 50.0},
             "shaders": {"done": 1450, "total": 1460, "percent": 99.32},
             "gfx1013": {"done": 501, "total": 1599, "percent": 31.33}},
            {"date": "2026-01-03", "commit": "c" * 40, "shader_metric": "decoded",
             "libraries": {"done": 1, "total": 2, "percent": 50.0},
             "shaders": {"done": 1460, "total": 1460, "percent": 100.0},
             "gfx1013": {"done": 502, "total": 1599, "percent": 31.39}},
        ]
        svg = progress_history.chart(points)
        ET.fromstring(svg)
        reference = svg.split(">RDNA2 reference shader forms</text>", 1)[1].split(">gfx1013 reference shader forms</text>", 1)[0]
        profile = svg.split(">gfx1013 reference shader forms</text>", 1)[1].split(">Legacy shader opcode names</text>", 1)[0]
        for panel in (reference, profile):
            self.assertEqual([len(line.split()) for line in re.findall(r'<polyline points="([^"]*)"', panel)], [2, 2])
        self.assertIn("Declared 1,460", reference)
        self.assertNotIn("1,599", reference)
        self.assertIn("Declared 1,599", profile)
        self.assertNotIn("1,460", profile)
        self.assertNotIn("1,166", profile)
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            with patch.object(progress_history, "collect", return_value=points), contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([str(output)])
            self.assertEqual(json.loads((output / "history.json").read_text(encoding="utf-8")), points)
            html = (output / "history.html").read_text(encoding="utf-8")
            self.assertIn('<td>1460/1460</td><td>100.0%</td><td>502/1599</td><td>31.39%</td>', html)
            self.assertIn('<td>—</td><td>—</td><td>—</td><td>—</td><td>1166/1166</td>', html)

    def test_measure_ignores_paths_missing_from_archived_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            for path in (progress.shader_scan.RECOMPILER, progress.shader_scan.AGC_DRIVER):
                (root / path).mkdir(parents=True, exist_ok=True)
                (root / path / "current.txt").write_text("current", encoding="utf-8")
            (root / "tools").mkdir()
            (root / "tools/rdna2_isa_forms.txt").write_text("current", encoding="utf-8")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                result = progress_history.measure("HEAD")

            self.assertIsNotNone(result)

    def test_measure_skips_commit_missing_required_path(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            (root / progress.shader_scan.RECOMPILER).mkdir(parents=True, exist_ok=True)
            with patch.multiple(progress, ROOT=root, PRX=root / "missing/prx", OPCODES=root / OPCODES):
                result = progress_history.measure("HEAD")

            self.assertIsNone(result)

    def test_failed_cache_publication_preserves_the_old_file(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "history.json"
            cache.write_bytes(b"previous cache")
            with patch.object(progress_history.os, "replace", side_effect=OSError("cannot publish")), \
                    self.assertRaisesRegex(OSError, "cannot publish"):
                progress_history.save_cache(cache, "rules", {})
            self.assertEqual(cache.read_bytes(), b"previous cache")
            self.assertEqual(list(cache.parent.iterdir()), [cache])

    def test_one_point_per_day_at_the_last_commit(self):
        stub = "static void Stub() { NotImplemented_nid_no_patch(__func__); }\n"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { Stub(); return 0; }\n" + stub)
            commit(root, "2026-01-02", "second", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n")
            commit(root, "2026-01-02", "third", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { Stub(); return 0; }\n" + stub)
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                points = progress_history.collect("HEAD")
                html = progress_history.page(points)
        self.assertEqual([p["date"] for p in points], ["2026-01-01", "2026-01-02"])
        self.assertEqual([(p["libraries"]["done"], p["libraries"]["total"]) for p in points], [(0, 1), (1, 2)])
        self.assertIn("<svg", html)
        self.assertIn("2026-01-02", html)

    def test_unknown_ref_is_reported_with_git_reason(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "first", "int APS5_VABI A() { return 0; }\n")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES), \
                    patch.dict(os.environ, {"LC_ALL": "C"}):
                with self.assertRaises(ValueError) as raised:
                    progress_history.daily_commits("no-such-ref")
        self.assertIn("no-such-ref", str(raised.exception))
        self.assertIn("git log", str(raised.exception))

    def test_existing_path_is_not_a_history_ref(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-01", "initial", "int APS5_VABI A() { return 0; }\n")
            with patch.object(progress, "ROOT", root):
                with self.assertRaisesRegex(ValueError, "core/libs/prx"):
                    progress_history.daily_commits("core/libs/prx")

    def test_path_separator_is_not_a_history_ref(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            (root / "--").write_text("tracked file\n", encoding="utf-8")
            commit(root, "2026-01-01", "initial", "int APS5_VABI A() { return 0; }\n")
            with patch.object(progress, "ROOT", root), self.assertRaisesRegex(ValueError, "not a Git revision"):
                progress_history.daily_commits("--")

    def test_days_are_utc_whatever_the_committer_offset(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "-C", directory, "init", "-q"], check=True)
            commit(root, "2026-01-02", "older", "int APS5_VABI A() { return 0; }\n", "08:00:00+13:00")
            commit(root, "2026-01-01", "newer", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n",
                   "21:30:00+02:00")
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                points = progress_history.collect("HEAD")
        self.assertEqual([(p["date"], p["libraries"]["total"]) for p in points], [("2026-01-01", 2)])

    def test_long_series_keeps_the_chart_readable(self):
        def series(count):
            start = date(2026, 1, 1).toordinal()
            return [{"date": date.fromordinal(start + i).isoformat(),
                     **{name: {"done": i, "total": count, "percent": 100 * i / count} for name in ("libraries", "shaders")}}
                    for i in range(count)]
        short, medium, long = (progress_history.chart(series(count)) for count in (20, 100, 400))
        week = progress_history.chart(series(10))
        self.assertEqual((week.count('class="x"'), week.count("<circle")), (10, 20))
        self.assertEqual((short.count('class="x"'), short.count("<circle")), (3, 40))
        self.assertEqual((medium.count('class="x"'), medium.count("<circle")), (14, 0))
        self.assertEqual((long.count('class="x"'), long.count("<circle")), (14, 0))

    def test_implemented_legend_fits_in_dejavu_sans(self):
        counts = {"done": 42557, "total": 42557, "percent": 100.0}
        point = {"date": "2026-01-01", "libraries": counts, "shaders": counts}
        svg = ET.fromstring(progress_history.chart([point]))
        width = float(svg.get("viewBox").split()[2])
        legends = [t for t in svg.findall("{*}text") if "Implemented 42,557 (100%)" in "".join(t.itertext())]
        self.assertEqual(len(legends), 2)
        dejavu_sans_bold_width = 207
        for legend in legends:
            self.assertGreaterEqual(width - float(legend.get("x")), dejavu_sans_bold_width)

    def test_each_panel_shows_its_declared_total(self):
        point = {"date": "2026-01-01", "libraries": {"done": 3292, "total": 3706, "percent": 88.83},
                 "shaders": {"done": 1166, "total": 1166, "percent": 100.0}}
        svg = progress_history.chart([point, {**point, "date": "2026-01-02"}])
        self.assertIn("Declared 3,706", svg)
        self.assertIn("Declared 1,166", svg)
        self.assertIn("Implemented 1,166 (100%)", svg)

    def test_weekly_gain_starts_at_the_newest_point_a_week_old(self):
        def point(day, done):
            return {"date": day, "libraries": {"done": done, "total": 900, "percent": round(100 * done / 900, 2)},
                    "shaders": {"done": 1, "total": 1, "percent": 100.0}}
        points = [point("2026-01-01", 100), point("2026-01-03", 150), point("2026-01-05", 170),
                  point("2026-01-09", 400), point("2026-01-11", 430)]
        self.assertEqual(progress_history.gain_window(points, 7), (8, 280))
        self.assertEqual(progress_history.gain_window(points, 30), (10, 330))
        self.assertEqual(progress_history.gain_window(points[:1], 7), (0, 0))
        badge = progress_history.weekly_badge(points)
        self.assertIn('aria-label="implemented in 8 days: +280 functions"', badge)
        ET.fromstring(badge)
        self.assertIn("Last 8 days +280", progress_history.daily(points))

    def test_short_history_labels_the_measured_span(self):
        points = [
            {"date": "2026-01-01", "libraries": {"done": 10, "total": 100, "percent": 10}},
            {"date": "2026-01-02", "libraries": {"done": 15, "total": 100, "percent": 15}},
            {"date": "2026-01-04", "libraries": {"done": 30, "total": 100, "percent": 30}},
        ]
        badge = ET.fromstring(progress_history.weekly_badge(points))
        self.assertEqual(badge.attrib["aria-label"], "implemented in 3 days: +20 functions")
        chart = progress_history.daily(points)
        self.assertIn("Last 3 days +20", chart)
        self.assertIn("Last 2-day interval +15", chart)
        self.assertIn("2026-01-02 to 2026-01-04: +15 implemented", chart)
        self.assertIn("between measurements", ET.fromstring(chart).attrib["aria-label"])

    def test_cli_writes_actual_gap_measurements_to_html_and_the_badge(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            commit(root, "2026-01-01", "one", "int APS5_VABI A() { return 0; }\n")
            commit(root, "2026-01-09", "two", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n")
            output = root / "reports"
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES), \
                    contextlib.redirect_stdout(io.StringIO()):
                progress_history.main([str(output)])
            html = (output / "history.html").read_text(encoding="utf-8")
            self.assertIn("2026-01-01 to 2026-01-09: +1 implemented", html)
            self.assertIn("between measurements", html)
            badge = ET.parse(output / "badge-week.svg").getroot()
            self.assertEqual(badge.attrib["aria-label"], "implemented in 8 days: +1 functions")

    def test_daily_bars_show_gains_and_drops(self):
        def point(day, done):
            return {"date": day, "libraries": {"done": done, "total": 900, "percent": round(100 * done / 900, 2)},
                    "shaders": {"done": 1, "total": 1, "percent": 100.0}}
        points = [point("2026-01-01", 100), point("2026-01-02", 1505), point("2026-01-03", 1490)]
        svg = progress_history.daily(points)
        root = ET.fromstring(svg)
        self.assertIn("2026-01-02: +1,405 implemented", svg)
        self.assertIn("2026-01-03: -15 implemented", svg)
        self.assertIn("Last 2 days +1,390", svg)
        self.assertIn("Last day -15", svg)
        bars = [rect for rect in root.findall("{*}rect") if rect.get("fill") == progress_history.LIBRARY_SERIES[2]]
        self.assertEqual(len(bars), 2)
        self.assertTrue(all(float(bar.get("height")) > 0 for bar in bars))
        self.assertEqual(progress_history.daily(points[:1]), "")
        self.assertIn("implemented per day", progress_history.page(points))

    def test_daily_signed_scale_labels_negative_values_and_zero(self):
        def point(day, done):
            return {"date": day, "libraries": {"done": done, "total": 600, "percent": round(100 * done / 600, 2)},
                    "shaders": {"done": 1, "total": 1, "percent": 100.0}}

        points = [point("2026-01-01", 500), point("2026-01-02", 100), point("2026-01-03", 101)]
        root = ET.fromstring(progress_history.daily(points))
        labels = [element for element in root.findall("{*}text")]
        self.assertIn("-400", [element.text for element in labels])
        zero = next(element for element in labels if element.text == "0")
        zero_y = float(zero.get("y")) - 4
        grid_lines = [line for line in root.findall("{*}line")
                      if abs(float(line.get("y1")) - zero_y) < 0.05 and line.get("y1") == line.get("y2")]
        self.assertEqual(len(grid_lines), 1)
        bars = [rect for rect in root.findall("{*}rect") if rect.get("fill") == progress_history.LIBRARY_SERIES[2]]
        self.assertEqual(len(bars), 2)
        self.assertAlmostEqual(float(bars[0].get("y")), zero_y)
        self.assertGreater(float(bars[0].get("y")) + float(bars[0].get("height")), zero_y)
        self.assertLess(float(bars[1].get("y")), zero_y)
        self.assertGreater(float(bars[1].get("height")), 0)

        positive = ET.fromstring(progress_history.daily([point("2026-01-01", 100), point("2026-01-02", 150)]))
        self.assertFalse(any((element.text or "").startswith("-") for element in positive.findall("{*}text")))
        constant = ET.fromstring(progress_history.daily([point("2026-01-01", 100), point("2026-01-02", 100)]))
        self.assertIn("0", [element.text for element in constant.findall("{*}text")])
        self.assertEqual(progress_history.daily([point("2026-01-01", 100)]), "")

    def test_daily_zero_has_a_tooltip_target(self):
        libraries = {"done": 10, "total": 100, "percent": 10}
        points = [{"date": day, "libraries": libraries} for day in ("2026-01-01", "2026-01-02")]
        chart = ET.fromstring(progress_history.daily(points))
        target = next(rect for rect in chart.findall("{*}rect") if rect.find("{*}title") is not None)
        self.assertEqual(target.findtext("{*}title"), "2026-01-02: +0 implemented")
        self.assertGreater(float(target.get("height")), 0)

    def test_axis_labels_fall_on_calendar_days_without_commits(self):
        start = date(2026, 8, 3).toordinal()
        skipped = {date(2026, 8, 10), date(2026, 8, 17), date(2026, 8, 31)}
        points = [{"date": day.isoformat(),
                   **{name: {"done": i, "total": 70, "percent": 100 * i / 70} for name in ("libraries", "shaders")}}
                  for i, day in enumerate(date.fromordinal(start + i) for i in range(70)) if day not in skipped]
        svg = progress_history.chart(points)
        for label in ("Aug 3", "Aug 10", "Aug 17", "Aug 24", "Aug 31"):
            self.assertIn(f">{label}<", svg)

    def axis_text(self, svg):
        return [(float(x), label) for x, label in
                re.findall(r'<text (?:class="x" )?x="([^"]+)" y="[^"]+" text-anchor="middle" font-size="11"[^>]*>([^<]*)<', svg)]

    def calendar_points(self, days, skipped=lambda day: False):
        start = date(2026, 1, 1).toordinal()
        return [{"date": day.isoformat(), "libraries": {"done": i, "total": 1000, "percent": i / 10}, "shaders": None,
                 "shader_metric": None}
                for i, day in enumerate(date.fromordinal(start + i) for i in range(days)) if not skipped(day)]

    def test_month_labels_name_the_year_only_when_it_changes(self):
        months = ["Jan 2026", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec", "Jan 2027", "Feb"]
        for draw in (progress_history.chart, progress_history.daily):
            with self.subTest(chart=draw.__name__):
                self.assertEqual([label for _, label in self.axis_text(draw(self.calendar_points(400)))], months)

    def test_sparse_daily_bars_distinguish_the_same_date_in_different_years(self):
        dates = ("2026-12-05", "2027-01-05", "2027-02-05", "2028-01-05")
        points = [{**point, "date": day} for point, day in zip(self.calendar_points(len(dates)), dates)]
        labels = [label for _, label in self.axis_text(progress_history.daily(points))]
        self.assertEqual(labels, ["Jan 5 2027", "Feb 5", "Jan 5 2028"])

    def test_axis_labels_keep_clear_of_each_other(self):
        dejavu_width = {len("May"): 22.7, len("May 1"): 33.2, len("May 27"): 40.2, len("May 2036"): 54.2}
        for days in (15, 100, 134, 150, 365, 400, 900):
            for draw in (progress_history.chart, progress_history.daily):
                with self.subTest(days=days, chart=draw.__name__):
                    boxes = [(x, dejavu_width[len(label)] / 2)
                             for x, label in self.axis_text(draw(self.calendar_points(days)))]
                    self.assertGreater(len(boxes), 5)
                    self.assertGreaterEqual(min(b - q - a - p for (a, p), (b, q) in zip(boxes, boxes[1:])), 2)

    def test_daily_labels_survive_mondays_without_measurements(self):
        names = lambda points: [label for _, label in self.axis_text(progress_history.daily(points))]
        self.assertEqual(names(self.calendar_points(40, lambda day: day.weekday() == 0)),
                         ["Jan 6", "Jan 13", "Jan 20", "Jan 27", "Feb 3"])
        months = ["Jan 2026", "Feb", "Mar", "Apr", "May", "Jun", "Jul"]
        for skipped in (lambda day: False, lambda day: day == date(2026, 3, 2), lambda day: day.weekday() == 0,
                        lambda day: date(2026, 2, 27) < day < date(2026, 3, 9)):
            self.assertEqual(names(self.calendar_points(200, skipped)), months)

    def test_history_table_shows_net_implemented_functions(self):
        def point(day, done, total):
            return {"date": day, "libraries": {"done": done, "total": total, "percent": round(100 * done / total, 2)},
                    "shaders": {"done": 1, "total": 1, "percent": 100.0}}
        points = [point("2026-01-01", 100, 200), point("2026-01-02", 1505, 4000),
                  point("2026-01-04", 1505, 5000), point("2026-01-05", 1490, 5000),
                  point("2026-01-06", 1490, 5000)]
        for series in (points, points[:1]):
            with self.subTest(days=len(series)):
                html = progress_history.page(series)
                table = ET.fromstring(html[html.index("<table>"):html.index("</table>") + len("</table>")])
                rows = [[cell.text for cell in row] for row in table]
                self.assertEqual(rows[0], ["Date", "System library functions", "%", "Functions implemented",
                                           "RDNA2 reference shader forms", "%"])
                expected = [
                    ["2026-01-01", "100/200", "50.0%", "n/a", "1/1", "100.0%"],
                    ["2026-01-02", "1505/4000", "37.62%", "+1,405", "1/1", "100.0%"],
                    ["2026-01-04", "1505/5000", "30.1%", "+0", "1/1", "100.0%"],
                    ["2026-01-05", "1490/5000", "29.8%", "-15", "1/1", "100.0%"],
                    ["2026-01-06", "1490/5000", "29.8%", "+0", "1/1", "100.0%"],
                ]
                self.assertEqual(rows[1:], list(reversed(expected[:len(series)])))

    def test_main_writes_utf8_output_files(self):
        point = {"date": "2026-01-01", "commit": "abc1234", "shader_metric": "decoded",
                 "libraries": {"done": 1, "total": 2, "percent": 50.0},
                 "shaders": {"done": 3, "total": 4, "percent": 75.0}}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            with patch.object(progress_history, "collect", return_value=[point]):
                progress_history.main([str(output), "--ref", "feature/a&b"])
            svg = (output / "history.svg").read_text(encoding="utf-8")
            self.assertIn("\u25cf", svg)
            html = (output / "history.html").read_text(encoding="utf-8")
            self.assertIn("<!DOCTYPE html>", html)
            self.assertIn("<code>feature/a&amp;b</code>", html)
            data = json.loads((output / "history.json").read_text(encoding="utf-8"))
            self.assertEqual(data, [point])
            badge = (output / "badge-week.svg").read_text(encoding="utf-8")
            self.assertIn('aria-label="implemented in 7 days: unavailable"', badge)

    def test_main_rejects_aliased_output_reports(self):
        point = {"date": "2026-01-01", "commit": "abc1234",
                 "libraries": {"done": 1, "total": 2, "percent": 50.0},
                 "shaders": {"done": 3, "total": 4, "percent": 75.0}}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            output.mkdir(parents=True)
            report = output / "history.json"
            alias = output / "history.html"
            report.write_text("existing json", encoding="utf-8")
            try:
                os.link(report, alias)
            except OSError:
                self.skipTest("hard links unavailable")
            errors = io.StringIO()
            with patch.object(progress_history, "collect", return_value=[point]):
                with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                    progress_history.main([str(output)])
            self.assertEqual(error.exception.code, 2)
            self.assertEqual(report.read_text(encoding="utf-8"), "existing json")
            self.assertEqual(alias.read_text(encoding="utf-8"), "existing json")

    def test_main_symbolic_link_loops_do_not_escape_as_tracebacks(self):
        point = {"date": "2026-01-01", "commit": "abc1234",
                 "libraries": {"done": 1, "total": 2, "percent": 50.0},
                 "shaders": {"done": 3, "total": 4, "percent": 75.0}}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            loop = root / "loop"
            try:
                os.symlink(loop, loop)
            except OSError:
                self.skipTest("symbolic links unavailable")
            with self.subTest("cache"):
                output = root / "site"
                with patch.object(progress_history, "collect", return_value=[point]) as collect:
                    with contextlib.redirect_stdout(io.StringIO()):
                        progress_history.main([str(output), "--cache", str(loop)])
                collect.assert_called_once_with("HEAD", loop, None, None)
                self.assertEqual(json.loads((output / "history.json").read_text(encoding="utf-8")), [point])
            with self.subTest("output"):
                errors = io.StringIO()
                with patch.object(progress_history, "collect", return_value=[point]):
                    with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                        progress_history.main([str(loop), "--cache", str(root / "counts.json")])
                self.assertEqual(error.exception.code, 2)
                self.assertIn(str(loop), errors.getvalue())






    def test_dynamic_scale_keeps_old_steps_and_bounds_large_chart_grids(self):
        steps = (5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000)
        for peak in (0, 1, 20, 21, 40, 41, 80, 81, 200, 201, 200000):
            step = next(value for value in steps if peak <= value * 4)
            self.assertEqual(progress_history.scale(peak), (step, max(step, -(-peak // step) * step)))
        for value in (200001, 1000000, 10**100):
            step, maximum = progress_history.scale(value)
            self.assertGreaterEqual(maximum, value)
            self.assertLessEqual(maximum // step, 4)
            point = {"date": "2026-01-01", "libraries": {"done": value // 2, "total": value, "percent": 50},
                     "shaders": {"done": 0, "total": 0, "percent": 0}}
            svg = progress_history.chart([point])
            ET.fromstring(svg)
            self.assertNotIn("nan", svg.lower())
            self.assertNotIn("infinity", svg.lower())
            self.assertIn(f"Declared {value:,}", svg)

    def test_cache_recursion_is_reported_as_a_path_specific_value_error(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "counts.json"
            path.write_bytes(b"preserve cache")
            with patch.object(progress_history.json, "loads", side_effect=RecursionError("decoder depth")):
                with self.assertRaisesRegex(ValueError, "history cache JSON is too deeply nested") as raised:
                    progress_history.load_cache(path, "signature")
            self.assertIn(str(path), str(raised.exception))
            self.assertEqual(path.read_bytes(), b"preserve cache")

    def test_duplicate_cache_commit_is_rejected_before_writing_reports(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "reports"
            output.mkdir()
            csv_report = output / "history.csv"
            csv_report.write_bytes(b"previous CSV")
            cache = root / "counts.json"
            checkout = root / "checkout"
            subprocess.run(["git", "init", "-q", str(checkout)], check=True)
            day = "2026-01-01"
            commit(checkout, day, "example", "int APS5_VABI Ready() { return 1; }\n")
            sha = subprocess.check_output(["git", "-C", str(checkout), "rev-parse", "HEAD"], text=True).strip()
            counts = {"libraries": {"done": 1, "total": 2, "percent": 50},
                      "shaders": {"done": 0, "total": 1, "percent": 0}, "shader_metric": "legacy"}
            changed = {**counts, "libraries": {"done": 2, "total": 2, "percent": 100}}
            original = (f'{{"schema_version":2,"rules":"{progress_history.cache_signature()}",'
                        f'"commits":{{"{sha}":{json.dumps(counts)},"{sha}":{json.dumps(changed)}}}}}').encode()
            cache.write_bytes(original)
            completed = subprocess.run([sys.executable, str(Path(progress_history.__file__)), str(output), "--csv",
                                        "--cache", str(cache), "--since", day, "--until", day],
                                       capture_output=True, timeout=10, env={**os.environ, "GIT_DIR": str(checkout / ".git")})
            self.assertEqual(completed.returncode, 2, (completed.stdout, completed.stderr, csv_report.read_bytes()))
            self.assertIn(f"{cache}: duplicate JSON key '{sha}'".encode(), completed.stderr)
            self.assertEqual(cache.read_bytes(), original)
            self.assertEqual(csv_report.read_bytes(), b"previous CSV")
            self.assertFalse((output / "history.json").exists())

    def test_real_deep_cache_cli_is_bounded_and_preserves_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / "counts.json"
            original = ("[" * 20000 + "0" + "]" * 20000).encode()
            cache.write_bytes(original)
            completed = subprocess.run([sys.executable, str(Path(progress_history.__file__)), str(root / "reports"), "--cache", str(cache)], capture_output=True, timeout=10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual(completed.stdout, b"")
            self.assertNotIn(b"Traceback", completed.stderr)
            self.assertIn(b"counts.json", completed.stderr)
            self.assertFalse((root / "reports").exists())
            self.assertEqual(cache.read_bytes(), original)

    def test_pages_restores_and_saves_the_cache_it_passes(self):
        workflow = (progress.ROOT / ".github/workflows/pages.yml").read_text(encoding="utf-8")
        steps = workflow.split("      - ")
        history = [step for step in steps if step.startswith("run: python3 tools/progress_history.py")]
        self.assertEqual(len(history), 1)
        self.assertIn(" --cache ", history[0])
        cache = history[0].split("--cache ", 1)[1].split()[0]
        index = steps.index(history[0])
        self.assertIn("uses: actions/cache/restore@", steps[index - 1])
        self.assertIn(f"path: {cache}\n", steps[index - 1])
        self.assertIn("uses: actions/cache/save@", steps[index + 1])
        self.assertIn(f"path: {cache}\n", steps[index + 1])
        self.assertFalse(cache.startswith("build-wasm/"))


class LocationAndSeriesTests(unittest.TestCase):
    def test_used_shader_metrics_lists_only_series_with_counts(self):
        points = [{"shaders": 3}, {"shader_metric": "legacy", "shaders": 4}]
        self.assertEqual(progress_history.used_shader_metrics(points), ["decoded", "legacy"])

    def test_same_location_compares_real_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            file = Path(directory) / "history.json"
            file.write_text("{}", encoding="utf-8")
            self.assertTrue(progress_history.same_location(file, Path(directory) / "." / "history.json"))
            self.assertFalse(progress_history.same_location(file, Path(directory) / "other.json"))


class UtcDayTests(unittest.TestCase):
    def test_utc_day_accepts_valid_dates_only(self):
        import argparse
        import progress_history
        self.assertEqual(progress_history.utc_day("2026-11-16"), "2026-11-16")
        for value in ("2026-02-30", "16-11-2026", "2026-11-16T00:00"):
            with self.assertRaises(argparse.ArgumentTypeError, msg=value):
                progress_history.utc_day(value)


class SpreadTests(unittest.TestCase):
    def test_spread_pushes_close_values_apart(self):
        import progress_history
        self.assertEqual(progress_history.spread([0, 5, 100], gap=15), [0, 15, 100])
        self.assertEqual(progress_history.spread([10, 10, 10], gap=5), [10, 15, 20])
class LabelledTests(unittest.TestCase):
    def test_labelled_depends_on_span_and_weekday(self):
        import datetime
        import progress_history
        day = datetime.date(2026, 1, 5)
        self.assertEqual(day.weekday(), 0)
        self.assertEqual(progress_history.labelled(day, 10), "Jan 5")
        self.assertEqual(progress_history.labelled(day, 100), "Jan 5")
        self.assertEqual(progress_history.labelled(day, 200), "Jan 2026")
        self.assertEqual(progress_history.labelled(datetime.date(2026, 1, 12), 200), "")


class ShaderCountsTests(unittest.TestCase):
    def test_shader_counts_follow_the_point_metric(self):
        import progress_history
        point = {"shaders": 3, "shader_metric": "decoded", "gfx1013": 7}
        self.assertEqual(progress_history.shader_metric({}), "decoded")
        self.assertEqual(progress_history.shader_counts(point, "decoded"), 3)
        self.assertIsNone(progress_history.shader_counts(point, "other"))
        self.assertEqual(progress_history.shader_counts(point, "gfx1013"), 7)

    def test_measure_and_render_without_shader_tree(self):
        import csv
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            library = root / "core/libs/prx/libSceExample"
            library.mkdir(parents=True, exist_ok=True)
            (library / "Export.cpp").write_text("int APS5_VABI A() { return 0; }\n", encoding="utf-8")
            env = {**os.environ, "GIT_AUTHOR_DATE": "2026-12-01T12:00:00Z", "GIT_COMMITTER_DATE": "2026-12-01T12:00:00Z"}
            subprocess.run(["git", "-C", directory, "add", "-A"], check=True)
            subprocess.run(["git", "-C", directory, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "prx only"],
                           check=True, env=env)
            output = root / "reports"
            cache = root / "cache.json"
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                with contextlib.redirect_stdout(io.StringIO()):
                    progress_history.main([str(output), "--csv", "--cache", str(cache)])
                with contextlib.redirect_stdout(io.StringIO()), \
                        patch.object(progress_history, "measure", side_effect=AssertionError("cache missed")):
                    progress_history.main([str(output), "--csv", "--cache", str(cache)])
            points = json.loads((output / "history.json").read_text(encoding="utf-8"))
            self.assertEqual(len(points), 1)
            self.assertEqual(points[0]["libraries"], {"done": 1, "total": 1, "percent": 100.0})
            self.assertIsNone(points[0]["shaders"])
            self.assertIsNone(points[0]["shader_metric"])
            self.assertIn("System library functions", (output / "history.svg").read_text(encoding="utf-8"))
            self.assertNotIn("RDNA2 reference shader forms", (output / "history.svg").read_text(encoding="utf-8"))
            with (output / "history.csv").open(newline="", encoding="utf-8") as stream:
                rows = list(csv.DictReader(stream))
            self.assertEqual(rows[0]["shaders_done"], "")
            self.assertEqual(rows[0]["shader_metric"], "")

    def test_skips_commits_without_opcodes_when_ref_has_shader_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            empty_lib = root / "core/libs/prx/libSceEmpty"
            empty_lib.mkdir(parents=True, exist_ok=True)
            (empty_lib / "CMakeLists.txt").write_text("# empty\n", encoding="utf-8")
            env_1 = {**os.environ, "GIT_AUTHOR_DATE": "2026-08-20T12:00:00Z", "GIT_COMMITTER_DATE": "2026-08-20T12:00:00Z"}
            subprocess.run(["git", "-C", directory, "add", "-A"], check=True)
            subprocess.run(["git", "-C", directory, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "empty prx"],
                           check=True, env=env_1)
            lib = root / "core/libs/prx/libSceExample"
            lib.mkdir(parents=True, exist_ok=True)
            (lib / "Export.cpp").write_text("int APS5_VABI A() { return 0; }\n", encoding="utf-8")
            env_2 = {**os.environ, "GIT_AUTHOR_DATE": "2026-08-25T12:00:00Z", "GIT_COMMITTER_DATE": "2026-08-25T12:00:00Z"}
            subprocess.run(["git", "-C", directory, "add", "-A"], check=True)
            subprocess.run(["git", "-C", directory, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "prx before shader"],
                           check=True, env=env_2)
            commit(root, "2026-09-15", "with shader", "int APS5_VABI A() { return 0; }\nint APS5_VABI B() { return 0; }\n")
            subprocess.run(["git", "-C", directory, "branch", "with-shader"], check=True)
            subprocess.run(["git", "-C", directory, "rm", "-rq", "core/shader"], check=True)
            env_4 = {**os.environ, "GIT_AUTHOR_DATE": "2026-09-16T12:00:00Z", "GIT_COMMITTER_DATE": "2026-09-16T12:00:00Z"}
            subprocess.run(["git", "-C", directory, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "drop shader"],
                           check=True, env=env_4)
            cache = root / "cache.json"
            with patch.multiple(progress, ROOT=root, PRX=root / "core/libs/prx", OPCODES=root / OPCODES):
                with_shader = progress_history.collect("with-shader", cache)
                self.assertEqual([point["date"] for point in with_shader], ["2026-09-15"])
                self.assertEqual(with_shader[0]["shader_metric"], "legacy")
                without_shader = progress_history.collect("HEAD", cache)
                self.assertEqual([point["date"] for point in without_shader],
                                 ["2026-08-20", "2026-08-25", "2026-09-15", "2026-09-16"])
                self.assertIsNone(without_shader[0]["shaders"])
                self.assertEqual(without_shader[2]["shader_metric"], "legacy")
                self.assertIsNone(without_shader[3]["shaders"])
                self.assertIsNone(without_shader[3]["shader_metric"])
                again_with_shader = progress_history.collect("with-shader", cache)
                self.assertEqual([point["date"] for point in again_with_shader], ["2026-09-15"])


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
        with patch.object(progress_history.sys, "stdout", out), patch.object(progress_history.sys, "stderr", err):
            try:
                progress_history.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class ClosedPipeTests(unittest.TestCase):
    def points(self):
        metric = {"done": 1, "total": 2, "percent": 50}
        return [{"date": "2026-01-01", "commit": "a" * 40, "libraries": metric, "shaders": metric}]

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            stream = os.fdopen(write_fd, "w", encoding="utf-8")
            errors = io.StringIO()
            try:
                with patch.object(progress_history, "collect", return_value=self.points()), \
                        patch.object(sys, "stdout", stream), patch.object(sys, "stderr", errors):
                    code = progress_history.main([str(Path(directory) / "reports")])
                stream.close()
                self.assertIsNone(code)
                self.assertEqual(errors.getvalue(), "")
            finally:
                if not stream.closed:
                    try:
                        stream.close()
                    except OSError:
                        pass

    def test_write_stdout_ignores_absent_stdout(self):
        original = progress_history.sys.stdout
        try:
            progress_history.sys.stdout = None
            progress_history.write_stdout("output")
        finally:
            progress_history.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = progress_history.sys.stdout
        try:
            broken = BrokenPipe()
            progress_history.sys.stdout = broken
            with patch.object(progress_history.os, "open", side_effect=OSError(24, "too many open files")):
                progress_history.write_stdout("output")
            self.assertIsNot(progress_history.sys.stdout, broken)
            progress_history.sys.stdout.flush()
        finally:
            progress_history.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = progress_history.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            progress_history.sys.stdout = broken
            with patch.object(progress_history.os, "open", return_value=devnull), \
                    patch.object(progress_history.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                progress_history.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(progress_history.sys.stdout, broken)
            progress_history.sys.stdout.flush()
        finally:
            progress_history.sys.stdout = original


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def progress_history_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(ProgressHistoryTests)
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def progress_history_test_shard(shard, shard_count=PROGRESS_HISTORY_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = progress_history_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class ProgressHistoryShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in progress_history_test_cases()]
        sharded = [test.id() for shard in range(PROGRESS_HISTORY_TEST_SHARDS)
                   for test in iter_test_cases(progress_history_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(progress_history_test_shard(shard)))) > 0
                            for shard in range(PROGRESS_HISTORY_TEST_SHARDS)))

    def test_invalid_shard_is_rejected(self):
        for shard, count in ((0, 0), (-1, 2), (2, 2)):
            with self.subTest(shard=shard, count=count), self.assertRaises(ValueError):
                progress_history_test_shard(shard, count)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_progress_history.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = progress_history_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
