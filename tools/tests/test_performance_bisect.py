from pathlib import Path
import errno
import json
import math
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import performance_bisect


GOOD = "1" * 40
IDENTITY = {"os": "Linux", "gpu": "GPU", "driver": "Driver", "cpu": "CPU",
            "title_id": "PPSA00000", "title": "Example", "content_version": "01.00", "pad_timeline": "none"}
PERFORMANCE_BISECT_TEST_SHARDS = 4


class RecipeTests(unittest.TestCase):
    def make_recipe(self, root):
        game = root / "game"
        game.mkdir()
        titles = root / "titles.json"
        titles.write_text("{}", encoding="utf-8")
        return {"title_id": "PPSA00000", "build_commands": [["cmake", "--build", "{build_dir}"]],
                "build_dir": "build", "games": [str(game)], "titles": str(titles), "seconds": 20,
                "repetitions": 3, "regression_pct": 5, "max_spread_pct": 3}

    def test_loads_bom_prefixed_utf8_recipe(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            path = root / "recipe.json"
            path.write_text(json.dumps(self.make_recipe(root)), encoding="utf-8-sig")
            self.assertEqual(performance_bisect.load_recipe(path)["title_id"], "PPSA00000")

    def test_loads_valid_recipe_and_normalizes_external_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe_path = root / "recipe.json"
            recipe_path.write_text(json.dumps(self.make_recipe(root)), encoding="utf-8")
            recipe = performance_bisect.load_recipe(recipe_path)
            self.assertEqual(recipe["title_id"], "PPSA00000")
            self.assertEqual(recipe["build_dir"], "build")
            self.assertEqual(recipe["repetitions"], 3)
            self.assertEqual(recipe["titles"], str((root / "titles.json").resolve()))
            self.assertEqual(recipe["games"], [str((root / "game").resolve())])

    def test_rejects_recipe_typo_and_bad_title_id(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe = self.make_recipe(root)
            for key, value in (("title_id", "not-a-title"), ("build_commands", []),
                               ("build_dir", "../outside"), ("build_dir", "."), ("seconds", 10),
                               ("repetitions", 2), ("regression_pct", 100),
                               ("max_spread_pct", math.inf)):
                with self.subTest(key=key):
                    bad = dict(recipe, **{key: value})
                    path = root / f"{key}.json"
                    path.write_text(json.dumps(bad), encoding="utf-8")
                    with self.assertRaises(ValueError):
                        performance_bisect.load_recipe(path)

    def test_rejects_oversized_percentage_integers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe = self.make_recipe(root)
            path = root / "recipe.json"
            for name in ("regression_pct", "max_spread_pct"):
                for value in (10 ** 400, -(10 ** 400), math.inf, -math.inf, math.nan):
                    with self.subTest(name=name, value=value):
                        path.write_text(json.dumps(dict(recipe, **{name: value})), encoding="utf-8")
                        with self.assertRaisesRegex(ValueError, "recipe." + name):
                            performance_bisect.load_recipe(path)

    def test_cli_reports_oversized_percentages_before_bisection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe = self.make_recipe(root)
            path = root / "recipe.json"
            output = root / "report.json"
            for name in ("regression_pct", "max_spread_pct"):
                with self.subTest(name=name):
                    path.write_text(json.dumps(dict(recipe, **{name: 10 ** 400})), encoding="utf-8")
                    result = subprocess.run([sys.executable, performance_bisect.__file__, "--recipe", str(path),
                                             "--repo", str(root / "not-a-repository"), "--good", "good", "--bad", "bad",
                                             "--output", str(output)], capture_output=True, timeout=10)
                    error = result.stderr.decode("utf-8")
                    self.assertEqual(result.returncode, 2, error)
                    self.assertIn("recipe." + name, error)
                    self.assertNotIn("Traceback", error)
                    self.assertEqual(result.stdout, b"")
                    self.assertFalse(output.exists())

    def test_resolves_relative_paths_from_the_recipe_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            game = config / "packages"
            game.mkdir()
            (config / "titles.json").write_text("{}", encoding="utf-8")
            recipe = self.make_recipe(root)
            recipe.update(games=["packages"], titles="titles.json")
            path = config / "recipe.json"
            path.write_text(json.dumps(recipe), encoding="utf-8")
            loaded = performance_bisect.load_recipe(path)
            self.assertEqual(loaded["games"], [str(game.resolve())])
            self.assertEqual(loaded["titles"], str((config / "titles.json").resolve()))

    def test_rejects_empty_game_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe = self.make_recipe(root)
            recipe["games"] = [""]
            path = root / "recipe.json"
            path.write_text(json.dumps(recipe), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "non-empty paths"):
                performance_bisect.load_recipe(path)

    def test_rejects_unknown_fields_and_non_string_optional_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            recipe = self.make_recipe(root)
            for key, value in (("repetiton", 3), ("titles", []), ("content", 4)):
                with self.subTest(key=key):
                    path = root / f"invalid-{key}.json"
                    path.write_text(json.dumps(dict(recipe, **{key: value})), encoding="utf-8")
                    with self.assertRaises(ValueError):
                        performance_bisect.load_recipe(path)

    def test_rejects_duplicate_fields(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            text = json.dumps(self.make_recipe(root))
            for name, value in (("regression_pct", "50"), ("title_id", '"PPSA00001"')):
                with self.subTest(name=name):
                    path = root / f"duplicate-{name}.json"
                    path.write_text(text[:-1] + f', "{name}": {value}}}', encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, f"recipe has a duplicate field: {name}"):
                        performance_bisect.load_recipe(path)


class SummaryValidationTests(unittest.TestCase):
    def test_native_identity_cannot_be_certified_by_source_or_saved_status(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.json"
            rejected = [None, {}, {"status": "matched"},
                {"summary": [{"commit": "2" * 12, "dirty": False}]},
                {"summary": [{"commit": GOOD[:12], "dirty": True}]},
                {"summary": [{"commit": GOOD[:12], "dirty": 0}]},
                {"summary": [{"commit": GOOD[:12], "dirty": False}], "summary_errors": {"malformed_rows": 1}},
                {"summary": [{"commit": GOOD[:12], "dirty": False}], "summary_errors": {"malformed_rows": False}},
                {"summary": [{"commit": GOOD[:12], "dirty": False}], "report": {"commit": GOOD, "modified": True}},
                {"summary": [{"commit": GOOD[:12], "dirty": False}], "report": {"commit": "2" * 40, "modified": False}}]
            for native in rejected:
                summary = {"build": {"commit": GOOD[:7], "dirty": False}, "machine": IDENTITY,
                    "titles": {"PPSA00000": {"name": "Example", "version": "01.00", "runs": [
                        {"outcome": "rendering", "fps": 60, "native": native}]}}}
                path.write_text(json.dumps(summary), encoding="utf-8")
                with self.subTest(native=native), self.assertRaisesRegex(ValueError, "native"):
                    performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_rejects_a_non_object_title_catalog(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.json"
            summary = {"build": {"commit": GOOD[:7], "dirty": False}, "machine": IDENTITY}
            for catalog in (None, [], "PPSA00000", 1):
                with self.subTest(catalog=catalog):
                    path.write_text(json.dumps(dict(summary, titles=catalog)), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, "missing machine or title data"):
                        performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_requires_clean_expected_commit_and_rendering_result(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.json"
            summary = {"build": {"commit": GOOD[:7], "dirty": False}, "machine": IDENTITY,
                       "titles": {"PPSA00000": {"name": "Example", "version": "01.00",
                                                   "runs": [{"outcome": "rendering", "fps": 60,
                                                       "native": {"summary": [{"commit": GOOD[:12], "dirty": False}]}}]}}}
            path.write_text(json.dumps(summary), encoding="utf-8")
            self.assertEqual(performance_bisect.sample_summary(path, "PPSA00000", GOOD)["fps"], 60)
            summary["build"]["commit"] = GOOD[:9]
            path.write_text(json.dumps(summary), encoding="utf-8")
            self.assertEqual(performance_bisect.sample_summary(path, "PPSA00000", GOOD)["fps"], 60)
            summary["build"]["commit"] = GOOD[:7]
            summary["build"]["dirty"] = True
            path.write_text(json.dumps(summary), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "not the requested clean commit"):
                performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_rejects_non_rendering_and_non_finite_fps(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.json"
            summary = {"build": {"commit": GOOD[:7], "dirty": False}, "machine": IDENTITY,
                       "titles": {"PPSA00000": {"name": "Example", "version": "01.00",
                                                   "runs": [{"outcome": "stalled", "fps": 60}]}}}
            for outcome, fps in (("stalled", 60), ("incomplete", 60), ("rendering", math.inf), ("rendering", 0), ("rendering", 10**309)):
                summary["titles"]["PPSA00000"]["runs"] = [{"outcome": outcome, "fps": fps}]
                path.write_text(json.dumps(summary), encoding="utf-8")
                with self.subTest(outcome=outcome, fps=fps), self.assertRaisesRegex(ValueError, "did not render"):
                    performance_bisect.sample_summary(path, "PPSA00000", GOOD)


class MeasurementStabilityTests(unittest.TestCase):
    def test_summarizes_repeated_fps_with_median(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (60.0, 61.0, 59.0)]
        result = performance_bisect.summarize(samples, 5)
        self.assertEqual(result["median_fps"], 60.0)
        self.assertAlmostEqual(result["spread_pct"], 200 / 60)

    def test_accepts_decimal_spread_at_the_limit(self):
        cases = (((39.4, 40.0, 40.6), 40.0), ((39.4, 40.6), 40.0),
                 ((10.49025, 10.6, 10.7, 10.80975), 10.65))
        for values, median in cases:
            with self.subTest(values=values):
                samples = [{"fps": value, "identity": IDENTITY} for value in values]
                result = performance_bisect.summarize(samples, 3.0)
                self.assertAlmostEqual(result["median_fps"], median)
                self.assertEqual(result["spread_pct"], 3.0)
                with self.assertRaisesRegex(ValueError, "exceeds"):
                    performance_bisect.summarize(samples, math.nextafter(3.0, 0.0))

    def test_exact_spread_for_nearby_samples(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (60, 60, 60.00000000000001)]
        summary = performance_bisect.summarize(samples, 3)
        self.assertEqual(summary["spread_pct"], 1e-12 / 60)

    def test_large_spread_rejection_is_finite(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (1.0, 1.0, 1e307)]
        with self.assertRaisesRegex(ValueError, "measurement spread .*exceeds") as caught:
            performance_bisect.summarize(samples, 3)
        self.assertNotIn("inf%", str(caught.exception))

    def test_rejects_decimal_spread_just_above_the_limit(self):
        samples = [{"fps": value, "identity": IDENTITY}
                   for value in (39.4, 40.0, math.nextafter(40.6, math.inf))]
        with self.assertRaisesRegex(ValueError, "exceeds"):
            performance_bisect.summarize(samples, 3.0)

    def test_spread_error_distinguishes_the_limit(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (39.4, 40.0, 40.6)]
        limit = math.nextafter(3.0, 0.0)
        with self.assertRaises(ValueError) as caught:
            performance_bisect.summarize(samples, limit)
        self.assertIn(f"3.00% exceeds the {limit}% limit", str(caught.exception))
        samples = [{"fps": value, "identity": IDENTITY} for value in (60, 60, 60.01)]
        with self.assertRaises(ValueError) as caught:
            performance_bisect.summarize(samples, 1 / 60)
        self.assertIn(f"measurement spread exceeds the {1 / 60}% limit", str(caught.exception))

    def test_spread_error_retains_small_percentages(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (50, 50, 50.001)]
        with self.assertRaises(ValueError) as caught:
            performance_bisect.summarize(samples, 0.001)
        self.assertIn("0.002% exceeds the 0.001% limit", str(caught.exception))

    def test_rejects_noisy_samples_and_identity_drift(self):
        for samples, limit in (([], 5), ([{"fps": value, "identity": IDENTITY} for value in (50, 60, 70)], 5),
                               ([{"fps": 60, "identity": IDENTITY}, {"fps": 60, "identity": dict(IDENTITY, gpu="Other")}], 5)):
            with self.subTest(samples=samples), self.assertRaises(ValueError):
                performance_bisect.summarize(samples, limit)

    def test_regression_requires_the_declared_slowdown_threshold(self):
        self.assertFalse(performance_bisect.is_regression(58, 60, 5))
        self.assertTrue(performance_bisect.is_regression(57, 60, 5))

    def test_regression_counts_a_decimal_value_at_the_threshold(self):
        self.assertTrue(performance_bisect.is_regression(43.7, 46.0, 5.0))
        self.assertFalse(performance_bisect.is_regression(43.7000000001, 46.0, 5.0))

    def test_even_sample_median_counts_at_regression_threshold(self):
        runs = {"good": [57.0] * 4, "middle": [54.0, 54.1, 54.2, 54.3], "bad": [53.0] * 4}
        measurements = {}
        for commit, values in runs.items():
            samples = [{"fps": value, "identity": IDENTITY} for value in values]
            measurements[commit] = performance_bisect.summarize(samples, 3.0)

        self.assertEqual(measurements["middle"]["median_fps"], 54.15)
        performance_bisect.validate_regression_endpoints(measurements["good"], measurements["middle"], 5.0)
        bracket = performance_bisect.find_first_bad_commit(
            "good", measurements["good"]["median_fps"], ["middle", "bad"], 5.0, measurements.__getitem__)
        self.assertEqual(bracket, ("middle", "good"))

    def test_candidate_identity_must_match_baseline(self):
        with self.assertRaisesRegex(ValueError, "identity changed"):
            performance_bisect.require_same_identity({"identity": IDENTITY}, {"identity": dict(IDENTITY, driver="Other")})

class GitHistoryCase(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.repo = Path(self.directory.name) / "repo"
        self.repo.mkdir()
        subprocess.run(["git", "init", "-q", "-b", "main", str(self.repo)], check=True)
        subprocess.run(["git", "-C", str(self.repo), "config", "user.name", "Test"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "config", "user.email", "test@example.invalid"], check=True)
        stream = ""
        for text in ["zero", *(f"step-{index}" for index in range(1, 8))]:
            message = f"test: {text}"
            stream += (f"commit refs/heads/main\ncommitter Test <test@example.invalid> 1700000000 +0000\n"
                       f"data {len(message)}\n{message}\nM 100644 inline state\ndata {len(text)}\n{text}\n")
        subprocess.run(["git", "-C", str(self.repo), "fast-import", "--quiet"], input=stream.encode(), check=True)
        subprocess.run(["git", "-C", str(self.repo), "reset", "-q", "--hard"], check=True)
        self.good, *self.commits = performance_bisect.git(self.repo, "rev-list", "--reverse", "HEAD").split()

    def commit(self, text):
        (self.repo / "state").write_text(text, encoding="utf-8")
        subprocess.run(["git", "-C", str(self.repo), "add", "state"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "commit", "-qm", f"test: {text}"], check=True)
        return performance_bisect.git(self.repo, "rev-parse", "HEAD")


class GitHistoryTests(GitHistoryCase):
    def test_resolves_first_parent_range_and_checks_ancestry(self):
        good, bad, commits = performance_bisect.first_parent_commits(self.repo, self.good, self.commits[-1])
        self.assertEqual(good, self.good)
        self.assertEqual(bad, self.commits[-1])
        self.assertEqual(commits, self.commits)
        with self.assertRaisesRegex(ValueError, "ancestor"):
            performance_bisect.first_parent_commits(self.repo, self.commits[-1], self.good)



class CommandTests(unittest.TestCase):
    def test_command_placeholders_expand_as_literal_arguments(self):
        values = {"worktree": Path("/tmp/source"), "build_dir": Path("/tmp/source/build"),
                  "result_dir": Path("/tmp/results"), "commit": "abc123"}
        command = ["cmake", "--build", "{build_dir}", "literal;argument", "{commit}"]
        self.assertEqual(performance_bisect.format_command(command, values),
                         ["cmake", "--build", str(Path("/tmp/source/build")), "literal;argument", "abc123"])

    def test_build_commands_expand_paths_without_a_shell(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source {commit}"
            source.mkdir()
            subprocess.run(["git", "init", "-q", str(source)], check=True)
            subprocess.run(["git", "-C", str(source), "config", "user.name", "Test"], check=True)
            subprocess.run(["git", "-C", str(source), "config", "user.email", "test@example.invalid"], check=True)
            (source / "source.cpp").write_text("source", encoding="utf-8")
            subprocess.run(["git", "-C", str(source), "add", "source.cpp"], check=True)
            subprocess.run(["git", "-C", str(source), "commit", "-qm", "test: source"], check=True)
            build_dir = source / "build"
            recipe = {"build_dir": "build", "build_commands": [[sys.executable, "-c",
                       "from pathlib import Path; import sys; Path(sys.argv[1]).mkdir(parents=True)", "{build_dir}"]]}
            actual = performance_bisect.run_build_commands(source, recipe, GOOD, root / "results")
            self.assertEqual(actual, build_dir)
            self.assertTrue(build_dir.is_dir())



class TitleRunIntegrationTests(unittest.TestCase):
    def test_title_runner_sample_is_parsed_from_its_output_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tools = root / "tools"
            tools.mkdir()
            fake_runner = tools / "title_run.py"
            fake_runner.write_text("""import json, pathlib, subprocess, sys
args = sys.argv[1:]
out = pathlib.Path(args[args.index('--out') + 1])
build = pathlib.Path(args[args.index('--build') + 1])
commit = subprocess.check_output(['git', '-C', str(build.parent), 'rev-parse', '--short', 'HEAD'], text=True).strip()
target = out / 'run' / 'summary.json'
target.parent.mkdir(parents=True)
target.write_text(json.dumps({'build': {'commit': commit, 'dirty': False}, 'machine': {'os': 'Linux', 'gpu': 'GPU', 'driver': 'Driver', 'cpu': 'CPU'}, 'titles': {'PPSA00000': {'name': 'Example', 'version': '01.00', 'runs': [{'outcome': 'rendering', 'fps': 60.0, 'native': {'summary': [{'commit': commit, 'dirty': False}]}}]}}}))
""", encoding="utf-8")
            repo = root / "repo"
            repo.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.name", "Test"], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.email", "test@example.invalid"], check=True)
            (repo / "source").write_text("source", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "source"], check=True)
            subprocess.run(["git", "-C", str(repo), "commit", "-qm", "test: source"], check=True)
            commit = subprocess.check_output(["git", "-C", str(repo), "rev-parse", "HEAD"], text=True).strip()
            game = root / "game"
            game.mkdir()
            titles = root / "titles.json"
            titles.write_text("{}", encoding="utf-8")
            recipe = {"title_id": "PPSA00000", "games": [str(game)], "titles": str(titles), "seconds": 20, "content": None}
            result_dir = root / "sample"
            with patch.object(performance_bisect, "TOOLS_DIR", tools):
                sample = performance_bisect.run_sample(repo, repo / "build", result_dir, recipe, commit)
            self.assertEqual(sample["fps"], 60)
            self.assertEqual(sample["identity"]["gpu"], "GPU")
            self.assertTrue((result_dir / "run" / "summary.json").is_file())



class CommitMeasurementTests(unittest.TestCase):
    def test_measures_every_configured_run_at_the_requested_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            worktree = root / "worktree"
            worktree.mkdir()
            results = root / "results"
            results.mkdir()
            recipe = {"repetitions": 3, "max_spread_pct": 5}
            sample = {"fps": 60.0, "identity": IDENTITY}
            with patch.object(performance_bisect, "git") as git, \
                    patch.object(performance_bisect, "run_build_commands", return_value=worktree / "build") as build, \
                    patch.object(performance_bisect, "run_sample", return_value=sample) as run:
                measurement = performance_bisect.measure_commit("repo", worktree, results, recipe, GOOD)
            git.assert_called_once_with(worktree, "checkout", "--detach", "--force", GOOD)
            build.assert_called_once_with(worktree, recipe, GOOD, results / GOOD)
            self.assertEqual(run.call_count, 3)
            self.assertEqual(measurement["median_fps"], 60.0)
            self.assertTrue((results / GOOD).is_dir())


class ReportTests(unittest.TestCase):
    def test_report_is_written_once_as_complete_json(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "nested" / "report.json"
            performance_bisect.write_report(path, {"result": "first bad"})
            self.assertEqual(json.loads(path.read_text(encoding="utf-8")), {"result": "first bad"})
            with self.assertRaisesRegex(ValueError, "already exists"):
                performance_bisect.write_report(path, {"result": "overwrite"})
            self.assertEqual(json.loads(path.read_text(encoding="utf-8")), {"result": "first bad"})

    def test_report_falls_back_to_replace_when_hardlinks_are_unavailable(self):
        windows_unsupported = OSError(errno.EINVAL, "Windows hard links are unsupported")
        windows_unsupported.winerror = 50
        for failure in (PermissionError(errno.EACCES, "denied"), NotImplementedError(),
                        OSError(errno.ENOTSUP, "unsupported"), windows_unsupported):
            with self.subTest(failure=failure):
                with tempfile.TemporaryDirectory() as directory:
                    path = Path(directory) / "nested" / "report.json"
                    with patch("os.link", side_effect=failure):
                        performance_bisect.write_report(path, {"result": "first bad"})
                    self.assertEqual(json.loads(path.read_text(encoding="utf-8")), {"result": "first bad"})
                    self.assertEqual([item.name for item in path.parent.iterdir()], ["report.json"])
                    with self.assertRaisesRegex(ValueError, "already exists"):
                        performance_bisect.write_report(path, {"result": "overwrite"})
                    self.assertEqual(json.loads(path.read_text(encoding="utf-8")), {"result": "first bad"})

    def test_report_reraises_unexpected_link_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "nested" / "report.json"
            with patch("os.link", side_effect=OSError(errno.ENOSPC, "no space")):
                with self.assertRaises(OSError):
                    performance_bisect.write_report(path, {"result": "first bad"})
            self.assertFalse(path.exists())
            self.assertEqual(list(path.parent.iterdir()), [])


class EndpointValidationTests(unittest.TestCase):
    def test_endpoint_error_preserves_threshold(self):
        baseline = {"median_fps": 50, "identity": IDENTITY}
        endpoint = {"median_fps": 49.9995, "identity": IDENTITY}
        with self.assertRaises(ValueError) as caught:
            performance_bisect.validate_regression_endpoints(baseline, endpoint, 0.002)
        self.assertIn("not at least 0.002% slower", str(caught.exception))
        self.assertIn("FPS change -0.001%", str(caught.exception))
        performance_bisect.validate_regression_endpoints(baseline, endpoint, 0.001)

    def test_regression_errors_display_actual_percentage(self):
        baseline = {"median_fps": 100, "identity": IDENTITY}
        for fps, expected in ((96, "-4.00%"), (100, "0.00%"), (102, "2.00%")):
            endpoint = {"median_fps": fps, "identity": IDENTITY}
            with self.subTest(fps=fps):
                with self.assertRaises(ValueError) as caught:
                    performance_bisect.validate_regression_endpoints(baseline, endpoint, 5)
                self.assertIn(f"FPS change {expected}", str(caught.exception))

    def test_endpoint_compares_unrounded_sample_medians(self):
        for good, bad in (([60.0] * 4, [56.999, 57.001000000000005] * 2),
                          ([59.998, 60.001999999999995] * 2, [57.0] * 4)):
            with self.subTest(good=good, bad=bad):
                baseline, endpoint = [
                    performance_bisect.summarize([{"fps": fps, "identity": IDENTITY} for fps in values], 3)
                    for values in (good, bad)
                ]
                self.assertEqual((baseline["median_fps"], endpoint["median_fps"]), (60.0, 57.0))
                with self.assertRaisesRegex(ValueError, "bad endpoint"):
                    performance_bisect.validate_regression_endpoints(baseline, endpoint, 5)

    def test_requires_slow_endpoint_and_matching_measurement_identity(self):
        baseline = {"median_fps": 60.0, "identity": IDENTITY}
        self.assertIsNone(performance_bisect.validate_regression_endpoints(
            baseline, {"median_fps": 57.0, "identity": IDENTITY}, 5.0))
        with self.assertRaisesRegex(ValueError, "bad endpoint"):
            performance_bisect.validate_regression_endpoints(
                baseline, {"median_fps": 59.0, "identity": IDENTITY}, 5.0)
        with self.assertRaisesRegex(ValueError, "identity changed"):
            performance_bisect.validate_regression_endpoints(
                baseline, {"median_fps": 50.0, "identity": dict(IDENTITY, gpu="Other")}, 5.0)


class BisectSearchTests(unittest.TestCase):
    def test_binary_search_uses_unrounded_medians(self):
        samples = [{"fps": fps, "identity": IDENTITY} for fps in [56.999, 57.001000000000005] * 2]
        results = {"good": {"median_fps": 60}, "middle": performance_bisect.summarize(samples, 3),
                   "bad": {"median_fps": 56}}
        bracket = performance_bisect.find_first_bad_commit("good", 60, ["middle", "bad"], 5, results.__getitem__)
        self.assertEqual(bracket, ("bad", "middle"))

    def test_binary_search_returns_the_first_bad_and_previous_good_commit(self):
        commits = [f"commit-{index}" for index in range(1, 8)]
        values = {commit: 60.0 for commit in commits}
        values["good"] = 60.0
        values.update({commit: 54.0 for commit in commits[4:]})
        requests = []

        def measure(commit):
            requests.append(commit)
            return {"median_fps": values[commit]}

        first_bad, previous_good = performance_bisect.find_first_bad_commit("good", 60.0, commits, 5, measure)
        self.assertEqual(first_bad, commits[4])
        self.assertEqual(previous_good, commits[3])
        self.assertLessEqual(len(requests), 4)
        self.assertIn(previous_good, requests)


class BisectReportTests(unittest.TestCase):
    def test_unrepresentable_change_is_unknown(self):
        measurements = {name: {"median_fps": fps, "identity": IDENTITY}
                        for name, fps in (("good", 1), ("fast", 1e307), ("bad", 0.95))}
        report = performance_bisect.make_report("good", "bad", ["fast", "bad"], "bad", "fast",
                                                measurements, {"regression_pct": 5, "max_spread_pct": 3})
        fast, bad = json.loads(json.dumps(report, allow_nan=False))["measurements"]
        self.assertIsNone(fast["fps_change_pct_from_good"])
        self.assertEqual((fast["median_fps"], fast["verdict"]), (1e307, "improvement"))
        self.assertEqual((bad["fps_change_pct_from_good"], bad["verdict"]), (-5, "regression"))

    def test_report_uses_exact_median_changes(self):
        runs = {"good": [60.0] * 4, "faster": [59.999, 60.001000000000005] * 2,
                "near": [56.999, 57.001000000000005] * 2, "bad": [57.0] * 4}
        measurements = {
            commit: performance_bisect.summarize([{"fps": fps, "identity": IDENTITY} for fps in values], 3)
            for commit, values in runs.items()
        }
        report = performance_bisect.make_report("good", "bad", ["faster", "near", "bad"], "bad", "near",
                                                measurements, {"regression_pct": 5, "max_spread_pct": 3})
        faster, near, bad = report["measurements"]
        self.assertEqual(faster["verdict"], "improvement")
        self.assertGreater(faster["fps_change_pct_from_good"], 0)
        self.assertEqual(near["verdict"], "within_threshold")
        self.assertGreater(near["fps_change_pct_from_good"], -5)
        self.assertEqual((bad["verdict"], bad["fps_change_pct_from_good"]), ("regression", -5))
        json.dumps(report, allow_nan=False)

    def test_report_documents_assumption_and_orders_measured_commits(self):
        good, first_bad, previous_good, bad = "good", "bad-2", "bad-1", "bad-3"
        commits = ["bad-1", "bad-2", "bad-3"]
        values = {commit: {"median_fps": fps, "identity": IDENTITY}
                  for commit, fps in ((good, 60.0), (previous_good, 59.0),
                                      (first_bad, 54.0), (bad, 53.0))}
        report = performance_bisect.make_report(
            good, bad, commits, first_bad, previous_good, values,
            {"regression_pct": 5.0, "max_spread_pct": 3.0})
        self.assertEqual(report["method"], "binary search over first-parent commits")
        self.assertIn("monotonic", report["assumption"])
        self.assertEqual([row["commit"] for row in report["measurements"]], commits)
        self.assertEqual(report["first_bad"]["median_fps"], 54.0)


    def test_measured_commits_carry_signed_change_and_verdict_against_good(self):
        values = {commit: {"median_fps": fps, "identity": IDENTITY}
                  for commit, fps in (("good", 100.0), ("slow", 90.0), ("fast", 105.0), ("flat", 100.0))}
        report = performance_bisect.make_report(
            "good", "flat", ["slow", "unmeasured", "fast", "flat"], "slow", "fast", values,
            {"regression_pct": 10.0, "max_spread_pct": 3.0})
        rows = {row["commit"]: row for row in report["measurements"]}
        self.assertEqual(set(rows), {"slow", "fast", "flat"})
        self.assertEqual((rows["slow"]["fps_change_pct_from_good"], rows["slow"]["verdict"]), (-10.0, "regression"))
        self.assertEqual((rows["fast"]["fps_change_pct_from_good"], rows["fast"]["verdict"]), (5.0, "improvement"))
        self.assertEqual((rows["flat"]["fps_change_pct_from_good"], rows["flat"]["verdict"]), (0.0, "unchanged"))
        self.assertEqual(rows["slow"]["median_fps"], 90.0)
        mild = performance_bisect.make_report(
            "good", "flat", ["slow"], "slow", "good", values, {"regression_pct": 15.0, "max_spread_pct": 3.0})
        self.assertEqual(mild["measurements"][0]["verdict"], "within_threshold")


class EndToEndBisectTests(GitHistoryCase):
    def test_bisects_with_real_measurement_directories_and_build_commands(self):
        root = Path(self.directory.name)
        tools = root / "tools"
        tools.mkdir()
        (tools / "title_run.py").write_text("""import json, pathlib, sys
args = sys.argv[1:]
out = pathlib.Path(args[args.index('--out') + 1])
build = pathlib.Path(args[args.index('--build') + 1])
commit = (build / 'commit').read_text(encoding='utf-8')
state = (build.parent / 'state').read_text(encoding='utf-8')
fps = 54.0 if state in ('step-5', 'step-6', 'step-7') else 60.0
target = out / 'run' / 'summary.json'
target.parent.mkdir(parents=True)
target.write_text(json.dumps({'build': {'commit': commit, 'dirty': False}, 'machine': {'os': 'Linux', 'gpu': 'GPU', 'driver': 'Driver', 'cpu': 'CPU'}, 'titles': {'PPSA00000': {'name': 'Example', 'version': '01.00', 'runs': [{'outcome': 'rendering', 'fps': fps, 'native': {'summary': [{'commit': commit, 'dirty': False}]}}]}}}), encoding='utf-8')
""", encoding="utf-8")
        recipe = {"title_id": "PPSA00000", "games": [], "titles": str(root / "titles.json"),
                  "seconds": 20, "content": None, "build_dir": "build", "repetitions": 3,
                  "regression_pct": 5.0, "max_spread_pct": 3.0,
                  "build_commands": [[sys.executable, "-c",
                      "from pathlib import Path; import sys; "
                      "build = Path(sys.argv[1]); build.mkdir(); "
                      "(build / 'commit').write_text(sys.argv[3], encoding='utf-8'); "
                      "(Path(sys.argv[2]) / 'built').write_text(sys.argv[3], encoding='utf-8')",
                      "{build_dir}", "{result_dir}", "{commit}"]]}
        output = root / "report.json"
        original_worktrees = performance_bisect.git(self.repo, "worktree", "list", "--porcelain")
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(root)
        with patch.object(performance_bisect, "TOOLS_DIR", tools):
            report = performance_bisect.bisect(self.repo, self.good, self.commits[-1], recipe, output, Path("."))
        self.assertEqual(report["first_bad"]["commit"], self.commits[4])
        self.assertEqual(report["previous_good"]["commit"], self.commits[3])
        self.assertEqual(report["tested_commits"], 5)
        self.assertEqual(json.loads(output.read_text(encoding="utf-8")), report)
        for endpoint in ("good", "bad", "first_bad", "previous_good"):
            self.assertEqual(len(report[endpoint]["samples"]), recipe["repetitions"])
        self.assertEqual(performance_bisect.git(self.repo, "worktree", "list", "--porcelain"), original_worktrees)
        self.assertEqual(list(root.glob("anyps5-performance-bisect-*")), [])

    def test_bisects_to_first_commit_over_threshold_and_removes_worktree(self):
        values = {commit: 60.0 for commit in [self.good, *self.commits]}
        values.update({commit: 54.0 for commit in self.commits[4:]})

        def fake_measure(repo, worktree, results, recipe, commit):
            return {"median_fps": values[commit], "spread_pct": 0.0,
                    "samples": [{"fps": values[commit], "identity": IDENTITY}], "identity": IDENTITY}

        recipe = {"regression_pct": 5.0, "max_spread_pct": 3.0}
        with patch.object(performance_bisect, "measure_commit", side_effect=fake_measure):
            report = performance_bisect.bisect(self.repo, self.good, self.commits[-1], recipe, None)
        self.assertEqual(report["first_bad"]["commit"], self.commits[4])
        self.assertEqual(report["previous_good"]["commit"], self.commits[3])
        self.assertEqual(report["tested_commits"], 5)
        measured_commits = [entry["commit"] for entry in report["measurements"]]
        self.assertEqual(measured_commits, [commit for commit in self.commits if commit in measured_commits])
        self.assertEqual(len(measured_commits), report["tested_commits"] - 1)
        self.assertEqual(performance_bisect.git(self.repo, "worktree", "list").count("source"), 0)

    def test_rejects_bad_endpoint_without_creating_worktree(self):
        recipe = {"regression_pct": 5.0, "max_spread_pct": 3.0}
        with patch.object(performance_bisect, "measure_commit", side_effect=[
                {"median_fps": 60.0, "identity": IDENTITY}, {"median_fps": 59.0, "identity": IDENTITY}]), \
                self.assertRaisesRegex(ValueError, "bad endpoint"):
            performance_bisect.bisect(self.repo, self.good, self.commits[-1], recipe, None)



class CliParserTests(unittest.TestCase):
    def test_help_explains_recipe_safety_and_bisect_assumptions(self):
        help_text = performance_bisect.build_parser().format_help()
        self.assertIn("--good", help_text)
        self.assertIn("without a shell", help_text)
        self.assertIn("monotonic regression", help_text)
        self.assertIn("max_spread_pct", help_text)


class CliExecutionTests(unittest.TestCase):
    def test_main_reports_the_first_bad_and_good_commit(self):
        report = {"first_bad": {"commit": "bad", "median_fps": 54.0},
                  "previous_good": {"commit": "good", "median_fps": 60.0}}
        with patch.object(performance_bisect, "load_recipe", return_value={}), \
                patch.object(performance_bisect, "bisect", return_value=report) as bisect, \
                patch("sys.stdout", new_callable=__import__("io").StringIO) as stdout:
            result = performance_bisect.main(["--good", "good", "--bad", "bad", "--recipe", "recipe.json"])
        self.assertEqual(result, 0)
        self.assertIn("first measured regression: bad (54.00 FPS)", stdout.getvalue())
        bisect.assert_called_once()

    def test_main_reports_a_non_ascii_output_path_as_utf8(self):
        from io import BytesIO, TextIOWrapper
        report = {"first_bad": {"commit": "bad", "median_fps": 54.0},
                  "previous_good": {"commit": "good", "median_fps": 60.0}}
        output = Path(tempfile.gettempdir()) / "界" / "report.json"
        stdout = TextIOWrapper(BytesIO(), encoding="cp1252")
        with patch.object(performance_bisect, "load_recipe", return_value={}), \
                patch.object(performance_bisect, "bisect", return_value=report), patch("sys.stdout", stdout):
            result = performance_bisect.main(["--good", "good", "--bad", "bad", "--recipe", "recipe.json", "--output", str(output)])
            stdout.flush()
        self.assertEqual(result, 0)
        self.assertIn(f"report written to {output}", stdout.buffer.getvalue().decode("utf-8"))

    def test_main_rejects_a_missing_temporary_directory(self):
        from contextlib import redirect_stderr
        from io import StringIO
        stderr = StringIO()
        with redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
            performance_bisect.main(["--good", "good", "--bad", "bad", "--recipe", "recipe.json",
                                     "--temp-dir", "/path/that/does/not/exist"])
        self.assertEqual(error.exception.code, 2)
        self.assertIn("--temp-dir must name an existing directory", stderr.getvalue())


class CleanBuildTests(unittest.TestCase):
    def test_removes_stale_build_outputs_before_configuring_a_revision(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repo = root / "repo"
            repo.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.name", "Test"], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.email", "test@example.invalid"], check=True)
            (repo / "source.cpp").write_text("source", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "source.cpp"], check=True)
            subprocess.run(["git", "-C", str(repo), "commit", "-qm", "test: source"], check=True)
            stale = repo / "build" / "stale.txt"
            stale.parent.mkdir()
            stale.write_text("previous commit", encoding="utf-8")
            command = [sys.executable, "-c", "from pathlib import Path; p=Path(r'{build_dir}'); assert not (p/'stale.txt').exists(); p.mkdir()"]
            result = performance_bisect.run_build_commands(
                repo, {"build_dir": "build", "build_commands": [command]}, GOOD, root / "results")
            self.assertEqual(result, repo / "build")
            self.assertFalse(stale.exists())
            self.assertTrue(result.is_dir())


class BuildPathSafetyTests(unittest.TestCase):
    def make_repo(self, root):
        repo = root / "repo"
        repo.mkdir()
        subprocess.run(["git", "init", "-q", str(repo)], check=True)
        subprocess.run(["git", "-C", str(repo), "config", "user.name", "Test"], check=True)
        subprocess.run(["git", "-C", str(repo), "config", "user.email", "test@example.invalid"], check=True)
        return repo

    def test_refuses_to_clear_a_build_directory_with_tracked_source(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = self.make_repo(Path(directory))
            tracked = repo / "build" / "source.cpp"
            tracked.parent.mkdir()
            tracked.write_text("tracked source", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "build/source.cpp"], check=True)
            subprocess.run(["git", "-C", str(repo), "commit", "-qm", "test: tracked build source"], check=True)
            with self.assertRaisesRegex(ValueError, "contains tracked source"):
                performance_bisect.reset_build_dir(repo, repo / "build")
            self.assertEqual(tracked.read_text(encoding="utf-8"), "tracked source")

    def test_build_directory_with_brackets_is_checked_literally(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = self.make_repo(Path(directory))
            tracked = repo / "buildd"
            tracked.write_text("tracked source", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "buildd"], check=True)
            build = repo / "build[d]"
            build.mkdir()
            (build / "stale").touch()
            performance_bisect.reset_build_dir(repo, build)
            self.assertFalse(build.exists())
            self.assertEqual(tracked.read_text(encoding="utf-8"), "tracked source")

    def test_refuses_tracked_sources_through_a_parent_directory_alias(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = self.make_repo(Path(directory))
            real_parent = repo / "project"
            tracked = real_parent / "build" / "source.cpp"
            tracked.parent.mkdir(parents=True)
            tracked.write_text("tracked source", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "project/build/source.cpp"], check=True)
            alias = repo / "alias"
            if os.name == "nt":
                result = subprocess.run(
                    ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
                     "New-Item -ItemType Junction -Path $env:ANYPS5_TEST_LINK -Value $env:ANYPS5_TEST_TARGET"],
                    env={**os.environ, "ANYPS5_TEST_LINK": str(alias), "ANYPS5_TEST_TARGET": str(real_parent)},
                    capture_output=True, timeout=10)
                if result.returncode:
                    self.skipTest("junction creation is unavailable")
            else:
                alias.symlink_to(real_parent, target_is_directory=True)
            try:
                with patch.object(performance_bisect.shutil, "rmtree") as remove, \
                        self.assertRaisesRegex(ValueError, "contains tracked source"):
                    performance_bisect.reset_build_dir(repo, alias / "build")
                remove.assert_not_called()
                self.assertEqual(tracked.read_text(encoding="utf-8"), "tracked source")
            finally:
                if os.name == "nt":
                    alias.rmdir()


class BuildSymlinkSafetyTests(unittest.TestCase):
    def test_refuses_to_follow_a_build_directory_symlink_outside_the_worktree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repo = root / "repo"
            repo.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            external = root / "external"
            external.mkdir()
            marker = external / "keep.txt"
            marker.write_text("outside data", encoding="utf-8")
            try:
                (repo / "build").symlink_to(external, target_is_directory=True)
            except (OSError, NotImplementedError) as error:
                self.skipTest(f"symlinks unavailable: {error}")
            with self.assertRaisesRegex(ValueError, "resolves outside the worktree"):
                performance_bisect.reset_build_dir(repo, repo / "build")
            self.assertEqual(marker.read_text(encoding="utf-8"), "outside data")
            self.assertTrue((repo / "build").is_symlink())


class CliEntrypointTests(unittest.TestCase):
    def test_script_help_runs_without_a_recipe_or_title_data(self):
        result = subprocess.run([sys.executable, str(Path(performance_bisect.__file__)), "--help"],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("known-good commit", result.stdout)
        self.assertIn("known-bad commit", result.stdout)


class FirstParentMergeTests(GitHistoryCase):
    def test_excludes_side_branch_commits_and_keeps_the_merge_commit(self):
        default_branch = performance_bisect.git(self.repo, "symbolic-ref", "--short", "HEAD")
        performance_bisect.git(self.repo, "switch", "-c", "bisect-side")
        (self.repo / "side.txt").write_text("side-only change", encoding="utf-8")
        subprocess.run(["git", "-C", str(self.repo), "add", "side.txt"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "commit", "-qm", "test: side branch"], check=True)
        side_commit = performance_bisect.git(self.repo, "rev-parse", "HEAD")
        performance_bisect.git(self.repo, "switch", default_branch)
        (self.repo / "main.txt").write_text("first-parent change", encoding="utf-8")
        subprocess.run(["git", "-C", str(self.repo), "add", "main.txt"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "commit", "-qm", "test: first parent"], check=True)
        first_parent_change = performance_bisect.git(self.repo, "rev-parse", "HEAD")
        subprocess.run(["git", "-C", str(self.repo), "merge", "--no-ff", "bisect-side",
                        "-m", "merge: side branch"], check=True, capture_output=True)
        merge_commit = performance_bisect.git(self.repo, "rev-parse", "HEAD")

        good, bad, commits = performance_bisect.first_parent_commits(self.repo, self.good, merge_commit)

        self.assertEqual(good, self.good)
        self.assertEqual(bad, merge_commit)
        self.assertIn(first_parent_change, commits)
        self.assertIn(merge_commit, commits)
        self.assertNotIn(side_commit, commits)
        self.assertEqual(len(commits), len(set(commits)))


class BisectCleanupTests(GitHistoryCase):
    def test_removes_temporary_worktree_when_a_measurement_fails(self):
        valid = {"median_fps": 60.0, "identity": IDENTITY}
        bad = {"median_fps": 54.0, "identity": IDENTITY}
        recipe = {"regression_pct": 5.0, "max_spread_pct": 3.0}
        with patch.object(performance_bisect, "measure_commit", side_effect=[valid, bad, RuntimeError("build failed")]), \
                self.assertRaisesRegex(RuntimeError, "build failed"):
            performance_bisect.bisect(self.repo, self.good, self.commits[-1], recipe, None)
        worktrees = performance_bisect.git(self.repo, "worktree", "list")
        self.assertEqual(worktrees.count("source"), 0)


class AtomicReportRaceTests(unittest.TestCase):
    @unittest.skipUnless(os.name == "nt", "rename refuses an existing destination on Windows")
    def test_windows_fallback_preserves_report_created_before_rename(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            rename, replace = os.rename, os.replace

            def create_racing_report(publish, source, destination):
                Path(destination).write_text('{"result": "other run"}', encoding="utf-8")
                return publish(source, destination)

            with patch.object(os, "link", side_effect=OSError(errno.ENOTSUP, "unsupported")), \
                    patch.object(os, "rename", side_effect=lambda *args: create_racing_report(rename, *args)), \
                    patch.object(os, "replace", side_effect=lambda *args: create_racing_report(replace, *args)), \
                    self.assertRaises(FileExistsError):
                performance_bisect.write_report(path, {"result": "bisect report"})
            self.assertEqual(json.loads(path.read_text(encoding="utf-8")), {"result": "other run"})
            self.assertEqual(list(Path(directory).iterdir()), [path])

    def test_does_not_overwrite_a_report_created_during_write(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            link = performance_bisect.os.link

            def create_racing_report(source, destination):
                Path(destination).write_text("owner report", encoding="utf-8")
                return link(source, destination)

            with patch.object(performance_bisect.os, "link", side_effect=create_racing_report), \
                    self.assertRaises(FileExistsError):
                performance_bisect.write_report(path, {"result": "bisect report"})
            self.assertEqual(path.read_text(encoding="utf-8"), "owner report")
            self.assertEqual(list(Path(directory).iterdir()), [path])


class FirstParentEndpointTests(GitHistoryCase):
    def test_rejects_good_endpoint_reachable_only_through_a_merge_parent(self):
        default_branch = performance_bisect.git(self.repo, "symbolic-ref", "--short", "HEAD")
        performance_bisect.git(self.repo, "switch", "-c", "endpoint-side")
        (self.repo / "side-endpoint.txt").write_text("side", encoding="utf-8")
        subprocess.run(["git", "-C", str(self.repo), "add", "side-endpoint.txt"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "commit", "-qm", "test: side endpoint"], check=True)
        side_good = performance_bisect.git(self.repo, "rev-parse", "HEAD")
        performance_bisect.git(self.repo, "switch", default_branch)
        (self.repo / "first-parent.txt").write_text("main", encoding="utf-8")
        subprocess.run(["git", "-C", str(self.repo), "add", "first-parent.txt"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "commit", "-qm", "test: first parent"], check=True)
        subprocess.run(["git", "-C", str(self.repo), "merge", "--no-ff", "endpoint-side",
                        "-m", "merge: side endpoint"], check=True, capture_output=True)
        bad = performance_bisect.git(self.repo, "rev-parse", "HEAD")
        with self.assertRaisesRegex(ValueError, "first-parent history"):
            performance_bisect.first_parent_commits(self.repo, side_good, bad)


class FocusedInputEdgeTests(unittest.TestCase):
    def recipe_path(self, root, **updates):
        recipe = RecipeTests().make_recipe(root)
        recipe.update(updates)
        path = root / "recipe.json"
        path.write_text(json.dumps(recipe), encoding="utf-8")
        return path

    def test_recipe_root_must_be_an_object(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "recipe.json"
            path.write_text("[]", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "JSON object"):
                performance_bisect.load_recipe(path)

    def write_summary(self, root, summary):
        path = root / "summary.json"
        path.write_text(json.dumps(summary), encoding="utf-8")
        return path

    def sample_fixture(self):
        return {"build": {"commit": GOOD[:12], "dirty": False},
                "machine": {"os": "Linux", "gpu": "GPU", "driver": "Driver", "cpu": "CPU"},
                "titles": {"PPSA00000": {"name": "Example", "version": "01.00",
                                         "runs": [{"outcome": "rendering", "fps": 60.0,
                                             "native": {"summary": [{"commit": GOOD[:12], "dirty": False}]}}]}}}

    def test_sample_rejects_dirty_build_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            summary = self.sample_fixture()
            summary["build"]["dirty"] = True
            path = self.write_summary(Path(directory), summary)
            with self.assertRaisesRegex(ValueError, "requested clean commit"):
                performance_bisect.sample_summary(path, "PPSA00000", GOOD)


    def test_recipe_rejects_empty_build_arguments(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), build_commands=[["cmake", ""]])
            with self.assertRaisesRegex(ValueError, "argument list"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_absolute_build_directories(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), build_dir=str(Path(directory) / "unsafe-build"))
            with self.assertRaisesRegex(ValueError, "relative path"):
                performance_bisect.load_recipe(path)


    @unittest.skipUnless(sys.platform == "win32", "drive-relative paths exist only on Windows")
    def test_recipe_rejects_drive_relative_build_directories(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), build_dir="D:unsafe-build")
            with self.assertRaisesRegex(ValueError, "relative path"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_worktree_root_build_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), build_dir=".")
            with self.assertRaisesRegex(ValueError, "non-root"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_missing_game_directories(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), games=["missing-game"])
            with self.assertRaisesRegex(ValueError, "not an existing directory"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_boolean_duration(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), seconds=True)
            with self.assertRaisesRegex(ValueError, "integer of at least 20"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_boolean_repetitions(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), repetitions=True)
            with self.assertRaisesRegex(ValueError, "integer of at least 3"):
                performance_bisect.load_recipe(path)


    def test_recipe_requires_regression_threshold_inside_open_interval(self):
        with tempfile.TemporaryDirectory() as directory:
            for index, value in enumerate((0, 100, 10**309)):
                with self.subTest(value=value):
                    case = Path(directory) / str(index)
                    case.mkdir()
                    path = self.recipe_path(case, regression_pct=value)
                    with self.assertRaisesRegex(ValueError, "between 0 and 100"):
                        performance_bisect.load_recipe(path)


    def test_recipe_requires_spread_limit_inside_open_interval(self):
        with tempfile.TemporaryDirectory() as directory:
            for index, value in enumerate((0, 100, 10**309)):
                with self.subTest(value=value):
                    case = Path(directory) / str(index)
                    case.mkdir()
                    path = self.recipe_path(case, max_spread_pct=value)
                    with self.assertRaisesRegex(ValueError, "between 0 and 100"):
                        performance_bisect.load_recipe(path)


    def test_recipe_rejects_missing_content_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.recipe_path(Path(directory), content="missing-content")
            with self.assertRaisesRegex(ValueError, "existing content directory"):
                performance_bisect.load_recipe(path)


    def test_recipe_rejects_malformed_json(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "recipe.json"
            path.write_text("{", encoding="utf-8")
            with self.assertRaises(json.JSONDecodeError):
                performance_bisect.load_recipe(path)


    def test_sample_rejects_multiple_title_runs(self):
        with tempfile.TemporaryDirectory() as directory:
            summary = self.sample_fixture()
            run = summary["titles"]["PPSA00000"]["runs"][0]
            summary["titles"]["PPSA00000"]["runs"] = [run, dict(run)]
            path = self.write_summary(Path(directory), summary)
            with self.assertRaisesRegex(ValueError, "exactly one"):
                performance_bisect.sample_summary(path, "PPSA00000", GOOD)


    def test_bisect_distinguishes_missed_pad_timeline(self):
        with tempfile.TemporaryDirectory() as directory:
            summary = self.sample_fixture()
            run = summary["titles"]["PPSA00000"]["runs"][0]
            path = self.write_summary(Path(directory), summary)
            absent = performance_bisect.sample_summary(path, "PPSA00000", GOOD)
            samples = []
            for queued in (8, 8.2, 0, None):
                run["pad_queued_s"] = queued
                self.write_summary(Path(directory), summary)
                samples.append(performance_bisect.sample_summary(path, "PPSA00000", GOOD))
            missed = samples.pop()
            baseline = performance_bisect.summarize(samples, 3)
            self.assertEqual(baseline["identity"]["pad_timeline"], "queued")
            self.assertEqual(missed["identity"]["pad_timeline"], "missed")
            self.assertEqual(absent["identity"]["pad_timeline"], "none")
            invalid = dict(missed, identity=dict(missed["identity"], pad_timeline="unknown"))
            self.assertFalse(performance_bisect.valid_checkpoint_sample(invalid, GOOD, "PPSA00000"))
            for pair in ((samples[0], missed), (absent, missed), (absent, samples[0])):
                with self.subTest(pair=pair), self.assertRaisesRegex(ValueError, "identity changed"):
                    performance_bisect.summarize(pair, 3)
            endpoint = performance_bisect.summarize([dict(missed, commit="2" * 40, fps=50)] * 3, 3)
            with self.assertRaisesRegex(ValueError, "identity changed"):
                performance_bisect.validate_regression_endpoints(baseline, endpoint, 5)
            for invalid in (True, -1, "8", math.inf, math.nan):
                run["pad_queued_s"] = invalid
                self.write_summary(Path(directory), summary)
                with self.subTest(invalid=invalid), self.assertRaisesRegex(ValueError, "pad_queued_s"):
                    performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_requires_gpu_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            summary = self.sample_fixture()
            del summary["machine"]["gpu"]
            path = self.write_summary(Path(directory), summary)
            with self.assertRaisesRegex(ValueError, "missing machine"):
                performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_requires_cpu_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for value in (None, "", " \t"):
                with self.subTest(value=value):
                    summary = self.sample_fixture()
                    if value is None:
                        del summary["machine"]["cpu"]
                    else:
                        summary["machine"]["cpu"] = value
                    path = self.write_summary(root, summary)
                    with self.assertRaisesRegex(ValueError, "identity.*cpu"):
                        performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_requires_text_for_machine_and_title_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for field in ("os", "gpu", "driver", "cpu", "title"):
                for value in (True, 1, ["Example"], " \t"):
                    with self.subTest(field=field, value=value):
                        summary = self.sample_fixture()
                        if field == "title":
                            summary["titles"]["PPSA00000"]["name"] = value
                        else:
                            summary["machine"][field] = value
                        path = self.write_summary(root, summary)
                        with self.assertRaisesRegex(ValueError, f"identity.*{field}"):
                            performance_bisect.sample_summary(path, "PPSA00000", GOOD)

    def test_sample_rejects_missing_catalog_content_and_keeps_older_fixtures(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            summary = self.sample_fixture()
            title = summary["titles"]["PPSA00000"]
            self.assertEqual(performance_bisect.sample_summary(self.write_summary(root, summary), "PPSA00000", GOOD)["fps"], 60.0)
            title["missing_content"] = []
            performance_bisect.sample_summary(self.write_summary(root, summary), "PPSA00000", GOOD)
            title["missing_content"] = ["pak/pak0.pak", "data/level.bin"]
            with self.assertRaisesRegex(ValueError, "did not load its catalog content: pak/pak0.pak, data/level.bin"):
                performance_bisect.sample_summary(self.write_summary(root, summary), "PPSA00000", GOOD)
            for malformed in ("pak0.pak", None, [""], [3], [" \t"], [["pak0.pak"]]):
                with self.subTest(missing=malformed), self.assertRaisesRegex(ValueError, "missing_content must be a list"):
                    title["missing_content"] = malformed
                    performance_bisect.sample_summary(self.write_summary(root, summary), "PPSA00000", GOOD)

    def test_sample_requires_content_version(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            summary = self.sample_fixture()
            title = summary["titles"]["PPSA00000"]
            path = self.write_summary(root, summary)
            sample = performance_bisect.sample_summary(path, "PPSA00000", GOOD)
            self.assertEqual(sample["identity"]["content_version"], "01.00")

            del title["version"]
            for fields in ({}, {"version": ""}, {"version": " \t"}, {"version": None}, {"version": 1}):
                with self.subTest(fields=fields):
                    summary["titles"]["PPSA00000"] = dict(title, **fields)
                    path = self.write_summary(root, summary)
                    with self.assertRaisesRegex(ValueError, "missing a valid content version"):
                        performance_bisect.sample_summary(path, "PPSA00000", GOOD)


    def test_summary_uses_middle_pair_for_even_sample_count(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (60.0, 62.0)]
        result = performance_bisect.summarize(samples, 5)
        self.assertEqual(result["median_fps"], 61.0)


    def test_summary_accepts_spread_equal_to_limit(self):
        samples = [{"fps": value, "identity": IDENTITY} for value in (59.0, 61.0)]
        spread = (61.0 - 59.0) / 60.0 * 100
        result = performance_bisect.summarize(samples, spread)
        self.assertEqual(result["spread_pct"], spread)
        with self.assertRaisesRegex(ValueError, "exceeds"):
            performance_bisect.summarize(samples, math.nextafter(spread, 0.0))


    def test_summary_rejects_content_version_drift(self):
        samples = [{"fps": 60.0, "identity": IDENTITY},
                   {"fps": 60.0, "identity": dict(IDENTITY, content_version="02.00")}]
        with self.assertRaisesRegex(ValueError, "identity changed"):
            performance_bisect.summarize(samples, 5)


    def test_first_parent_range_rejects_unrelated_bad_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory) / "repo"
            repo.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.name", "Test"], check=True)
            subprocess.run(["git", "-C", str(repo), "config", "user.email", "test@example.invalid"], check=True)
            (repo / "base").write_text("base", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "base"], check=True)
            subprocess.run(["git", "-C", str(repo), "commit", "-qm", "test: base"], check=True)
            good = performance_bisect.git(repo, "rev-parse", "HEAD")
            performance_bisect.git(repo, "switch", "--orphan", "unrelated")
            (repo / "other").write_text("other", encoding="utf-8")
            subprocess.run(["git", "-C", str(repo), "add", "other"], check=True)
            subprocess.run(["git", "-C", str(repo), "commit", "-qm", "test: unrelated"], check=True)
            bad = performance_bisect.git(repo, "rev-parse", "HEAD")
            with self.assertRaisesRegex(ValueError, "ancestor"):
                performance_bisect.first_parent_commits(repo, good, bad)


    def test_build_command_failure_reports_status_and_output(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory) / "repo"
            repo.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            command = [sys.executable, "-c", "print('compiler detail'); raise SystemExit(7)"]
            with self.assertRaisesRegex(RuntimeError, r"failed \(7\).*compiler detail"):
                performance_bisect.run_build_commands(
                    repo, {"build_dir": "build", "build_commands": [command]},
                    GOOD, Path(directory) / "results")


    def test_run_sample_rejects_multiple_summary_files(self):
        from types import SimpleNamespace

        def fake_runner(command, **kwargs):
            output = Path(command[command.index("--out") + 1])
            for name in ("first", "second"):
                summary = output / name / "summary.json"
                summary.parent.mkdir(parents=True)
                summary.write_text("{}", encoding="utf-8")
            return SimpleNamespace(returncode=0, stdout="", stderr="")

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            game = root / "game"
            game.mkdir()
            recipe = {"title_id": "PPSA00000", "games": [str(game)], "content": None,
                      "titles": str(root / "titles.json"), "seconds": 20}
            result = root / "result"
            with patch.object(performance_bisect, "TOOLS_DIR", root),                     patch.object(performance_bisect.subprocess, "run", side_effect=fake_runner),                     self.assertRaisesRegex(RuntimeError, "produced 2 summary files"):
                performance_bisect.run_sample(root, root / "build", result, recipe, GOOD)


    def test_run_sample_reports_title_runner_failure(self):
        from types import SimpleNamespace

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            game = root / "game"
            game.mkdir()
            recipe = {"title_id": "PPSA00000", "games": [str(game)], "content": None,
                      "titles": str(root / "titles.json"), "seconds": 20}
            with patch.object(performance_bisect.subprocess, "run",
                              return_value=SimpleNamespace(returncode=3, stdout="", stderr="runner failed")), \
                    self.assertRaisesRegex(RuntimeError, "title run failed.*runner failed"):
                performance_bisect.run_sample(root, root / "build", root / "result", recipe, GOOD)


    def test_report_rejects_non_finite_values_without_leaving_temp_files(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            with self.assertRaises(ValueError):
                performance_bisect.write_report(path, {"fps": math.nan})
            self.assertFalse(path.exists())
            self.assertEqual(list(Path(directory).iterdir()), [])


    def test_bisect_refuses_existing_output_before_history_or_worktree_access(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "report.json"
            output.write_text("owned", encoding="utf-8")
            with patch.object(performance_bisect, "first_parent_commits") as history:
                with self.assertRaisesRegex(ValueError, "report already exists"):
                    performance_bisect.bisect(directory, "good", "bad", {}, output)
            history.assert_not_called()
            self.assertEqual(output.read_text(encoding="utf-8"), "owned")



class GitFailureAndExitTests(unittest.TestCase):
    def test_git_failure_raises_with_stderr_or_command_fallback(self):
        with tempfile.TemporaryDirectory() as directory, patch.dict("os.environ", {"LC_ALL": "C", "GIT_CEILING_DIRECTORIES": str(Path(directory).parent)}):
            with self.assertRaisesRegex(RuntimeError, "not a git repository"):
                performance_bisect.git(directory, "status")
            failed = subprocess.CompletedProcess([], 1, stdout="", stderr="")
            with patch.object(performance_bisect.subprocess, "run", return_value=failed):
                with self.assertRaisesRegex(RuntimeError, "git log -1 failed"):
                    performance_bisect.git(directory, "log", "-1")

    def test_regression_is_inclusive_at_the_exact_threshold(self):
        self.assertTrue(performance_bisect.is_regression(54, 60, 10))
        self.assertFalse(performance_bisect.is_regression(54.01, 60, 10))

    def test_main_exits_with_status_2_for_a_missing_recipe_file(self):
        from contextlib import redirect_stderr
        from io import StringIO
        with tempfile.TemporaryDirectory() as directory:
            stderr = StringIO()
            with redirect_stderr(stderr), self.assertRaises(SystemExit) as error:
                performance_bisect.main(["--good", "good", "--bad", "bad",
                                         "--recipe", str(Path(directory) / "missing.json")])
        self.assertEqual(error.exception.code, 2)
        self.assertTrue(stderr.getvalue().strip())


class UniqueRecipeFieldsTests(unittest.TestCase):
    def test_pairs_become_a_dict_in_order(self):
        fields = performance_bisect.unique_recipe_fields([("b", 1), ("a", [2])])
        self.assertEqual(list(fields.items()), [("b", 1), ("a", [2])])

    def test_duplicate_field_is_refused(self):
        with self.assertRaisesRegex(ValueError, "recipe has a duplicate field: a"):
            performance_bisect.unique_recipe_fields([("a", 1), ("b", 2), ("a", 3)])

    def test_works_as_a_json_object_hook(self):
        self.assertEqual(json.loads('{"a": 1}', object_pairs_hook=performance_bisect.unique_recipe_fields), {"a": 1})
        with self.assertRaises(ValueError):
            json.loads('{"a": 1, "a": 2}', object_pairs_hook=performance_bisect.unique_recipe_fields)

class RecipeFieldTests(unittest.TestCase):
    def test_unique_recipe_fields_keeps_distinct_names(self):
        self.assertEqual(performance_bisect.unique_recipe_fields([('a', 1), ('b', 2)]), {'a': 1, 'b': 2})

    def test_unique_recipe_fields_refuses_a_duplicate_name(self):
        with self.assertRaisesRegex(ValueError, 'has a duplicate field'):
            performance_bisect.unique_recipe_fields([('a', 1), ('a', 2)])


class CheckpointTests(GitHistoryCase):
    def setUp(self):
        super().setUp()
        self.root = Path(self.directory.name)
        self.checkpoint = self.root / "bisect-checkpoint.json"
        self.output = self.root / "bisect-report.json"
        titles = self.root / "titles.json"
        titles.write_text("{}", encoding="utf-8")
        self.recipe = {"title_id": "PPSA00000", "repetitions": 3, "regression_pct": 5.0,
                       "max_spread_pct": 3.0, "titles": str(titles)}
        self.samples = []
        self.identity = IDENTITY
        self.good_fps = 60.0
        self.interrupted = self.commits[4]
        self.interrupt = True
        build = patch.object(performance_bisect, "run_build_commands", return_value=self.root / "build")
        run = patch.object(performance_bisect, "run_sample", side_effect=self.sample)
        self.addCleanup(build.stop)
        self.addCleanup(run.stop)
        build.start()
        run.start()

    def sample(self, worktree, build, result, recipe, commit):
        self.samples.append(commit)
        if self.interrupt and commit == self.interrupted and result.name == "sample-2":
            raise KeyboardInterrupt
        rate = 54.0 if commit in self.commits[4:] else self.good_fps
        return {"commit": commit, "fps": rate, "identity": self.identity, "outcome": "rendering"}

    def run_bisect(self, *, recipe=None, bad=None, resume=False):
        return performance_bisect.bisect(self.repo, self.good, bad or self.commits[-1], recipe or self.recipe,
                                         self.output, checkpoint=self.checkpoint, resume=resume)

    def test_resume_preserves_completed_measurements_and_final_bracket(self):
        with self.assertRaises(KeyboardInterrupt):
            self.run_bisect()
        self.assertFalse(self.output.exists())
        self.assertEqual(self.samples.count(self.interrupted), 2)
        saved = json.loads(self.checkpoint.read_text(encoding="utf-8"))
        self.assertEqual(set(saved["measurements"]), {self.good, self.commits[-1], self.commits[2]})
        self.assertNotIn(self.interrupted, saved["measurements"])

        self.samples.clear()
        self.interrupt = False
        resumed = self.run_bisect(resume=True)
        self.assertEqual(self.samples.count(self.good), 1)
        self.assertEqual(self.samples.count(self.interrupted), 3)
        self.assertEqual(self.samples.count(self.commits[-1]), 0)
        self.assertEqual(self.samples.count(self.commits[2]), 0)
        fresh = performance_bisect.bisect(self.repo, self.good, self.commits[-1], self.recipe, None)
        self.assertEqual(resumed, fresh)
        self.assertEqual(json.loads(self.output.read_text(encoding="utf-8")), fresh)
        self.assertEqual(resumed["first_bad"]["commit"], self.interrupted)
        self.assertEqual(resumed["previous_good"]["commit"], self.commits[3])

    def test_resume_writes_report_elsewhere_after_output_failure(self):
        self.interrupt = False
        local_report = self.output
        unavailable = self.root / "unavailable"
        unavailable.write_bytes(b"existing file")
        self.output = unavailable / "report.json"
        with self.assertRaises(OSError):
            self.run_bisect()

        checkpoint = json.loads(self.checkpoint.read_text(encoding="utf-8"))
        self.assertEqual(set(checkpoint["measurements"]), set(self.samples))
        self.assertGreater(len(checkpoint["measurements"]), 2)
        self.assertEqual(unavailable.read_bytes(), b"existing file")

        self.output = local_report
        self.samples.clear()
        report = self.run_bisect(resume=True)
        self.assertEqual(self.samples, [self.good])
        self.assertEqual(report["first_bad"]["commit"], self.interrupted)
        self.assertEqual(report["previous_good"]["commit"], self.commits[3])
        self.assertEqual(json.loads(local_report.read_text(encoding="utf-8")), report)

    def test_resume_rejects_changed_inputs_and_host_identity(self):
        with self.assertRaises(KeyboardInterrupt):
            self.run_bisect()
        saved = self.checkpoint.read_bytes()
        self.samples.clear()
        for change, reason in (({"bad": self.commits[-2]}, "endpoints or first-parent history"),
                               ({"recipe": dict(self.recipe, repetitions=5)}, "recipe or runner")):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, reason):
                self.run_bisect(resume=True, **change)
        self.assertFalse(self.samples)

        titles = Path(self.recipe["titles"])
        titles.write_text('{"titles": []}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "recipe or runner"):
            self.run_bisect(resume=True)
        titles.write_text("{}", encoding="utf-8")
        self.assertFalse(self.samples)

        self.identity = dict(IDENTITY, driver="New driver")
        with self.assertRaisesRegex(ValueError, "identity changed"):
            self.run_bisect(resume=True)
        self.assertEqual(self.samples, [self.good])
        self.assertEqual(self.checkpoint.read_bytes(), saved)
        self.assertFalse(self.output.exists())

        self.samples.clear()
        self.identity = IDENTITY
        self.good_fps = 50.0
        with self.assertRaisesRegex(ValueError, "cannot resume checkpoint: measurement spread"):
            self.run_bisect(resume=True)
        self.assertEqual(self.samples, [self.good])
        self.assertEqual(self.checkpoint.read_bytes(), saved)
        self.assertFalse(self.output.exists())

    def test_resume_rejects_changed_pad_queue_status(self):
        self.identity = dict(IDENTITY, pad_timeline="queued")
        with self.assertRaises(KeyboardInterrupt):
            self.run_bisect()
        saved = self.checkpoint.read_bytes()
        self.samples.clear()
        self.identity = dict(IDENTITY, pad_timeline="missed")
        with self.assertRaisesRegex(ValueError, "cannot resume checkpoint: .*identity changed"):
            self.run_bisect(resume=True)
        self.assertEqual(self.samples, [self.good])
        self.assertEqual(self.checkpoint.read_bytes(), saved)
        self.assertFalse(self.output.exists())

    def test_resume_refuses_incomplete_or_unknown_checkpoint_measurements(self):
        with self.assertRaises(KeyboardInterrupt):
            self.run_bisect()
        saved = json.loads(self.checkpoint.read_text(encoding="utf-8"))
        self.samples.clear()
        measurements = saved["measurements"]
        cases = (
            dict(measurements, **{self.interrupted: measurements[self.good][:1]}),
            dict(measurements, **{GOOD: measurements[self.good]}),
        )
        for rows in cases:
            self.checkpoint.write_text(json.dumps(dict(saved, measurements=rows)), encoding="utf-8")
            with self.subTest(rows=rows.keys()), self.assertRaisesRegex(ValueError, "checkpoint.*measurement"):
                self.run_bisect(resume=True)
        self.assertFalse(self.samples)

    def test_checkpoint_requires_explicit_resume_to_reuse_a_file(self):
        with self.assertRaises(KeyboardInterrupt):
            self.run_bisect()
        saved = self.checkpoint.read_bytes()
        self.samples.clear()
        with self.assertRaisesRegex(ValueError, "checkpoint already exists"):
            self.run_bisect()
        self.assertEqual(self.checkpoint.read_bytes(), saved)
        self.assertFalse(self.samples)


class CheckpointFileTests(unittest.TestCase):
    def test_failed_checkpoint_replacement_preserves_last_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "checkpoint.json"
            old = b'{"version": 1, "measurements": {}}'
            path.write_bytes(old)
            with patch("os.replace", side_effect=OSError(errno.ENOSPC, "no space")), self.assertRaises(OSError):
                performance_bisect.save_checkpoint(path, {"version": 1}, {"new": {"samples": []}})
            self.assertEqual(path.read_bytes(), old)
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_checkpoint_lock_refuses_second_writer_and_releases_on_close(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "checkpoint.json"
            with performance_bisect.checkpoint_lock(path):
                with self.assertRaisesRegex(ValueError, "cannot acquire checkpoint lock"):
                    with performance_bisect.checkpoint_lock(path):
                        self.fail("second writer entered")
            with performance_bisect.checkpoint_lock(path):
                self.assertTrue(path.with_name(path.name + ".lock").exists())


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def performance_bisect_test_shard(shard, shard_count=PERFORMANCE_BISECT_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(PERFORMANCE_BISECT_TEST_SHARDS)
                   for test in iter_test_cases(performance_bisect_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(performance_bisect_test_shard(shard)))) > 0
                            for shard in range(PERFORMANCE_BISECT_TEST_SHARDS)))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_performance_bisect.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = performance_bisect_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
