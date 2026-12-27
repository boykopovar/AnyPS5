import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

TOOL = Path(__file__).resolve().parents[1] / "select_tests.py"
sys.path.insert(0, str(TOOL.parent))

import select_tests

PROJECT = {
    "CMakeLists.txt": "cmake_minimum_required(VERSION 3.20)\nproject(mini C)\nenable_testing()\n"
                      "add_subdirectory(alpha)\nadd_subdirectory(beta)\n"
                      "add_test(NAME script COMMAND ${CMAKE_COMMAND} -E true)\n",
    "alpha/CMakeLists.txt": "add_executable(alpha_tests main.c)\nadd_test(NAME alpha COMMAND alpha_tests)\n"
                            "add_test(NAME alpha_data COMMAND alpha_tests ${CMAKE_SOURCE_DIR}/data/input.txt)\n",
    "alpha/main.c": "#include \"alpha.h\"\nint main(void) { return ALPHA; }\n",
    "alpha/alpha.h": "#define ALPHA 0\n",
    "beta/CMakeLists.txt": "add_executable(beta_tests main.c)\nadd_executable(fixture_prepare_tests setup.c)\n"
                           "add_test(NAME beta COMMAND beta_tests)\nadd_test(NAME beta_setup COMMAND fixture_prepare_tests)\n"
                           "set_tests_properties(beta_setup PROPERTIES FIXTURES_SETUP beta_fixture)\n"
                           "set_tests_properties(beta PROPERTIES FIXTURES_REQUIRED beta_fixture)\n",
    "beta/main.c": "int main(void) { return 0; }\n",
    "beta/setup.c": "int main(void) { return 0; }\n",
    "data/input.txt": "input\n",
}


def child_decoder_rejects(text):
    probe = "import json, sys\ntry:\n    json.loads(sys.stdin.read())\nexcept RecursionError:\n    sys.exit(3)\n"
    return subprocess.run([sys.executable, "-c", probe], input=text, text=True, encoding="utf-8",
                          capture_output=True).returncode == 3


def excessively_nested_json(test):
    depth = sys.getrecursionlimit() + 64
    while True:
        text = "[" * depth + "]" * depth
        if child_decoder_rejects(text):
            return "[" * (depth + 128) + "]" * (depth + 128)
        depth *= 2
        if depth > 10_000_000:
            test.fail("the JSON decoder accepts every probed nesting depth")


class SharedTargetTests(unittest.TestCase):
    def test_explain_indexes_direct_inputs_and_separates_fixture_additions(self):
        graph = {"closures": {"shared": ["include/shared.h"], "unrelated": []}, "tests": {
            "alpha": {"target": "shared", "arguments": [], "registered": [], "sets": ["data"], "requires": [], "depends": []},
            "beta": {"target": "shared", "arguments": [], "registered": [], "sets": [], "requires": [], "depends": []},
            "consumer": {"target": "unrelated", "arguments": [], "registered": [], "sets": [], "requires": ["data"], "depends": []}}}
        details = {}
        picked, full = select_tests.select(graph, ["include/shared.h"], details=details)
        self.assertEqual(full, [])
        self.assertEqual(picked, {"alpha", "beta", "consumer"})
        self.assertEqual(details["direct_tests"], ["alpha", "beta"])
        self.assertEqual(details["transitive_tests"], ["consumer"])
        self.assertEqual(details["by_input"]["include/shared.h"],
                         {"direct": ["alpha", "beta"], "directory_fallback": [], "unmatched": []})

        fallback = {}
        select_tests.select(graph, ["include/new.h"], details=fallback)
        self.assertEqual(fallback["by_input"]["include/new.h"],
                         {"direct": [], "directory_fallback": ["alpha", "beta"], "unmatched": []})

    def test_explain_reports_only_unresolved_dependencies_of_selected_tests(self):
        graph = {"closures": {"selected": [], "helper": [], "unrelated": []}, "tests": {
            "selected": {"target": "selected", "arguments": ["src/selected.c"], "registered": [],
                         "sets": [], "requires": [], "depends": ["helper", "obsolete"]},
            "helper": {"target": "helper", "arguments": [], "registered": [],
                       "sets": [], "requires": [], "depends": []},
            "unrelated": {"target": "unrelated", "arguments": ["src/unrelated.c"], "registered": [],
                          "sets": [], "requires": [], "depends": ["unlisted"]}}}
        details = {}
        picked, full = select_tests.select(graph, ["src/selected.c"], details=details)
        expected = [{"dependency": "obsolete", "required_by": "selected"}]
        self.assertEqual(picked, {"selected", "helper"})
        self.assertEqual(full, [])
        self.assertEqual(details["unresolved_dependencies"], expected)
        with tempfile.TemporaryDirectory() as directory:
            graph_path = Path(directory) / "graph.json"
            changed_path = Path(directory) / "changed.txt"
            graph_path.write_text(json.dumps(graph), encoding="utf-8")
            changed_path.write_text("src/selected.c\n", encoding="utf-8")
            report = json.loads(subprocess.run(
                [sys.executable, str(TOOL), "explain", str(graph_path), str(changed_path)],
                check=True, capture_output=True, text=True, encoding="utf-8").stdout)
        self.assertEqual(report["tests"], ["helper", "selected"])
        self.assertEqual(report["unresolved_dependencies"], expected)

    def test_directory_argument_selects_descendants_without_matching_sibling_prefixes(self):
        graph = {"closures": {"shared": [], "other": ["data/maps/known.txt"]}, "tests": {
            name: {"target": "shared", "arguments": [f"data/{name}"],
                   "registered": [], "sets": [], "requires": [], "depends": []}
            for name in ("map", "maps")}}
        for path in ("data/maps/known.txt", "data/maps/nested/new.txt"):
            with self.subTest(path=path):
                reasons = {}
                self.assertEqual(select_tests.select(graph, [path], reasons), ({"maps"}, []))
                self.assertEqual(reasons, {"maps": ["directory argument: data/maps/"]})
        self.assertEqual(select_tests.select(graph, ["data/maps-old/nested/file.txt"]), (set(), []))

    def test_shared_target_keeps_argument_and_registration_matches_per_test(self):
        graph = {"closures": {"shared": ["src/engine.cpp"]}, "tests": {
            name: {"target": "shared", "arguments": [f"data/{name}.txt"],
                   "registered": [f"{name}/CMakeLists.txt"], "sets": [], "requires": [], "depends": []}
            for name in ("alpha", "beta")}}
        cases = [
            ("src/engine.cpp", {"alpha", "beta"}, "input: src/engine.cpp"),
            ("src/new.cpp", {"alpha", "beta"}, "directory: src/"),
            ("data/alpha.txt", {"alpha"}, "input: data/alpha.txt"),
            ("alpha/CMakeLists.txt", {"alpha"}, "registration: alpha/CMakeLists.txt"),
            ("data/new.txt", {"alpha", "beta"}, "directory: data/"),
        ]
        for path, expected, reason in cases:
            with self.subTest(path=path):
                reasons = {}
                self.assertEqual(select_tests.select(graph, [path]), (expected, []))
                self.assertEqual(select_tests.select(graph, [path], reasons), (expected, []))
                self.assertEqual(set(reasons), expected)
                for entries in reasons.values():
                    self.assertIn(reason, entries)


@unittest.skipUnless(shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")), "needs ninja and a C compiler")
class SelectFixture(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        (Path(cls.directory.name) / "real").mkdir()
        root = Path(cls.directory.name) / "link"
        try:
            root.symlink_to("real", target_is_directory=True)
        except OSError as error:
            if getattr(error, "winerror", None) != 1314:
                raise
            import _winapi
            _winapi.CreateJunction(str(Path(cls.directory.name) / "real"), str(root))
        cls.source, cls.build, cls.graph = root / "source", root / "build", root / "graph.json"
        for name, content in PROJECT.items():
            (cls.source / name).parent.mkdir(parents=True, exist_ok=True)
            (cls.source / name).write_text(content, encoding="utf-8")
        compiler = (shutil.which("gcc") or shutil.which("cc") or "").replace("\\", "/")
        subprocess.run(["cmake", "-S", str(cls.source), "-B", str(cls.build), "-G", "Ninja", f"-DCMAKE_C_COMPILER={compiler}"],
                       check=True, capture_output=True)
        subprocess.run(["cmake", "--build", str(cls.build)], check=True, capture_output=True)
        cls.tool("dump", cls.build, cls.graph)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    @staticmethod
    def tool(*args):
        return subprocess.run([sys.executable, str(TOOL), *map(str, args)], check=True, capture_output=True, text=True).stdout

    def select(self, *changed, graph=None):
        listed = self.build / "changed.txt"
        listed.write_text("".join(f"{c}\n" for c in changed), encoding="utf-8")
        output = self.tool("select", self.build, graph or self.graph, listed)
        tests = self.build / "select.tests"
        if not tests.exists():
            self.assertFalse((self.build / "select.ninja").exists())
            return output, None
        indices = "0,0,0," + ",".join(json.loads(tests.read_text(encoding="utf-8")))
        shown = subprocess.run(["ctest", "--test-dir", str(self.build), "-N", "-I", indices],
                               check=True, capture_output=True, text=True).stdout
        return output, set(re.findall(r"Test +#\d+: (\S+)", shown))

class SelectTests(SelectFixture):
    def test_header_selects_the_tests_of_its_executable(self):
        self.assertEqual(self.select("alpha/alpha.h")[1], {"alpha", "alpha_data", "script"})

    def test_argument_file_selects_only_the_test_that_reads_it(self):
        self.assertEqual(self.select("data/input.txt")[1], {"alpha_data", "script"})

    def test_fixture_setup_runs_with_its_test(self):
        self.assertEqual(self.select("beta/main.c")[1], {"beta", "beta_setup", "script"})
        self.assertEqual(self.select("beta/setup.c")[1], {"beta", "beta_setup", "script"})

    def test_cmake_file_selects_the_tests_it_registers(self):
        self.assertEqual(self.select("beta/CMakeLists.txt")[1], {"beta", "beta_setup", "script"})

    def test_file_outside_every_build_selects_its_directory(self):
        self.assertEqual(self.select("alpha/notes.h")[1], {"alpha", "alpha_data", "script"})
        self.assertEqual(self.select("README.md")[1], {"script"})

    def test_global_files_run_everything(self):
        for changed in ("CMakeLists.txt", "cmake/Toolchain.cmake", ".github/workflows/build.yml", "3rdparty/x/y.c",
                        "tools/select_tests.py"):
            with self.subTest(changed=changed):
                output, selected = self.select("alpha/alpha.h", changed)
                self.assertIsNone(selected)
                self.assertIn(changed, output)


class DuplicateRegistrationTests(SelectFixture):
    def test_same_named_tests_keep_both_indices_inputs_and_targets_in_either_order(self):
        root_cmake = self.source / "CMakeLists.txt"
        alpha_cmake = self.source / "alpha/CMakeLists.txt"
        beta_cmake = self.source / "beta/CMakeLists.txt"
        originals = [path.read_text(encoding="utf-8") for path in (root_cmake, alpha_cmake, beta_cmake)]
        alpha_cmake.write_text(originals[1] +
                               "add_test(NAME shared_smoke COMMAND alpha_tests ${CMAKE_SOURCE_DIR}/alpha/alpha.h)\n"
                               "set_tests_properties(shared_smoke PROPERTIES FIXTURES_SETUP alpha_smoke)\n",
                               encoding="utf-8")
        beta_cmake.write_text(originals[2] +
                              "add_test(NAME shared_smoke COMMAND beta_tests ${CMAKE_SOURCE_DIR}/beta/main.c)\n"
                              "set_tests_properties(shared_smoke PROPERTIES FIXTURES_SETUP beta_smoke)\n",
                              encoding="utf-8")
        configure = ["cmake", "-S", str(self.source), "-B", str(self.build), "-G", "Ninja"]
        try:
            for directories in (("alpha", "beta"), ("beta", "alpha")):
                with self.subTest(directories=directories):
                    ordered = originals[0].replace(
                        "add_subdirectory(alpha)\nadd_subdirectory(beta)",
                        f"add_subdirectory({directories[0]})\nadd_subdirectory({directories[1]})",
                    )
                    root_cmake.write_text(ordered, encoding="utf-8")
                    subprocess.run(configure, check=True, capture_output=True)
                    graph_path = self.build / "duplicate-graph.json"
                    self.tool("dump", self.build, graph_path)
                    graph = json.loads(graph_path.read_text(encoding="utf-8"))
                    shared = graph["tests"]["shared_smoke"]
                    self.assertIsNone(shared["target"])
                    self.assertEqual(set(shared["registered"]), {"alpha/CMakeLists.txt", "beta/CMakeLists.txt"})
                    self.assertEqual(set(shared["arguments"]), {"alpha/alpha.h", "beta/main.c"})
                    self.assertEqual(set(shared["sets"]), {"alpha_smoke", "beta_smoke"})
                    picked, full = select_tests.select(graph, ["alpha/main.c"])
                    self.assertEqual(full, [])
                    run, targets, _ = select_tests.plan(select_tests.Build(self.build), graph, picked)
                    indices = [index for index, name in run.items() if name == "shared_smoke"]
                    self.assertEqual(len(indices), 2)
                    target_names = {Path(target).stem for target in targets}
                    self.assertIn("alpha_tests", target_names)
                    self.assertIn("beta_tests", target_names)
                    self.assertNotIn("fixture_prepare_tests", target_names)
        finally:
            for path, content in zip((root_cmake, alpha_cmake, beta_cmake), originals):
                path.write_text(content, encoding="utf-8")
            subprocess.run(configure, check=True, capture_output=True)

@unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")),
                     "needs CMake, Ninja and a C compiler")
class NestedBuildTests(unittest.TestCase):
    def assert_header_selected(self, directory, source, build):
        graph = directory / "graph.json"
        for name, content in PROJECT.items():
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content, encoding="utf-8")
        compiler = (shutil.which("gcc") or shutil.which("cc")).replace("\\", "/")
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        f"-DCMAKE_C_COMPILER={compiler}"], check=True, capture_output=True)
        subprocess.run(["cmake", "--build", str(build)], check=True, capture_output=True)
        SelectFixture.tool("dump", build, graph)
        (source / "alpha/alpha.h").write_text("#define ALPHA 7\n", encoding="utf-8")
        changed = directory / "changed.txt"
        changed.write_text("alpha/alpha.h\n", encoding="utf-8")

        SelectFixture.tool("select", build, graph, changed)

        tests = json.loads((build / "select.tests").read_text(encoding="utf-8"))
        self.assertEqual(set(tests.values()), {"alpha", "alpha_data", "script"})

    def test_selects_changed_header_when_build_contains_source(self):
        for in_source in (True, False):
            with self.subTest(in_source=in_source), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                build = root / "build"
                source = build if in_source else build / "source"
                self.assert_header_selected(root, source, build)

    def test_selects_changed_header_with_aliased_cmake_roots(self):
        cases = (("real", "alias"), ("alias", "real"), ("real/source", "alias"), ("real", "alias/build"))
        for source_name, build_name in cases:
            with self.subTest(source=source_name, build=build_name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                real, alias = root / "real", root / "alias"
                real.mkdir()
                try:
                    alias.symlink_to(real, target_is_directory=True)
                except OSError as error:
                    if getattr(error, "winerror", None) != 1314:
                        raise
                    import _winapi
                    _winapi.CreateJunction(str(real), str(alias))
                self.assert_header_selected(root, root / source_name, root / build_name)
                if build_name == "alias/build":
                    build = select_tests.Build(root / build_name)
                    self.assertIsNone(build.repo(real / "build" / "CMakeFiles" / "generated.h"))


class DuplicateGraphKeyTests(unittest.TestCase):
    def test_rejects_duplicate_graph_object_keys(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "graph.json"
            for content in ('{"tests":{},"tests":{},"closures":{}}',
                            '{"tests":{},"closures":{},"closures":{}}'):
                with self.subTest(content=content):
                    path.write_text(content, encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, "duplicate"):
                        select_tests.load_graph(path)


class FixtureSelectionTests(unittest.TestCase):
    def test_changed_setup_selects_all_consumers_and_their_other_setups(self):
        def test(target, sets=(), requires=()):
            return {"target": target, "registered": [], "arguments": [], "sets": list(sets),
                    "requires": list(requires), "depends": []}

        tests = {"setup": test("setup", sets=("first",)),
                 "bridge": test("bridge", sets=("second",), requires=("first", "other")),
                 "other_setup": test("other_setup", sets=("other",)),
                 "consumer": test("consumer", requires=("second",)),
                 "sibling": test("sibling", requires=("first",)),
                 "unrelated": test("unrelated", sets=("unrelated",))}
        graph = {"tests": tests, "closures": {name: ["src/" + name + ".c"] for name in tests}}
        reasons = {}
        selected, full = select_tests.select(graph, ["src/setup.c"], reasons)
        self.assertEqual(selected, set(tests) - {"unrelated"})
        self.assertEqual(full, [])
        self.assertIn("fixture consumer of: setup", reasons["bridge"])
        self.assertIn("fixture consumer of: bridge", reasons["consumer"])
        self.assertIn("fixture setup for: bridge", reasons["other_setup"])

    def test_fixture_cycles_terminate_without_selecting_unrelated_tests(self):
        tests = {name: {"target": name, "registered": [], "arguments": [], "depends": [],
                        "sets": [name], "requires": [requires]}
                 for name, requires in (("first", "second"), ("second", "first"), ("other", "other"))}
        graph = {"tests": tests, "closures": {name: ["src/" + name + ".c"] for name in tests}}
        self.assertEqual(select_tests.select(graph, ["src/first.c"]), ({"first", "second"}, []))


class SelectGraphStateTests(SelectFixture):
    def test_changed_list_with_a_byte_order_mark_and_crlf_keeps_its_first_path(self):
        listed = self.build / "changed bom.txt"
        listed.write_bytes(b"\xef\xbb\xbfCMakeLists.txt\r\nalpha/alpha.h\r\n")
        output = self.tool("select", self.build, self.graph, listed)
        self.assertIn("CMakeLists.txt", output)
        self.assertFalse((self.build / "select.tests").exists())

    def test_nul_changed_paths_select_from_the_configured_build(self):
        changed = self.build / "changed-nul.txt"
        changed.write_bytes(b"alpha/alpha.h\0")
        self.tool("select", self.build, self.graph, changed)
        selected = json.loads((self.build / "select.tests").read_text(encoding="utf-8"))
        self.assertEqual(set(selected.values()), {"alpha", "alpha_data", "script"})

    def test_missing_graph_runs_everything(self):
        self.assertIsNone(self.select("alpha/alpha.h", graph=self.build / "missing.json")[1])

    def test_malformed_graph_is_reported_without_stale_selection(self):
        self.select("alpha/alpha.h")
        self.assertTrue((self.build / "select.tests").exists())
        graph = self.build / "invalid.json"
        graph.write_text("{}", encoding="utf-8")
        changed = self.build / "changed invalid.txt"
        changed.write_text("alpha/alpha.h\n", encoding="utf-8")
        result = subprocess.run([sys.executable, "-I", str(TOOL), "select", str(self.build), str(graph), str(changed)],
                                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("invalid test graph", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertFalse((self.build / "select.tests").exists())
        self.assertFalse((self.build / "select.ninja").exists())

    def test_excessively_nested_graph_is_reported_without_stale_selection(self):
        self.select("alpha/alpha.h")
        self.assertTrue((self.build / "select.tests").exists())
        graph = self.build / "nested.json"
        graph.write_text(excessively_nested_json(self), encoding="utf-8")
        changed = self.build / "changed nested.txt"
        changed.write_text("alpha/alpha.h\n", encoding="utf-8")
        result = subprocess.run([sys.executable, "-I", str(TOOL), "select", str(self.build), str(graph), str(changed)],
                                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertNotIn("invalid test graph", result.stderr)
        self.assertFalse((self.build / "select.tests").exists())
        self.assertFalse((self.build / "select.ninja").exists())

    def test_reordered_ctest_registrations_invalidate_the_saved_selection(self):
        _, selected = self.select("alpha/alpha.h")
        self.assertEqual(selected, {"alpha", "alpha_data", "script"})
        registration = self.build / "CTestTestfile.cmake"
        original = registration.read_bytes()
        alpha, beta = b'subdirs("alpha")', b'subdirs("beta")'
        self.assertIn(alpha, original)
        self.assertIn(beta, original)
        reordered = re.sub(rb'subdirs\("(alpha|beta)"\)', lambda match: beta if match[1] == b"alpha" else alpha, original)
        registration.write_bytes(reordered)
        try:
            result = subprocess.run([sys.executable, str(TOOL), "ctest", str(self.build), "-N"],
                                    capture_output=True, text=True)
        finally:
            registration.write_bytes(original)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("Run select again and rebuild the selected targets", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_test_missing_from_the_graph_runs(self):
        graph = json.loads(self.graph.read_text(encoding="utf-8"))
        del graph["tests"]["beta"]
        older = self.build / "older.json"
        older.write_text(json.dumps(graph), encoding="utf-8")
        self.assertEqual(self.select("alpha/alpha.h", graph=older)[1], {"alpha", "alpha_data", "beta", "beta_setup", "script"})

class SelectBuildTests(SelectFixture):
    def test_selected_target_skips_unselected_executables(self):
        subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
        self.select("alpha/main.c")
        subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
        built = {p.stem for p in self.build.rglob("*_tests*") if p.is_file() and os.access(p, os.X_OK)}
        subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)
        self.assertEqual(built, {"alpha_tests"})

    def test_fresh_build_keeps_a_shared_selected_executable(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory) / "fresh"
            compiler = (shutil.which("gcc") or shutil.which("cc") or "").replace("\\", "/")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(build), "-G", "Ninja", f"-DCMAKE_C_COMPILER={compiler}"],
                           check=True, capture_output=True)
            changed = build / "changed.txt"
            changed.write_text("data/input.txt\n", encoding="utf-8")
            self.tool("select", build, self.graph, changed)
            subprocess.run(["ninja", "-C", str(build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
            built = {path.stem for path in build.rglob("*_tests*") if path.is_file() and os.access(path, os.X_OK)}
            self.assertEqual(built, {"alpha_tests"})
            output = self.tool("ctest", build, "--output-on-failure")
            self.assertEqual(set(re.findall(r"Test +#\d+: (\S+)", output)), {"alpha_data", "script"})

    def test_empty_selection_does_not_build_unselected_executables(self):
        cmake = self.source / "CMakeLists.txt"
        original = cmake.read_text(encoding="utf-8")
        try:
            cmake.write_text(original.replace('add_test(NAME script COMMAND ${CMAKE_COMMAND} -E true)\n', ''), encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
            self.assertEqual(self.select("README.md")[1], set())
            subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
            self.assertFalse(any(path.is_file() and os.access(path, os.X_OK) for path in self.build.rglob("*_tests*")))
        finally:
            cmake.write_text(original, encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

class TargetsTests(SelectFixture):
    def targets(self, regex):
        return self.tool("targets", self.build, regex).splitlines()

    def test_targets_are_the_executables_the_matching_tests_and_their_fixtures_run(self):
        self.assertEqual([Path(target).stem for target in self.targets("^alpha")], ["alpha_tests"])
        self.assertEqual([Path(target).stem for target in self.targets("^beta")], ["beta_tests", "fixture_prepare_tests"])
        self.assertEqual([Path(target).stem for target in self.targets("^beta$")], ["beta_tests", "fixture_prepare_tests"])
        self.assertEqual(self.targets("^script$"), [])

    def test_building_the_targets_builds_only_those_executables(self):
        subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
        try:
            subprocess.run(["ninja", "-C", str(self.build), *self.targets("^alpha_data$")], check=True, capture_output=True)
            built = {path.stem for path in self.build.rglob("*_tests*") if path.is_file() and os.access(path, os.X_OK)}
            self.assertEqual(built, {"alpha_tests"})
        finally:
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_a_regular_expression_without_tests_is_an_error(self):
        result = subprocess.run([sys.executable, str(TOOL), "targets", str(self.build), "^nothing$"], capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn("no test matches ^nothing$", result.stderr)

    def test_malformed_regular_expression_reports_ctest_diagnostic(self):
        result = subprocess.run([sys.executable, str(TOOL), "targets", str(self.build), "["],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("RegularExpression::compile():", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_a_definition_names_the_executable_a_script_test_runs(self):
        cmake = self.source / "alpha/CMakeLists.txt"
        original = cmake.read_text(encoding="utf-8")
        try:
            cmake.write_text(original + "add_test(NAME alpha_run COMMAND ${CMAKE_COMMAND} -DFIXTURE=$<TARGET_FILE:alpha_tests>"
                                        " -P ${CMAKE_SOURCE_DIR}/data/run.cmake)\n", encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            self.assertEqual([Path(target).stem for target in self.targets("^alpha_run$")], ["alpha_tests"])
        finally:
            cmake.write_text(original, encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)

    def test_uses_configured_ctest_without_path_lookup(self):
        calls = (
            (["ctest", str(self.build), "-N", "-R", "^alpha$"], "Total Tests: 1"),
            (["targets", str(self.build), "^alpha$"], "alpha_tests"),
        )
        for arguments, expected in calls:
            with self.subTest(command=arguments[0]):
                result = subprocess.run([sys.executable, str(TOOL), *arguments],
                                        env={**os.environ, "PATH": ""}, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(expected, result.stdout)



class SelectArgumentTests(SelectFixture):
    def test_cmake_env_wrapper_uses_its_test_executable(self):
        cmake = self.source / "alpha/CMakeLists.txt"
        original = cmake.read_text(encoding="utf-8")
        configure = ["cmake", "-S", str(self.source), "-B", str(self.build)]
        try:
            cmake.write_text(original + '\nadd_test(NAME alpha_env COMMAND ${CMAKE_COMMAND} -E env '
                             '--unset=SELECTOR_MODE SELECTOR-CHECK=1 -- "$<TARGET_FILE:alpha_tests>")\n'
                             'add_test(NAME alpha_env_relative COMMAND ${CMAKE_COMMAND} -E env '
                             '"./$<TARGET_FILE_NAME:alpha_tests>" WORKING_DIRECTORY "$<TARGET_FILE_DIR:alpha_tests>")\n',
                             encoding="utf-8")
            subprocess.run(configure, check=True, capture_output=True)
            relative = subprocess.run(["ctest", "--test-dir", str(self.build), "-R", "^alpha_env_relative$",
                                       "--no-tests=error", "--output-on-failure"], capture_output=True, text=True)
            self.assertEqual(relative.returncode, 0, relative.stdout + relative.stderr)
            graph = self.build / "env-graph.json"
            self.tool("dump", self.build, graph)
            self.assertEqual(self.select("beta/main.c", graph=graph)[1], {"beta", "beta_setup", "script"})
            self.assertEqual(self.select("alpha/alpha.h", graph=graph)[1], {"alpha", "alpha_data", "alpha_env", "alpha_env_relative", "script"})
        finally:
            cmake.write_text(original, encoding="utf-8")
            subprocess.run(configure, check=True, capture_output=True)

    def test_script_test_builds_the_executable_it_gets_as_a_definition(self):
        cmake, script = self.source / "alpha/CMakeLists.txt", self.source / "data/run.cmake"
        original = cmake.read_text(encoding="utf-8")
        try:
            script.write_text('execute_process(COMMAND "${FIXTURE}" RESULT_VARIABLE result)\n'
                              'if(NOT result STREQUAL "0")\n  message(FATAL_ERROR "fixture: ${result}")\nendif()\n',
                              encoding="utf-8")
            cmake.write_text(original + "add_test(NAME alpha_run COMMAND ${CMAKE_COMMAND} -DFIXTURE=$<TARGET_FILE:alpha_tests>"
                                        " -P ${CMAKE_SOURCE_DIR}/data/run.cmake)\n", encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
            graph = self.build / "run-graph.json"
            self.tool("dump", self.build, graph)
            self.assertEqual(self.select("beta/main.c", graph=graph)[1], {"alpha_run", "beta", "beta_setup", "script"})
            subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
            output = self.tool("ctest", self.build, "-R", "alpha_run", "--output-on-failure")
            self.assertIn("100% tests passed", output)
        finally:
            cmake.write_text(original, encoding="utf-8")
            script.unlink(missing_ok=True)
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_script_test_builds_an_excluded_executable_it_gets_as_a_definition(self):
        cmake, script = self.source / "alpha/CMakeLists.txt", self.source / "data/run.cmake"
        original = cmake.read_text(encoding="utf-8")
        try:
            script.write_text('execute_process(COMMAND "${TOOL}" RESULT_VARIABLE result)\n'
                              'if(NOT result STREQUAL "0")\n  message(FATAL_ERROR "tool: ${result}")\nendif()\n',
                              encoding="utf-8")
            cmake.write_text(original + "add_executable(alpha_tool EXCLUDE_FROM_ALL main.c)\n"
                                        "add_test(NAME alpha_run COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:alpha_tool>"
                                        " -P ${CMAKE_SOURCE_DIR}/data/run.cmake)\n", encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
            graph = self.build / "run-graph.json"
            self.tool("dump", self.build, graph)
            self.assertEqual(self.select("beta/main.c", graph=graph)[1], {"alpha_run", "beta", "beta_setup", "script"})
            subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
            output = self.tool("ctest", self.build, "-R", "alpha_run", "--output-on-failure")
            self.assertIn("100% tests passed", output)
        finally:
            cmake.write_text(original, encoding="utf-8")
            script.unlink(missing_ok=True)
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_selected_relative_env_runner_keeps_a_shared_executable(self):
        cmake = self.source / "alpha/CMakeLists.txt"
        original = cmake.read_text(encoding="utf-8")
        try:
            cmake.write_text(original.replace("NAME alpha_data COMMAND alpha_tests",
                                              "NAME alpha_data COMMAND ${CMAKE_COMMAND} -E env ./alpha_tests${CMAKE_EXECUTABLE_SUFFIX}"),
                             encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)
            graph = self.build / "relative-env-graph.json"
            self.tool("dump", self.build, graph)
            subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
            targets = self.tool("targets", self.build, "^alpha_data$").splitlines()
            self.assertEqual([Path(target).stem for target in targets], ["alpha_tests"])
            self.assertEqual(self.select("data/input.txt", graph=graph)[1], {"alpha_data", "script"})
            subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"],
                           check=True, capture_output=True)
            output = self.tool("ctest", self.build, "--output-on-failure")
            self.assertIn("100% tests passed", output)
        finally:
            cmake.write_text(original, encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_build_argument_inputs_select_their_consuming_tests(self):
        cmake, source = self.source / "alpha/CMakeLists.txt", self.source / "alpha/tool.c"
        header = self.source / "alpha/tool.h"
        original = cmake.read_text(encoding="utf-8")
        try:
            source.write_text('#include "tool.h"\nint main(void) { return TOOL; }\n', encoding="utf-8")
            header.write_text("#define TOOL 0\n", encoding="utf-8")
            cmake.write_text(original + "add_executable(alpha_tool tool.c)\n"
                                        "add_test(NAME alpha_tool_direct COMMAND alpha_tool)\n"
                                        "add_test(NAME alpha_tool_argument COMMAND alpha_tests $<TARGET_FILE:alpha_tool>)\n"
                                        "add_test(NAME alpha_tool_definition COMMAND alpha_tests -DTOOL=$<TARGET_FILE:alpha_tool>)\n"
                                        "add_test(NAME alpha_tool_long_option COMMAND alpha_tests --tool=$<TARGET_FILE:alpha_tool>)\n"
                                        "add_test(NAME alpha_not_built COMMAND alpha_tests ${CMAKE_BINARY_DIR}/missing.txt ${CMAKE_BINARY_DIR})\n",
                             encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)
            graph = self.build / "argument-graph.json"
            self.tool("dump", self.build, graph)
            for changed in ("alpha/tool.c", "alpha/tool.h"):
                with self.subTest(changed=changed):
                    self.assertEqual(self.select(changed, graph=graph)[1],
                                     {"alpha_tool_direct", "alpha_tool_argument", "alpha_tool_definition",
                                      "alpha_tool_long_option", "script"})
            self.assertEqual(self.select("data/input.txt", graph=graph)[1], {"alpha_data", "script"})
        finally:
            cmake.write_text(original, encoding="utf-8")
            source.unlink(missing_ok=True)
            header.unlink(missing_ok=True)
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_retargeted_test_does_not_prune_its_previous_executable(self):
        cmake = self.source / "alpha/CMakeLists.txt"
        original = cmake.read_text(encoding="utf-8")
        try:
            cmake.write_text(original.replace("add_executable(alpha_tests main.c)",
                                             "add_executable(alpha_tests main.c)\nadd_executable(replacement_tests main.c)")
                             .replace("COMMAND alpha_tests", "COMMAND replacement_tests"), encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
            self.select("beta/main.c")
            subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
            built = {path.stem for path in self.build.rglob("*_tests*") if path.is_file() and os.access(path, os.X_OK)}
            self.assertEqual(built, {"alpha_tests", "beta_tests", "fixture_prepare_tests"})
        finally:
            cmake.write_text(original, encoding="utf-8")
            subprocess.run(["cmake", "-S", str(self.source), "-B", str(self.build)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)

    def test_explain_reports_input_and_fixture_reasons_without_a_build_cache(self):
        changed = self.build / "explain-changed.txt"
        cache = self.build / "CMakeCache.txt"
        saved = self.build / "CMakeCache.saved"
        cache.rename(saved)
        try:
            for path in ("alpha/alpha.h", "beta/main.c", "CMakeLists.txt"):
                with self.subTest(path=path):
                    changed.write_text(path + "\n", encoding="utf-8")
                    report = json.loads(self.tool("explain", self.graph, changed))
                    picked, full = select_tests.select(json.loads(self.graph.read_text(encoding="utf-8")), [path])
                    self.assertEqual(report["tests"], sorted(picked) if picked is not None else None)
                    self.assertEqual(report["full_run_paths"], full)
                    if path == "alpha/alpha.h":
                        self.assertIn("input: alpha/alpha.h", report["reasons"]["alpha"])
                        self.assertIn("no build executable", report["reasons"]["script"])
                        self.assertEqual(report["by_input"][path]["direct"], ["alpha", "alpha_data"])
                        self.assertIn("script", report["by_input"][path]["unmatched"])
                    elif path == "beta/main.c":
                        self.assertIn("fixture setup for: beta", report["reasons"]["beta_setup"])
                        self.assertIn("beta", report["direct_tests"])
                        self.assertIn("beta_setup", report["transitive_tests"])
        finally:
            saved.rename(cache)



@unittest.skipUnless(shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")), "needs ninja and a C compiler")
class FixtureBuildTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        root = Path(cls.directory.name)
        cls.source, cls.build, cls.graph = root / "source", root / "build", root / "graph.json"
        project = dict(PROJECT)
        project["CMakeLists.txt"] += "add_subdirectory(cleanup)\n"
        project["cleanup/CMakeLists.txt"] = (
            "add_executable(cleanup_tests main.c)\nadd_test(NAME beta_cleanup COMMAND cleanup_tests)\n"
            "set_tests_properties(beta_cleanup PROPERTIES FIXTURES_CLEANUP beta_fixture)\n")
        project["cleanup/main.c"] = ('#include <stdio.h>\nint main(void) { FILE *f = fopen("cleanup.ran", "w"); '
                                     'if (!f) return 1; return fclose(f) != 0; }\n')
        for name, content in project.items():
            (cls.source / name).parent.mkdir(parents=True, exist_ok=True)
            (cls.source / name).write_text(content, encoding="utf-8")
        compiler = (shutil.which("gcc") or shutil.which("cc") or "").replace("\\", "/")
        subprocess.run(["cmake", "-S", str(cls.source), "-B", str(cls.build), "-G", "Ninja", f"-DCMAKE_C_COMPILER={compiler}"],
                       check=True, capture_output=True)
        subprocess.run(["cmake", "--build", str(cls.build)], check=True, capture_output=True)
        SelectTests.tool("dump", cls.build, cls.graph)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_selected(self, changed, graph):
        subprocess.run(["cmake", "--build", str(self.build)], check=True, capture_output=True)
        marker = self.build / "cleanup/cleanup.ran"
        marker.unlink(missing_ok=True)
        listed = self.build / "changed.txt"
        listed.write_text(changed + "\n", encoding="utf-8")
        subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)
        SelectTests.tool("select", self.build, graph, listed)
        subprocess.run(["ninja", "-C", str(self.build), "-f", "select.ninja", "selected"], check=True, capture_output=True)
        result = subprocess.run([sys.executable, str(TOOL), "ctest", str(self.build), "--output-on-failure"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(marker.is_file(), "CTest did not execute the fixture cleanup")
        return result.stdout

    def test_cleanup_executable_is_built_when_ctest_adds_it(self):
        output = self.run_selected("beta/main.c", self.graph)
        self.assertIn("beta_cleanup", output)
        self.assertNotIn("alpha", output)
        self.assertFalse(any(path.is_file() for path in (self.build / "alpha").glob("alpha_tests*")))

    def test_cleanup_change_selects_fixture_consumers_and_explains_the_edge(self):
        graph = select_tests.load_graph(self.graph)
        reasons = {}
        picked, full = select_tests.select(graph, ["cleanup/main.c"], reasons)
        self.assertEqual(full, [])
        self.assertTrue({"beta_cleanup", "beta", "beta_setup"} <= picked)
        self.assertNotIn("alpha", picked)
        self.assertIn("fixture consumer of cleanup: beta_cleanup", reasons["beta"])
        output = self.run_selected("cleanup/main.c", self.graph)
        for name in ("beta_setup", "beta", "beta_cleanup"):
            self.assertIn(name, output)
        self.assertNotIn("alpha", output)

    def test_load_graph_defaults_missing_cleanup_lists_for_older_graphs(self):
        graph = json.loads(self.graph.read_text(encoding="utf-8"))
        for test in graph["tests"].values():
            test.pop("cleanups", None)
        older = self.build / "older-cleanup-graph.json"
        older.write_text(json.dumps(graph), encoding="utf-8")
        loaded = select_tests.load_graph(older)
        self.assertTrue(all(test["cleanups"] == [] for test in loaded["tests"].values()))

    def test_targets_builds_cleanup_for_an_exact_regex(self):
        marker = self.build / "cleanup/cleanup.ran"
        marker.unlink(missing_ok=True)
        subprocess.run(["ninja", "-C", str(self.build), "-t", "clean"], check=True, capture_output=True)

        regex = "^beta$"
        targets = SelectTests.tool("targets", self.build, regex).splitlines()
        self.assertCountEqual([Path(target).stem for target in targets],
                              ["beta_tests", "fixture_prepare_tests", "cleanup_tests"])
        subprocess.run(["ninja", "-C", str(self.build), *targets], check=True, capture_output=True)
        result = subprocess.run(["ctest", "--test-dir", str(self.build), "-R", regex, "--output-on-failure"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(marker.is_file(), "CTest did not execute the fixture cleanup")

    def test_changed_setup_builds_and_runs_its_consumer(self):
        output = self.run_selected("beta/setup.c", self.graph)
        for name in ("beta", "beta_setup", "beta_cleanup"):
            self.assertIn(name, output)
        self.assertNotIn("alpha", output)
        self.assertFalse(any(path.is_file() for path in (self.build / "alpha").glob("alpha_tests*")))

    def test_new_test_gets_its_current_setup_and_cleanup(self):
        graph = json.loads(self.graph.read_text(encoding="utf-8"))
        del graph["tests"]["beta"]
        older = self.build / "older.json"
        older.write_text(json.dumps(graph), encoding="utf-8")
        output = self.run_selected("alpha/main.c", older)
        for name in ("alpha", "alpha_data", "beta", "beta_setup", "beta_cleanup"):
            self.assertIn(name, output)


@unittest.skipUnless(shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")), "needs ninja and a C compiler")
class NonAsciiDirectoryTests(unittest.TestCase):
    def test_header_under_a_non_ascii_directory_is_an_input_of_its_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "ação"
            if os.name == "nt":
                try:
                    str(root).encode("mbcs", "strict")
                except UnicodeEncodeError:
                    self.skipTest("the ANSI code page cannot represent the fixture directory")
            source, build, graph = root / "source", root / "build", root / "graph.json"
            for name, content in PROJECT.items():
                (source / name).parent.mkdir(parents=True, exist_ok=True)
                (source / name).write_text(content, encoding="utf-8")
            compiler = (shutil.which("gcc") or shutil.which("cc") or "").replace("\\", "/")
            subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DCMAKE_C_COMPILER={compiler}"],
                           check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(build)], check=True, capture_output=True)
            SelectTests.tool("dump", build, graph)
            reasons = {}
            select_tests.select(json.loads(graph.read_text(encoding="utf-8")), ["alpha/alpha.h"], reasons)
        self.assertIn("input: alpha/alpha.h", reasons["alpha"])
        self.assertIn("input: alpha/alpha.h", reasons["alpha_data"])

    @unittest.skipUnless(os.name == "nt", "the ANSI code page exists only on Windows")
    def test_dependency_written_by_an_ansi_compiler_is_decoded(self):
        path = r"C:\ação\source\alpha\alpha.h"
        try:
            ansi = path.encode("mbcs", "strict")
        except UnicodeEncodeError:
            self.skipTest("the ANSI code page cannot represent the fixture directory")
        self.assertEqual(select_tests.dependency_path(ansi, "."), path)
        self.assertEqual(select_tests.dependency_path(path.encode("utf-8"), "."), path)

    @unittest.skipUnless(os.name == "nt", "the ANSI code page exists only on Windows")
    def test_ansi_dependency_that_is_also_valid_utf8_is_decoded_as_the_file_on_disk(self):
        name = "Ã©"
        try:
            ansi = name.encode("mbcs", "strict")
            utf8 = ansi.decode("utf-8")
        except (UnicodeEncodeError, UnicodeDecodeError):
            self.skipTest("the ANSI code page does not make the fixture directory valid UTF-8")
        with tempfile.TemporaryDirectory() as directory:
            recorded = os.path.join(name, "alpha.h").encode("mbcs")
            self.assertEqual(select_tests.dependency_path(recorded, directory), os.path.join(utf8, "alpha.h"))
            header = Path(directory, name, "alpha.h")
            header.parent.mkdir()
            header.write_text("", encoding="utf-8")
            self.assertEqual(select_tests.dependency_path(recorded, directory), os.path.join(name, "alpha.h"))
            relative = os.path.join("..", name, "alpha.h")
            self.assertEqual(select_tests.dependency_path(relative.encode("mbcs"), os.path.join(directory, "build")),
                             relative)


class BuildErrorTests(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", str(TOOL), *map(str, args)], capture_output=True, encoding="utf-8", timeout=60)

    def test_targets_reports_ctest_regex_diagnostic_after_json(self):
        listing = '{\n  "tests": []\n}\n'
        diagnostic = "RegularExpression::compile(): Unmatched []."
        with mock.patch.object(select_tests, "Build") as build, \
                mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
            build.return_value.tests.side_effect = json.JSONDecodeError("Extra data", listing + diagnostic, len(listing))
            with self.assertRaises(SystemExit) as raised:
                select_tests.main(["targets", "build", "["])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn(diagnostic, stderr.getvalue())

    def test_targets_reports_ctest_regex_diagnostic_on_the_json_closing_line(self):
        listing = '{\n  "tests": []\n}'
        diagnostic = "RegularExpression::compile(): Unmatched []."
        doc = listing + diagnostic + "\nCMake Error: Error in compile.\n"
        with mock.patch.object(select_tests, "Build") as build, \
                mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
            build.return_value.tests.side_effect = json.JSONDecodeError("Extra data", doc, len(listing))
            with self.assertRaises(SystemExit) as raised:
                select_tests.main(["targets", "build", "["])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn(diagnostic, stderr.getvalue())

    def test_explain_rejects_malformed_saved_graph_without_a_traceback(self):
        graphs = (
            {},
            [],
            {"tests": [], "closures": {}},
            {"tests": {}, "closures": []},
            {"tests": {"unit": {}}, "closures": {}},
            {"tests": {}, "closures": {"unit": "src/unit.cpp"}},
            {"tests": {"unit": {"target": None, "registered": [], "arguments": [],
                                "sets": [], "requires": [], "depends": [3]}}, "closures": {}},
        )
        with tempfile.TemporaryDirectory() as directory:
            graph = Path(directory) / "graph.json"
            changed = Path(directory) / "changed.txt"
            changed.write_text("src/unit.cpp\n", encoding="utf-8")
            for document in graphs:
                with self.subTest(document=document):
                    graph.write_text(json.dumps(document), encoding="utf-8")
                    result = self.run_tool("explain", graph, changed)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn("invalid test graph", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)

    def test_explain_rejects_excessively_nested_saved_graph_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            graph = Path(directory) / "graph.json"
            changed = Path(directory) / "changed.txt"
            graph.write_text(excessively_nested_json(self), encoding="utf-8")
            changed.write_text("src/unit.cpp\n", encoding="utf-8")
            result = self.run_tool("explain", graph, changed)
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertNotIn("invalid test graph", result.stderr)

    def test_a_recursion_error_outside_the_graph_parser_is_not_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            graph = Path(directory) / "graph.json"
            changed = Path(directory) / "changed.txt"
            graph.write_text(json.dumps({"tests": {}, "closures": {}}), encoding="utf-8")
            changed.write_text("src/unit.cpp" + chr(10), encoding="utf-8")
            with mock.patch.object(select_tests, "select", side_effect=RecursionError("unrelated")):
                with self.assertRaises(RecursionError):
                    select_tests.main(["explain", str(graph), str(changed)])

    def test_missing_build_directory_is_reported_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for command in (("dump", root / "no build", root / "graph.json"),
                            ("select", root / "no build", root / "graph.json", root / "changed.txt")):
                with self.subTest(command[0]):
                    result = self.run_tool(*command)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn("not a configured CMake build directory", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)

    def test_ctest_reports_an_unreadable_selection_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            selected = build / "select.tests"
            for shape in ("non-UTF-8", "directory"):
                with self.subTest(shape):
                    if shape == "directory":
                        selected.unlink()
                        selected.mkdir()
                    else:
                        selected.write_bytes(b"\xff\xfe0,0,0,1\n")
                    with mock.patch.object(select_tests.subprocess, "run") as run, \
                            mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
                        with self.assertRaises(SystemExit) as raised:
                            select_tests.main(["ctest", str(build)])
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn(str(selected), stderr.getvalue())
                    run.assert_not_called()

    def test_missing_ctest_is_reported_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            (build / "CMakeCache.txt").write_text(f"CMAKE_CTEST_COMMAND:INTERNAL={build / 'gone' / 'ctest'}\n",
                                                  encoding="utf-8")
            for selection in (None, '{"1": "unit"}\n'):
                with self.subTest(selection=selection):
                    if selection:
                        (build / "select.tests").write_text(selection, encoding="utf-8")
                    result = subprocess.run([sys.executable, "-I", str(TOOL), "ctest", directory],
                                            env={**os.environ, "PATH": ""}, capture_output=True, encoding="utf-8",
                                            timeout=60)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn("ctest not found", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)

    def test_cache_without_the_build_locations_is_reported_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "CMakeCache.txt").write_text("# empty\n", encoding="utf-8")
            result = self.run_tool("dump", directory, Path(directory) / "graph.json")
        self.assertEqual(result.returncode, 2)
        self.assertIn("CMAKE_CACHEFILE_DIR", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "needs CMake and Ninja")
    def test_copied_build_cache_cannot_change_the_original_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            source.mkdir()
            (source / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(copy NONE)\n", encoding="utf-8")
            original, copied = root / "original build", root / "copied build"
            subprocess.run(["cmake", "-S", str(source), "-B", str(original), "-G", "Ninja"],
                           check=True, capture_output=True)
            copied.mkdir()
            shutil.copyfile(original / "CMakeCache.txt", copied / "CMakeCache.txt")
            saved = {"select.ninja": b"include build.ninja\nbuild selected: phony\n", "select.tests": b"0,0,0,1\n"}
            for name, contents in saved.items():
                (original / name).write_bytes(contents)
            result = self.run_tool("select", copied, root / "missing.json", root / "changed.txt")
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertIn("cache belongs to", result.stderr)
            self.assertIn(os.path.normcase(str(original)), os.path.normcase(result.stderr))
            self.assertNotIn("Traceback", result.stderr)
            for name, contents in saved.items():
                self.assertEqual((original / name).read_bytes(), contents)
                self.assertFalse((copied / name).exists())

    def test_cache_with_utf8_bom_is_read(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_text(f"\ufeffCMAKE_CACHEFILE_DIR:INTERNAL={directory}\nCMAKE_HOME_DIRECTORY:INTERNAL=C:/work/source\n", encoding="utf-8")
            with mock.patch.object(select_tests.Build, "run", return_value="Build file encoding: UTF-8"):
                build = select_tests.Build(directory)
                self.assertEqual(build.path, os.path.normpath(directory))
                self.assertEqual(build.source, os.path.normpath("C:/work/source"))

    def test_build_tool_without_wincodepage_is_reported_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "CMakeCache.txt").write_text(
                f"CMAKE_CACHEFILE_DIR:INTERNAL={directory}\nCMAKE_HOME_DIRECTORY:INTERNAL={directory}\n"
                "CMAKE_MAKE_PROGRAM:FILEPATH=make\n", encoding="utf-8")
            failure = subprocess.CalledProcessError(1, ["make", "-C", directory, "-t", "wincodepage"],
                                                    stderr="make: invalid option -- 't'\n")
            with mock.patch.object(select_tests.sys, "platform", "win32"), \
                    mock.patch.object(select_tests.subprocess, "run", side_effect=failure), \
                    mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
                with self.assertRaises(SystemExit) as raised:
                    select_tests.main(["dump", directory, str(Path(directory) / "graph.json")])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("wincodepage", stderr.getvalue())
        self.assertIn("invalid option", stderr.getvalue())

    def test_wincodepage_failure_with_non_utf8_diagnostics_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "CMakeCache.txt").write_text(
                f"CMAKE_CACHEFILE_DIR:INTERNAL={directory}\nCMAKE_HOME_DIRECTORY:INTERNAL={directory}\n"
                "CMAKE_MAKE_PROGRAM:FILEPATH=make\n", encoding="utf-8")
            run = subprocess.run
            child = [sys.executable, "-c",
                     "import sys; sys.stderr.buffer.write(bytes([0xff]) + b' invalid option'); sys.exit(1)"]

            def failing_probe(command, *args, **kwargs):
                return run(child, *args, **kwargs)

            with mock.patch.object(select_tests.sys, "platform", "win32"), \
                    mock.patch.object(select_tests.subprocess, "run", failing_probe), \
                    mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
                with self.assertRaises(SystemExit) as raised:
                    select_tests.main(["dump", directory, str(Path(directory) / "graph.json")])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("Ninja 1.11", stderr.getvalue())
        self.assertIn("\ufffd invalid option", stderr.getvalue())

    def test_explain_selection_details(self):
        entry = dict(target=None, registered=[], arguments=[], sets=[], requires=[], depends=[])
        graph = {"tests": {"script": dict(entry, arguments=["check.py"]),
                           "setup": dict(entry, target="bin/setup", sets=["data"]),
                           "unit": dict(entry, target="bin/unit", requires=["data"]),
                           "shared": dict(entry, target="bin/unit", registered=["local/tests.cmake"])},
                 "closures": {"bin/unit": ["src/a.cpp", "include/a.h"], "bin/setup": []}}
        with tempfile.TemporaryDirectory() as directory:
            saved = Path(directory) / "graph.json"
            saved.write_text(json.dumps(graph), encoding="utf-8")
            changed = Path(directory) / "changed"
            for paths, outputs, unmatched in [
                    (["src/new.cpp", "unknown", "src/new.cpp"], ["bin/setup", "bin/unit"], ["src/new.cpp", "unknown"]),
                    (["check.py", "include/a.h", "local/tests.cmake"], ["bin/setup", "bin/unit"], []),
                    (["other/x"], [], ["other/x"]),
                    ([], [], []),
                    (["CMakeLists.txt"], None, None)]:
                with self.subTest(paths=paths):
                    changed.write_bytes("\0".join(paths).encode())
                    result = self.run_tool("explain", saved, changed)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    report = json.loads(result.stdout)
                    self.assertEqual(report["executable_outputs"], outputs)
                    self.assertEqual(report["paths_without_exact_match"], unmatched)
                    if outputs == []:
                        self.assertEqual(report["tests"], ["script"])

    def test_explain_accepts_utf8_bom_in_graph_and_changed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            graph_path = root / "graph.json"
            graph = {
                "tests": {
                    "unit": {
                        "target": "tests/unit",
                        "arguments": [],
                        "registered": [],
                        "sets": [],
                        "requires": [],
                        "depends": [],
                    }
                },
                "closures": {"tests/unit": ["src/main.c"]},
            }
            graph_path.write_text("\ufeff" + json.dumps(graph), encoding="utf-8")
            changed_path = root / "changed.txt"
            changed_path.write_text("\ufeffsrc/main.c\n", encoding="utf-8")
            result = self.run_tool("explain", graph_path, changed_path)
            self.assertEqual(result.returncode, 0, result.stderr)
            data = json.loads(result.stdout)
            self.assertEqual(data["tests"], ["unit"])

    def test_explain_closed_output_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            graph = Path(directory) / "graph.json"
            changed = Path(directory) / "changed.txt"
            graph.write_text(json.dumps({"tests": {"unit": {"target": "tests/unit", "arguments": [], "registered": [],
                                                            "sets": [], "requires": [], "depends": []}},
                                         "closures": {"tests/unit": ["src/main.c"]}}), encoding="utf-8")
            changed.write_text("src/main.c\n", encoding="utf-8")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                process = subprocess.Popen([sys.executable, "-I", str(TOOL), "explain", str(graph), str(changed)],
                                           stdout=write_fd, stderr=subprocess.PIPE)
            finally:
                os.close(write_fd)
            try:
                _, stderr = process.communicate(timeout=60)
            except subprocess.TimeoutExpired:
                process.kill()
                process.communicate()
                raise
        self.assertEqual(stderr.decode("utf-8", errors="replace"), "")
        self.assertEqual(process.returncode, 0)


class ChangedPathParsingTests(unittest.TestCase):
    def test_preserves_non_newline_separators_in_paths(self):
        filename = "tools/alpha\u0085beta\u2028gamma\u2029delta.py"
        expected = [filename, "tools/other.py"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "changed.txt"
            for delimiter in ("\n", "\r\n", "\r", "\0"):
                with self.subTest(delimiter=delimiter):
                    path.write_bytes((delimiter.join(expected) + delimiter).encode("utf-8"))
                    self.assertEqual(select_tests.changed_paths(path), expected)

    def test_preserves_spaces_in_git_filenames(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "changed.txt"
            for content, expected in ((b"source/odd name .cpp\n", ["source/odd name .cpp"]),
                                      (b"source/trailing-space .cpp \n", ["source/trailing-space .cpp "]),
                                      (b"source/trailing-space .cpp \0", ["source/trailing-space .cpp "])):
                with self.subTest(content=content):
                    path.write_bytes(content)
                    self.assertEqual(select_tests.changed_paths(path), expected)


class ReferenceTests(unittest.TestCase):
    def test_reference_candidates(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q"], cwd=root, check=True)
            shared = "core/libs/tests/Shared test.cpp"
            local = "core/libs/prx/libA/tests/nested/Local.cpp"
            for name, text in [(shared, "probe(); probe();\nprobeMore();\nprobe();"), (local, "probe();"),
                               ("core/libs/prx/libA/Export.cpp", "probe();")]:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            subprocess.run(["git", "add", "core"], cwd=root, check=True)
            (root / "core/libs/tests/untracked.cpp").write_text("probe();", encoding="utf-8")
            graph = {"tests": {"z": {"target": "bin/run", "arguments": []},
                               "a": {"target": "bin/run", "arguments": []},
                               "other": {"target": "other", "arguments": []},
                               "script": {"target": None, "arguments": [shared]},
                               "unrelated_wrapper": {"target": None, "arguments": ["core/libs/tests/Other.cpp"]}},
                     "closures": {"bin/run": [shared, shared], "other": [shared]}}
            report = select_tests.test_references(root, "probe", graph)
            self.assertEqual(report["references"], [
                {"path": local, "lines": [1], "executables": [], "argument_tests": []},
                {"path": shared, "lines": [1, 3], "executables": [
                    {"output": "bin/run", "tests": ["a", "z"]}, {"output": "other", "tests": ["other"]}],
                 "argument_tests": ["script"]}])
            self.assertEqual(select_tests.test_references(root, "absent", graph)["references"], [])
            unknown = select_tests.test_references(root, "probe", None)["references"][0]
            self.assertIsNone(unknown["executables"])
            self.assertIsNone(unknown["argument_tests"])
            for test in graph["tests"].values():
                test.update(registered=[], sets=[], requires=[], depends=[])
            saved = root / "graph.json"
            saved.write_text(json.dumps(graph), encoding="utf-8")
            subprocess.run(["git", "config", "grep.column", "true"], cwd=root, check=True)
            with mock.patch.object(select_tests, "__file__", str(root / "tools/select_tests.py")), \
                    mock.patch("sys.stdout", new_callable=io.StringIO) as output:
                self.assertEqual(select_tests.main(["references", "probe", "--graph", str(saved)]), 0)
            self.assertEqual(json.loads(output.getvalue()), report)

    def test_references_cli(self):
        with tempfile.TemporaryDirectory() as directory:
            graph = Path(directory) / "graph"
            for content in (None, "{", '{"tests":{}}'):
                if content is not None:
                    graph.write_text(content, encoding="utf-8")
                result = subprocess.run([sys.executable, "-I", str(TOOL), "references", "probe", "--graph", str(graph)],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 2)
                self.assertNotIn("Traceback", result.stderr)
                self.assertIn("error:", result.stderr)
            with self.assertRaisesRegex(ValueError, "identifier"):
                select_tests.test_references(directory, "probe\nother", None)
            with self.assertRaises(ValueError):
                select_tests.test_references(directory, "probe", None)

    def test_references_include_test_headers_and_c_fixtures(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q"], cwd=root, check=True)
            header = "core/libs/tests/SharedFixture.hpp"
            c_header = "core/libs/prx/libA/tests/Helper.h"
            c_source = "core/libs/prx/libA/tests/Fixture.c"
            production_header = "core/libs/prx/libA/include/Public.hpp"
            for name, text in [(header, "probe();\n"), (c_header, "int probe(void);\n"),
                               (c_source, "int call(void) { return probe(); }\n"),
                               (production_header, "int probe(void);\n")]:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            subprocess.run(["git", "add", "core"], cwd=root, check=True)
            graph = {"tests": {"unit": {"target": "bin/unit"}, "other": {"target": "bin/other"}},
                     "closures": {"bin/unit": [header, c_source], "bin/other": [header]}}
            report = select_tests.test_references(root, "probe", graph)
            self.assertEqual(report["references"], [
                {"path": c_source, "lines": [1], "executables": [{"output": "bin/unit", "tests": ["unit"]}],
                 "argument_tests": []},
                {"path": c_header, "lines": [1], "executables": [], "argument_tests": []},
                {"path": header, "lines": [1], "executables": [
                    {"output": "bin/other", "tests": ["other"]}, {"output": "bin/unit", "tests": ["unit"]}],
                 "argument_tests": []}])


class GitChangedPathTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("git"), "needs git")
    def test_git_nul_preserves_a_leading_bom_in_the_first_filename(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", str(root)], check=True, capture_output=True)
            name = "\ufeffleading.h"
            source = root / name
            source.write_text("before\n", encoding="utf-8")
            subprocess.run(["git", "add", "."], cwd=root, check=True, capture_output=True)
            source.write_text("after\n", encoding="utf-8")
            changed = root / "changed"
            changed.write_bytes(subprocess.check_output(["git", "diff", "--name-only", "-z", "--"], cwd=root))
            self.assertEqual(select_tests.changed_paths(changed), [name])

    @unittest.skipUnless(shutil.which("git"), "needs git")
    def test_git_nul_paths_select_the_changed_headers(self):
        names = ["größe.h", " leading.h", "with space.h"]
        if os.name != "nt":
            names += ['quote".h', "tab\t.h", "line\n.h", "carriage\r.h", "trailing.h "]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", str(root)], check=True, capture_output=True)
            source = root / "src"
            source.mkdir()
            for name in names:
                (source / name).write_text("before\n", encoding="utf-8")
            subprocess.run(["git", "add", "."], cwd=root, check=True, capture_output=True)
            for name in names:
                (source / name).write_text("after\n", encoding="utf-8")
            changed = root / "changed"
            changed.write_bytes(subprocess.check_output(["git", "diff", "--name-only", "-z", "--"], cwd=root))
            graph = {"closures": {}, "tests": {}}
            for index, name in enumerate(names):
                target = f"unit_{index}"
                graph["closures"][target] = ["src/" + name]
                graph["tests"][target] = {"target": target, "registered": ["src/CMakeLists.txt"],
                                           "arguments": [], "requires": [], "sets": [], "depends": []}
            graph_path = root / "graph.json"
            graph_path.write_text(json.dumps(graph), encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), "explain", str(graph_path), str(changed)],
                                    check=True, capture_output=True, text=True)
            report = json.loads(result.stdout)
            self.assertEqual(report["tests"], sorted(graph["tests"]))
            for index, name in enumerate(names):
                self.assertEqual(report["reasons"][f"unit_{index}"], ["input: src/" + name])


class CaseInsensitivePathTests(unittest.TestCase):
    def build(self):
        build = object.__new__(select_tests.Build)
        build.path, build.source = os.path.join(os.sep, "Work", "Source", "build"), os.path.join(os.sep, "Work", "Source")
        return build

    def test_paths_keep_their_case_when_comparisons_ignore_it(self):
        with mock.patch.object(select_tests.os.path, "normcase", str.lower):
            build = self.build()
            self.assertEqual(build.output(os.path.join(os.sep, "work", "source", "build", "tests", "MemoryPoolTest.exe")), "tests/MemoryPoolTest.exe")
            self.assertEqual(build.output(os.path.join("tests", "MemoryPoolTest.exe")), "tests/MemoryPoolTest.exe")
            self.assertEqual(build.repo(os.path.join(os.sep, "work", "source", "core", "libSceAgc", "Driver.cpp")), "core/libSceAgc/Driver.cpp")
            self.assertIsNone(build.repo(os.path.join(os.sep, "WORK", "SOURCE", "BUILD", "Generated.h")))
            self.assertEqual(build.key(os.path.join("tests", "MemoryPoolTest.exe")), build.key(os.path.join(os.sep, "WORK", "SOURCE", "BUILD", "TESTS", "memorypooltest.exe")))

    def test_trailing_separator_in_root_is_handled(self):
        with mock.patch.object(select_tests.os.path, "normcase", str.lower):
            build = self.build()
            build.source = build.source + os.sep
            build.path = build.path + os.sep
            self.assertEqual(build.output(os.path.join(os.sep, "work", "source", "build", "tests", "MemoryPoolTest.exe")), "tests/MemoryPoolTest.exe")
            self.assertEqual(build.output(os.path.join("tests", "MemoryPoolTest.exe")), "tests/MemoryPoolTest.exe")
            self.assertEqual(build.repo(os.path.join(os.sep, "work", "source", "core", "libSceAgc", "Driver.cpp")), "core/libSceAgc/Driver.cpp")
            self.assertIsNone(build.repo(os.path.join(os.sep, "WORK", "SOURCE", "BUILD", "Generated.h")))

    def test_paths_under_the_resolved_root_map_to_the_root(self):
        build = self.build()
        resolved = os.path.join(os.sep, "Users", "Long Name", "Source")
        names = {build.source: resolved, build.path: os.path.join(resolved, "build")}
        with mock.patch.object(select_tests, "real_path", lambda path: names.get(path, path)):
            self.assertEqual(build.repo(os.path.join(resolved, "core", "libSceAgc", "Driver.cpp")), "core/libSceAgc/Driver.cpp")
            self.assertIsNone(build.repo(os.path.join(resolved, "build", "Generated.h")))
            self.assertEqual(build.key(os.path.join(resolved, "build", "tests", "MemoryPoolTest.exe")),
                             build.key(os.path.join("tests", "MemoryPoolTest.exe")))


@unittest.skipUnless(shutil.which("ninja") and (shutil.which("gcc") or shutil.which("cc")), "needs ninja and a C compiler")
class LinkedDirectoryTests(unittest.TestCase):
    def test_header_the_compiler_reports_under_the_resolved_root_is_an_input_of_its_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            real, link = Path(directory) / "r", Path(directory) / "a_directory_link_with_a_name_longer_than_its_target"
            for name, content in PROJECT.items():
                (real / "source" / name).parent.mkdir(parents=True, exist_ok=True)
                (real / "source" / name).write_text(content, encoding="utf-8")
            try:
                link.symlink_to(real, target_is_directory=True)
            except OSError as error:
                if getattr(error, "winerror", None) != 1314:
                    raise
                import _winapi
                _winapi.CreateJunction(str(real), str(link))
            source, build, graph = link / "source", link / "build", Path(directory) / "graph.json"
            compiler = (shutil.which("gcc") or shutil.which("cc") or "").replace("\\", "/")
            subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DCMAKE_C_COMPILER={compiler}"],
                           check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(build)], check=True, capture_output=True)
            SelectTests.tool("dump", build, graph)
            reasons = {}
            select_tests.select(json.loads(graph.read_text(encoding="utf-8")), ["alpha/alpha.h"], reasons)
        self.assertIn("input: alpha/alpha.h", reasons["alpha"])
        self.assertIn("input: alpha/alpha.h", reasons["alpha_data"])


class ChunkTests(unittest.TestCase):
    def test_windows_batches_fit_the_serialized_utf16_budget(self):
        cases = (
            (20000, ["\U0001f600" * 50 + f"/{index}.obj" for index in range(400)]),
            (64, ['space name\\', 'embedded"quote', "\t", "", 'both \\" slash\\'] * 20),
            (64, ["\ud800" * 10, "\U0001f600" * 10] * 20),
        )
        for budget, names in cases:
            with self.subTest(budget=budget, first=names[0]), mock.patch.object(select_tests.sys, "platform", "win32"), \
                    mock.patch.object(select_tests, "BATCH", budget):
                batches = list(select_tests.chunks(iter(names)))
                self.assertEqual([name for batch in batches for name in batch], names)
                self.assertGreater(len(batches), 1)
                for batch in batches:
                    self.assertTrue(batch)
                    command = subprocess.list2cmdline(batch)
                    self.assertLessEqual(len(command.encode("utf-16-le", "surrogatepass")) // 2 + 1, budget)

    def test_windows_batch_keeps_an_exact_boundary(self):
        with mock.patch.object(select_tests.sys, "platform", "win32"), mock.patch.object(select_tests, "BATCH", 8):
            self.assertEqual(list(select_tests.chunks(["a b", "c", "d"])), [["a b", "c"], ["d"]])

    def test_other_platforms_keep_the_existing_character_budget(self):
        names = ["\U0001f600" * 3, "abc", "\udcff"]
        for platform in ("linux", "darwin"):
            with self.subTest(platform=platform), mock.patch.object(select_tests.sys, "platform", platform), \
                    mock.patch.object(select_tests, "BATCH", 8):
                self.assertEqual(list(select_tests.chunks(iter(names))), [names[:2], names[2:]])

    def test_empty_input_and_an_oversized_single_argument_are_preserved(self):
        for platform in ("win32", "linux"):
            with self.subTest(platform=platform), mock.patch.object(select_tests.sys, "platform", platform), \
                    mock.patch.object(select_tests, "BATCH", 4):
                self.assertEqual(list(select_tests.chunks(iter([]))), [])
                self.assertEqual(list(select_tests.chunks(["long target", "x"])), [["long target"], ["x"]])

    @unittest.skipUnless(sys.platform == "win32", "needs the Windows command line limit")
    def test_windows_batches_launch_without_losing_arguments(self):
        names = ["\U0001f600" * 50 + f"/{index}.obj" for index in range(400)]
        for batch in select_tests.chunks(names):
            result = subprocess.run([sys.executable, "-I", "-c", "import json,sys; print(json.dumps(sys.argv[1:]))", *batch],
                                    capture_output=True, text=True, check=True, timeout=5)
            self.assertEqual(json.loads(result.stdout), batch)


@unittest.skipUnless(shutil.which("ctest"), "needs ctest")
class CTestIndexFileTests(unittest.TestCase):
    def filter_fixture(self, root):
        runner = Path(sys.executable).as_posix()
        failed = root / "failed.py"
        passed = root / "passed.py"
        failed.write_text("from pathlib import Path\nPath('failed.ran').write_text('yes')\nraise SystemExit(1)\n",
                          encoding="utf-8")
        passed.write_text("from pathlib import Path\nPath('passed.ran').write_text('yes')\n", encoding="utf-8")
        (root / "CTestTestfile.cmake").write_text(
            f'add_test(failed "{runner}" "{failed.as_posix()}")\n'
            f'add_test(passed "{runner}" "{passed.as_posix()}")\n'
            'set_tests_properties(failed PROPERTIES LABELS chosen)\n'
            'set_tests_properties(passed PROPERTIES LABELS other)\n', encoding="utf-8")
        (root / "select.tests").write_text('{"1":"failed","2":"passed"}\n', encoding="utf-8")

    def run_filtered_selection(self, root, *arguments):
        return subprocess.run([sys.executable, str(TOOL), "ctest", str(root), *arguments], cwd=root,
                              capture_output=True, text=True)

    def test_saved_selection_applies_name_and_label_filters_at_original_indices(self):
        for filter_args in (("-R", "^failed$"), ("-L", "^chosen$")):
            with self.subTest(filter_args=filter_args), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                self.filter_fixture(root)
                result = self.run_filtered_selection(root, *filter_args)
                self.assertEqual(result.returncode, 8, result.stdout + result.stderr)
                self.assertRegex(result.stdout, r"Start\s+1: failed")
                self.assertNotRegex(result.stdout, r"Start\s+\d+: passed")
                self.assertTrue((root / "failed.ran").is_file())
                self.assertFalse((root / "passed.ran").exists())

    def test_unmatched_filter_does_not_run_an_unrelated_saved_test(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.filter_fixture(root)
            result = self.run_filtered_selection(root, "-R", "^unmatched$")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotRegex(result.stdout, r"Start\s+\d+:")
            self.assertFalse((root / "failed.ran").exists())
            self.assertFalse((root / "passed.ran").exists())

    def test_union_filters_are_resolved_before_saved_indices_are_executed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.filter_fixture(root)
            result = self.run_filtered_selection(root, "-U", "-I", "1", "-R", "^passed$")
            self.assertEqual(result.returncode, 8, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"Start\s+1: failed")
            self.assertRegex(result.stdout, r"Start\s+2: passed")
            self.assertTrue((root / "failed.ran").is_file())
            self.assertTrue((root / "passed.ran").is_file())

    def test_preset_filters_are_applied_before_execution_with_original_indices(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.filter_fixture(root)
            presets = {
                "version": 2,
                "configurePresets": [{"name": "config", "generator": "Ninja", "binaryDir": "${sourceDir}"}],
                "testPresets": [{"name": "passed", "configurePreset": "config",
                                 "filter": {"include": {"name": "^passed$"}}}],
            }
            (root / "CMakePresets.json").write_text(json.dumps(presets), encoding="utf-8")
            result = self.run_filtered_selection(root, "--preset", "passed")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"Start\s+2: passed")
            self.assertNotRegex(result.stdout, r"Start\s+\d+: failed")
            self.assertFalse((root / "failed.ran").exists())
            self.assertTrue((root / "passed.ran").is_file())

    def test_filtered_saved_selection_keeps_automatic_fixture_expansion(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            setup = root / "setup.py"
            consumer = root / "consumer.py"
            setup.write_text("from pathlib import Path\nPath('setup.ran').write_text('yes')\n", encoding="utf-8")
            consumer.write_text("from pathlib import Path\nPath('consumer.ran').write_text('yes')\n", encoding="utf-8")
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(setup "{runner}" "{setup.as_posix()}")\n'
                f'add_test(consumer "{runner}" "{consumer.as_posix()}")\n'
                'set_tests_properties(setup PROPERTIES FIXTURES_SETUP data)\n'
                'set_tests_properties(consumer PROPERTIES FIXTURES_REQUIRED data)\n', encoding="utf-8")
            (root / "select.tests").write_text('{"1":"setup","2":"consumer"}\n', encoding="utf-8")
            result = self.run_filtered_selection(root, "-R", "^consumer$")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"Start\s+1: setup")
            self.assertRegex(result.stdout, r"Start\s+2: consumer")
            self.assertTrue((root / "setup.ran").is_file())
            self.assertTrue((root / "consumer.ran").is_file())

    def test_filter_maps_same_named_registrations_by_their_properties(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            for name in ("left", "right"):
                subdir = root / name
                subdir.mkdir()
                script = subdir / "run.py"
                script.write_text(f"from pathlib import Path\nPath('{name}.ran').write_text('yes')\n", encoding="utf-8")
                label = "chosen" if name == "left" else "other"
                (subdir / "CTestTestfile.cmake").write_text(
                    f'add_test(shared "{runner}" "{script.as_posix()}")\n'
                    f'set_tests_properties(shared PROPERTIES LABELS {label})\n', encoding="utf-8")
            (root / "CTestTestfile.cmake").write_text('subdirs(left right)\n', encoding="utf-8")
            (root / "select.tests").write_text('{"1":"shared","2":"shared"}\n', encoding="utf-8")
            result = self.run_filtered_selection(root, "-L", "^chosen$")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"Start\s+1: shared")
            self.assertNotRegex(result.stdout, r"Start\s+2: shared")
            self.assertTrue((root / "left/left.ran").is_file())
            self.assertFalse((root / "right/right.ran").exists())

    def test_filter_mapping_rejects_a_partial_match_for_identical_registrations(self):
        registry = [{"name": "shared", "command": ["runner"], "properties": []},
                    {"name": "shared", "command": ["runner"], "properties": []}]
        with self.assertRaisesRegex(ValueError, "cannot be mapped unambiguously"):
            select_tests.ctest_filtered_indices(registry, registry[:1])

    def run_saved_selection_text(self, text):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "select.tests").write_text(text, encoding="utf-8")
            with mock.patch.object(select_tests, "read_cmake_cache", return_value={}), \
                    mock.patch.object(select_tests, "ctest_program", return_value="ctest"), \
                    mock.patch.object(select_tests.subprocess, "run") as run, \
                    mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
                try:
                    result = select_tests.main(["ctest", directory])
                except SystemExit as error:
                    result = error.code
                return result, stderr.getvalue(), run

    def test_ctest_rejects_repeated_saved_indices_before_running_tests(self):
        for text in ('{"1":"alpha","1":"beta"}\n', '{"1":"alpha","1":"alpha"}\n'):
            with self.subTest(selection=text):
                result, stderr, run = self.run_saved_selection_text(text)
                self.assertEqual(result, 2)
                self.assertIn("duplicate test index: 1", stderr)
                self.assertIn("Run select again to regenerate the test selection", stderr)
                run.assert_not_called()

    def test_saved_selection_allows_one_name_at_distinct_indices(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "select.tests")
            path.write_text('{"1":"smoke","2":"smoke"}\n', encoding="utf-8")
            self.assertEqual(select_tests.read_test_selection(path), {"1": "smoke", "2": "smoke"})

    def run_saved_listing(self, listing, selection):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "select.tests").write_text(json.dumps(selection) + "\n", encoding="utf-8")
            with mock.patch.object(select_tests, "read_cmake_cache", return_value={}), \
                    mock.patch.object(select_tests, "ctest_program", return_value="ctest"), \
                    mock.patch.object(select_tests.shutil, "which", return_value="ctest"), \
                    mock.patch.object(select_tests, "ctest_listing", return_value=listing), \
                    mock.patch.object(select_tests.subprocess, "run", return_value=mock.Mock(returncode=0)) as run, \
                    mock.patch("sys.stderr", new_callable=io.StringIO) as stderr:
                try:
                    result = select_tests.main(["ctest", directory])
                except SystemExit as error:
                    result = error.code
                return result, stderr.getvalue(), run

    def test_ctest_rejects_malformed_saved_registration_listings_without_running_tests(self):
        invalid = [
            ({}, "expected an object with a tests array"),
            ({"tests": None}, "expected an object with a tests array"),
            ({"tests": [None]}, "test entry 0 must be an object"),
            ({"tests": [{}]}, "test entry 0 must have a nonblank string name"),
            ({"tests": [{"name": "  "}]}, "test entry 0 must have a nonblank string name"),
        ]
        for listing, diagnostic in invalid:
            with self.subTest(listing=listing):
                result, stderr, run = self.run_saved_listing(listing, {"1": "alpha"})
                self.assertEqual(result, 2)
                self.assertIn("could not read the CTest test listing", stderr)
                self.assertIn(diagnostic, stderr)
                run.assert_not_called()

    def test_ctest_keeps_duplicate_display_names_in_valid_saved_listings(self):
        result, stderr, run = self.run_saved_listing(
            {"tests": [{"name": "shared"}, {"name": "shared"}]}, {"1": "shared", "2": "shared"})
        self.assertEqual(result, 0, stderr)
        run.assert_called_once()

    def test_full_ctest_fails_without_registered_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "CTestTestfile.cmake").touch()
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory],
                                    capture_output=True, text=True)
            self.assertIn("No tests were found", result.stderr)
            self.assertNotEqual(result.returncode, 0)

    def test_ctest_fails_if_saved_indices_match_no_registered_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(available "{Path(sys.executable).as_posix()}" --version)\n', encoding="utf-8")
            (root / "select.tests").write_text('{"2": "available"}\n', encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory],
                                    capture_output=True, text=True)
            self.assertIn("Run select again", result.stderr)
            self.assertNotEqual(result.returncode, 0)

    def test_empty_selection_can_succeed_with_registered_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(should_not_run "{Path(sys.executable).as_posix()}" -c "raise SystemExit(1)")\n',
                encoding="utf-8")
            for selection in ("{}\n", "0,0,0,\n"):
                (root / "select.tests").write_text(selection, encoding="utf-8")
                result = subprocess.run([sys.executable, str(TOOL), "ctest", directory],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rerun_failed_uses_only_previous_failures_in_the_saved_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(retry "{runner}" -c "raise SystemExit(1)")\n'
                f'add_test(unselected "{runner}" -c "raise SystemExit(1)")\n'
                f'add_test(previously_passed "{runner}" --version)\n'
                'set_tests_properties(previously_passed PROPERTIES FIXTURES_SETUP prior_fixture)\n'
                'set_tests_properties(unselected PROPERTIES FIXTURES_REQUIRED prior_fixture)\n',
                encoding="utf-8")
            history = subprocess.run(["ctest", "--test-dir", directory], capture_output=True, text=True)
            self.assertIn("2 tests failed out of 3", history.stdout)
            command = [sys.executable, str(TOOL), "ctest", directory, "--rerun-failed",
                       "-R", "^previously_passed$"]
            saved = root / "select.tests"
            saved.write_text('{"1": "retry", "3": "previously_passed"}\n', encoding="utf-8")
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"Start\s+1: retry")
            self.assertNotRegex(result.stdout, r"Start\s+\d+:\s+unselected")
            self.assertNotRegex(result.stdout, r"Start\s+\d+:\s+previously_passed")

            saved.write_text('{"3": "previously_passed"}\n', encoding="utf-8")
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotRegex(result.stdout, r"Start\s+\d+:")

    def test_rerun_failed_rejects_reordered_default_saved_registration(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            registrations = root / "CTestTestfile.cmake"
            retry = f'add_test(retry "{runner}" -c "raise SystemExit(1)")\n'
            stable = f'add_test(stable "{runner}" --version)\n'
            registrations.write_text(retry + stable, encoding="utf-8")
            saved = root / "select.tests"
            saved.write_text('{"2":"stable","1":"retry"}\n', encoding="utf-8")
            history = subprocess.run(["ctest", "--test-dir", directory], capture_output=True, text=True)
            self.assertEqual(history.returncode, 8, history.stdout + history.stderr)

            command = [sys.executable, str(TOOL), "ctest", directory, "--rerun-failed"]
            unchanged = subprocess.run(command, cwd=root, capture_output=True, text=True)
            self.assertEqual(unchanged.returncode, 8, unchanged.stdout + unchanged.stderr)
            self.assertRegex(unchanged.stdout, r"Start\s+1: retry")
            self.assertNotRegex(unchanged.stdout, r"Start\s+\d+: stable")

            registrations.write_text(stable + retry, encoding="utf-8")
            reordered = subprocess.run(command, cwd=root, capture_output=True, text=True)
            self.assertEqual(reordered.returncode, 2, reordered.stdout + reordered.stderr)
            self.assertIn("CTest registration changed. Run select again", reordered.stderr)
            self.assertNotRegex(reordered.stdout, r"Start\s+\d+:")

    def test_rerun_failed_keeps_preset_environment_and_ignores_preset_selection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            retry = "import os; print(os.environ.get('RERUN_PRESET_ENV')); raise SystemExit(1)"
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(retry "{runner}" -c "{retry}")\n'
                f'add_test(passed "{runner}" --version)\n'
                'set_tests_properties(retry PROPERTIES LABELS failing)\n'
                'set_tests_properties(passed PROPERTIES LABELS passing)\n',
                encoding="utf-8")
            presets = {
                "version": 2,
                "configurePresets": [{"name": "config", "generator": "Ninja", "binaryDir": "${sourceDir}"}],
                "testPresets": [
                    {"name": "filtered", "configurePreset": "config",
                     "environment": {"RERUN_PRESET_ENV": "preset reached retry"},
                     "output": {"outputOnFailure": True}, "filter": {"include": {"name": "^passed$"}}},
                    {"name": "union", "inherits": "filtered",
                     "filter": {"include": {"useUnion": True, "label": "passing"},
                                "exclude": {"name": "^retry$", "label": "failing"}}},
                ],
            }
            (root / "CMakePresets.json").write_text(json.dumps(presets), encoding="utf-8")
            (root / "select.tests").write_text('{"1": "retry"}\n', encoding="utf-8")
            for preset in (["--preset", "filtered"], ["--preset=union"]):
                with self.subTest(preset=preset):
                    history = subprocess.run(["ctest", "--test-dir", directory], capture_output=True, text=True)
                    self.assertIn("1 tests failed out of 2", history.stdout)
                    command = [sys.executable, str(TOOL), "ctest", directory, *preset, "--rerun-failed"]
                    result = subprocess.run(command, cwd=root, capture_output=True, text=True)
                    self.assertEqual(result.returncode, 8, result.stdout + result.stderr)
                    self.assertRegex(result.stdout, r"Start\s+1: retry")
                    self.assertNotRegex(result.stdout, r"Start\s+\d+: passed")
                    self.assertIn("preset reached retry", result.stdout)

    def test_ctest_rejects_changed_registration_under_preset_configuration(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            (root / "CTestTestfile.cmake").write_text(
                'if(CTEST_CONFIGURATION_TYPE STREQUAL "Release")\n'
                f'  add_test(release_only "{runner}" --version)\n'
                'endif()\n'
                f'add_test(retry "{runner}" -c "raise SystemExit(1)")\n'
                f'add_test(passed "{runner}" --version)\n',
                encoding="utf-8")
            presets = {
                "version": 2,
                "configurePresets": [{"name": "config", "generator": "Ninja", "binaryDir": "${sourceDir}"}],
                "testPresets": [{"name": "release", "configurePreset": "config", "configuration": "Release"}],
            }
            (root / "CMakePresets.json").write_text(json.dumps(presets), encoding="utf-8")
            (root / "select.tests").write_text('{"1": "retry"}\n', encoding="utf-8")

            history = subprocess.run(["ctest", "--test-dir", directory, "-C", "Release"],
                                     capture_output=True, text=True)
            self.assertRegex(history.stdout, r"Start\s+2: retry")
            self.assertEqual(history.returncode, 8, history.stdout + history.stderr)
            for configuration in (["--preset", "release"], ["-C", "Release"]):
                for run_options in ([], ["--rerun-failed"]):
                    with self.subTest(configuration=configuration, run_options=run_options):
                        command = [sys.executable, str(TOOL), "ctest", directory, *configuration, *run_options]
                        result = subprocess.run(command, cwd=root, capture_output=True, text=True)
                        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                        self.assertIn("CTest preset or configuration changes the saved test registration", result.stderr)
                        self.assertNotRegex(result.stdout, r"Start\s+\d+:")

    def test_rerun_failed_distinguishes_same_named_tests_in_separate_directories(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runner = Path(sys.executable).as_posix()
            (root / "CTestTestfile.cmake").write_text("subdirs(passes fails)\n", encoding="utf-8")
            for name, status in (("passes", 0), ("fails", 1)):
                subdir = root / name
                subdir.mkdir()
                (subdir / "CTestTestfile.cmake").write_text(
                    f'add_test(same "{runner}" -c "raise SystemExit({status})")\n', encoding="utf-8")

            history = subprocess.run(["ctest", "--test-dir", directory], capture_output=True, text=True)
            self.assertIn("1 tests failed out of 2", history.stdout)
            (root / "select.tests").write_text('{"1": "same"}\n', encoding="utf-8")
            command = [sys.executable, str(TOOL), "ctest", directory, "--rerun-failed"]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotRegex(result.stdout, r"Start\s+\d+:")

    def test_rerun_failed_runs_setup_and_cleanup_for_the_selected_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            python = Path(sys.executable).as_posix()
            scripts = {
                "setup": "from pathlib import Path; Path('ready').touch()",
                "retry": "from pathlib import Path; assert Path('ready').is_file(); "
                         "Path('retried').touch(); raise SystemExit(1)",
                "unselected": "from pathlib import Path; Path('unselected-ran').touch(); raise SystemExit(1)",
                "cleanup": "from pathlib import Path; Path('ready').unlink()",
            }
            tests = "".join(f'add_test({name} "{python}" -c {json.dumps(script)})\n'
                            for name, script in scripts.items())
            (root / "CTestTestfile.cmake").write_text(
                tests + 'set_tests_properties(setup PROPERTIES FIXTURES_SETUP probe)\n'
                'set_tests_properties(retry PROPERTIES FIXTURES_REQUIRED probe)\n'
                'set_tests_properties(cleanup PROPERTIES FIXTURES_CLEANUP probe)\n',
                encoding="utf-8")
            history = subprocess.run(["ctest", "--test-dir", directory], capture_output=True, text=True, timeout=15)
            self.assertIn("2 tests failed out of 4", history.stdout)
            (root / "retried").unlink()
            (root / "unselected-ran").unlink()
            self.assertFalse((root / "ready").exists())
            (root / "select.tests").write_text('{"1": "setup", "2": "retry", "4": "cleanup"}\n', encoding="utf-8")

            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory, "--rerun-failed"],
                                    capture_output=True, text=True, timeout=15)
            self.assertEqual(result.returncode, 8, result.stdout + result.stderr)
            self.assertIn("1 tests failed out of 3", result.stdout)
            self.assertTrue((root / "retried").is_file(), result.stdout + result.stderr)
            self.assertFalse((root / "ready").exists())
            self.assertFalse((root / "unselected-ran").exists())

    def test_legacy_nonempty_selection_must_be_regenerated(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(other "{Path(sys.executable).as_posix()}" --version)\n', encoding="utf-8")
            (root / "select.tests").write_text("0,0,0,1\n", encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory, "-N"],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("Run select again", result.stderr)

    def test_selection_past_the_registered_tests_must_be_regenerated(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(other "{Path(sys.executable).as_posix()}" --version)\n', encoding="utf-8")
            (root / "select.tests").write_text(json.dumps({"2": "wanted"}), encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory, "-N"],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("Run select again", result.stderr)

    def test_large_selection_is_passed_to_ctest_without_an_oversized_argument(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            count = 8000
            (root / "CTestTestfile.cmake").write_text(
                "".join(f'add_test(test_{i} "{Path(sys.executable).as_posix()}" --version)\n'
                        for i in range(1, count + 2)), encoding="utf-8")
            expected = {i: f"test_{i}" for i in range(1, count + 1)}
            (root / "select.tests").write_text(json.dumps(expected), encoding="utf-8-sig")
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory, "-N"],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(f"Total Tests: {count}", result.stdout)
            self.assertNotIn(f"test_{count + 1}", result.stdout)

            build = object.__new__(select_tests.Build)
            build.path = str(root)
            build.ctest = "ctest"
            build.source = str(root)
            graph = {"tests": {f"test_{i}": {} for i in range(1, count + 2)}}
            picked = set(graph["tests"]) - {f"test_{count + 1}"}
            with mock.patch.object(build, "leaves", return_value=[]), \
                    mock.patch.object(build, "outputs", return_value=[]):
                run, targets, total = select_tests.plan(build, graph, picked)
            self.assertEqual(run, expected)
            self.assertEqual(targets, [])
            self.assertEqual(total, count + 1)


class PlanTests(unittest.TestCase):
    def test_unresolved_selected_command_keeps_unselected_build_targets(self):
        build = mock.Mock()
        listed = [{"name": "selected"}, {"name": "other", "command": ["/build/tests/shared_tests"]}]
        build.tests.side_effect = [({}, listed), ({}, [listed[0]])]
        build.leaves.return_value = ["tests/shared_tests", "helper"]
        build.target.side_effect = lambda test: "tests/shared_tests" if test.get("command") else None
        graph = {"tests": {"selected": {}, "other": {}}}
        self.assertEqual(select_tests.plan(build, graph, {"selected"}), ({1: "selected"}, ["tests/shared_tests", "helper"], 2))

    def test_plan_empty_run_avoids_invoking_ctest(self):
        build = mock.Mock()
        build.tests.return_value = ({}, [{"name": "alpha", "command": ["/build/alpha_tests"]}])
        build.leaves.return_value = ["tests/alpha_tests"]
        build.target.side_effect = lambda t: "tests/alpha_tests"
        graph = {"tests": {"alpha": {}}}
        run, leaves, count = select_tests.plan(build, graph, set())
        self.assertEqual(run, {})
        self.assertEqual(leaves, [])
        self.assertEqual(count, 1)
        build.tests.assert_called_once_with()

    @unittest.skipUnless(shutil.which("ctest"), "needs ctest")
    def test_selection_of_only_disabled_tests_runs_nothing_and_succeeds(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "CTestTestfile.cmake").write_text(
                f'add_test(off "{Path(sys.executable).as_posix()}" --version)\n'
                'set_tests_properties(off PROPERTIES DISABLED TRUE)\n', encoding="utf-8")
            build = object.__new__(select_tests.Build)
            build.path = str(root)
            build.source = str(root)
            build.ctest = "ctest"
            with mock.patch.object(build, "leaves", return_value=[]):
                run, targets, total = select_tests.plan(build, {"tests": {"off": {}}}, {"off"})
            self.assertEqual((run, targets, total), ({}, [], 1))
            (root / "select.tests").write_text(select_tests.CTEST_INDEX_PREFIX + "\n", encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), "ctest", directory],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class MissingCommandTests(unittest.TestCase):
    def test_only_unambiguous_absolute_commands_in_reachable_files_are_recovered(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            active, stale = root / "active tests", root / "stale"
            active.mkdir()
            stale.mkdir()
            executable = (root / "tests/unit_tests").as_posix()
            helper = (root / "tests/helper_tests").as_posix()
            (root / "CTestTestfile.cmake").write_text('subdirs("active tests")\n', encoding="utf-8")
            (active / "CTestTestfile.cmake").write_text(
                f'add_test([=[absolute]=] "{executable}" "{helper}")\n'
                'add_test(relative tests/relative_tests)\n'
                'add_test(path unit_tests)\n'
                f'if(CONFIG)\nadd_test(ambiguous "{executable}")\nelse()\nadd_test(ambiguous "{helper}")\nendif()\n'
                f'add_test(existing "{executable}")\n'
                'subdirs("..")\n', encoding="utf-8")
            (stale / "CTestTestfile.cmake").write_text(f'add_test(stale "{executable}")\n', encoding="utf-8")
            names = ("absolute", "relative", "path", "ambiguous", "existing", "stale")
            listed = [{"name": name} for name in names]
            listed[4]["command"] = [helper]
            build = object.__new__(select_tests.Build)
            build.path = str(root)
            build.ctest = "ctest"
            with mock.patch.object(select_tests.subprocess, "run", return_value=mock.Mock(stdout=json.dumps({"tests": listed}))) as run:
                _, recovered = build.tests()
            self.assertEqual(run.call_args.kwargs["encoding"], "utf-8")
            commands = {test["name"]: test.get("command") for test in recovered}
            self.assertEqual(commands, {"absolute": [executable, helper], "relative": None, "path": None,
                                        "ambiguous": None, "existing": [helper], "stale": None})

    def test_looping_subdirectory_is_skipped_when_recovering_commands(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            loop = root / "first"
            (root / "nested").mkdir()
            (root / "CTestTestfile.cmake").write_text('subdirs("nested" "first")\n', encoding="utf-8")
            (root / "nested/CTestTestfile.cmake").write_text('add_test(kept "/bin/kept")\n', encoding="utf-8")
            build = object.__new__(select_tests.Build)
            original_resolve = Path.resolve

            def resolve(path):
                if path == loop:
                    raise RuntimeError("Symlink loop")
                return original_resolve(path)

            for directory, expected in ((root, {"kept": {("/bin/kept",)}}), (loop, {})):
                build.path = str(directory)
                with self.subTest(root=directory), mock.patch.object(Path, "resolve", autospec=True, side_effect=resolve) as resolving:
                    self.assertEqual(dict(build.test_commands({"kept"})), expected)
                    resolving.assert_any_call(loop)

    def test_real_looping_subdirectory_is_skipped_when_recovering_commands_where_supported(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "nested").mkdir()
            try:
                os.symlink("second", root / "first", target_is_directory=True)
                os.symlink("first", root / "second", target_is_directory=True)
            except NotImplementedError as error:
                self.skipTest(f"symbolic links are unavailable: {error}")
            except OSError as error:
                if os.name == "nt" and getattr(error, "winerror", None) == 1314:
                    self.skipTest(f"symbolic link privilege is unavailable: {error}")
                raise
            (root / "CTestTestfile.cmake").write_text('subdirs("nested" "first")\n', encoding="utf-8")
            (root / "nested/CTestTestfile.cmake").write_text('add_test(kept "/bin/kept")\n', encoding="utf-8")
            build = object.__new__(select_tests.Build)
            build.path = str(root)
            self.assertEqual(dict(build.test_commands({"kept"})), {"kept": {("/bin/kept",)}})
            build.path = str(root / "first")
            self.assertEqual(dict(build.test_commands({"kept"})), {})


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
        with mock.patch.object(select_tests.sys, "stdout", out), mock.patch.object(select_tests.sys, "stderr", err):
            try:
                select_tests.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class GraphClosureTests(unittest.TestCase):
    def test_dangling_targets_fail_instead_of_selecting_no_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            graph = {"tests": {"unit": {"target": "unit", "registered": ["CMakeLists.txt"],
                     "arguments": [], "sets": [], "requires": [], "depends": []}}, "closures": {}}
            path = root / "graph.json"
            path.write_text(json.dumps(graph), encoding="utf-8")
            changed = root / "changed.txt"
            changed.write_text("src/unit.cpp\n", encoding="utf-8")
            result = subprocess.run([sys.executable, str(Path(select_tests.__file__)), "explain", str(path), str(changed)],
                                    capture_output=True, encoding="utf-8", timeout=10)
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertIn("unit", result.stderr)
            self.assertIn("closure", result.stderr)
            self.assertNotIn("Traceback", result.stderr)

    def test_empty_closures_and_script_targets_remain_valid(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "graph.json"
            for target, closures in ((None, {}), ("unit", {"unit": []})):
                with self.subTest(target=target):
                    graph = {"tests": {"unit": {"target": target, "registered": [], "arguments": [],
                             "sets": [], "requires": [], "depends": []}}, "closures": closures}
                    path.write_text(json.dumps(graph), encoding="utf-8")
                    self.assertEqual(select_tests.load_graph(path), graph)
            path.write_text('{"tests": {}, "closures": {}}', encoding="utf-8")
            self.assertEqual(select_tests.load_graph(path), {"tests": {}, "closures": {}})


GRAPH = {
    "all": ("phony", ["app"]),
    "app": ("phony", ["app.exe"]),
    "app.exe": ("CXX_EXECUTABLE_LINKER", ["main.o", "dep.h"]),
    "main.o": ("CXX_COMPILER", []),
}


def fake_ninja(*args):
    if args[:2] == ("-t", "targets"):
        return "".join(f"{name}: {rule}\n" for name, (rule, _) in GRAPH.items())
    if args[:2] == ("-t", "query"):
        out = []
        for target in args[2:]:
            kind, inputs = GRAPH[target]
            out.append(f"{target}:\n  input: {kind}\n")
            out.extend(f"    {item}\n" for item in inputs)
            out.append("  outputs:\n")
        return "".join(out)
    raise AssertionError(args)


class FakeNinjaGraphTests(unittest.TestCase):
    def build(self):
        build = object.__new__(select_tests.Build)
        build.program, build.path, build.encoding = "ninja", ".", "utf-8"
        return build

    def test_query_reads_inputs_and_the_phony_flag(self):
        with mock.patch.object(select_tests.Build, "run", side_effect=fake_ninja):
            found = self.build().query(["app", "app.exe"])
        self.assertEqual(found["app"], {"inputs": ["app.exe"], "phony": True})
        self.assertEqual(found["app.exe"], {"inputs": ["main.o", "dep.h"], "phony": False})

    def test_walk_visits_every_input_reachable_from_the_roots(self):
        with mock.patch.object(select_tests.Build, "run", side_effect=fake_ninja):
            nodes = self.build().walk(["app"])
        self.assertEqual(sorted(nodes), ["app", "app.exe", "main.o"])
        self.assertEqual(nodes["main.o"]["inputs"], [])

    def test_leaves_stop_at_the_first_non_phony_target(self):
        with mock.patch.object(select_tests.Build, "run", side_effect=fake_ninja):
            leaves = self.build().leaves()
        self.assertEqual(leaves, ["app.exe"])

    def test_outputs_keeps_only_paths_ninja_knows_as_targets(self):
        with mock.patch.object(select_tests.Build, "run", side_effect=fake_ninja):
            kept = self.build().outputs(["app.exe", "missing.exe", "main.o"])
        self.assertEqual(kept, ["app.exe", "main.o"])


class PathHelperTests(unittest.TestCase):
    def test_escape_doubles_dollars_and_escapes_colons_and_spaces(self):
        self.assertEqual(select_tests.escape("a b:c$d"), "a$ b$:c$$d")

    def test_paths_yields_only_absolute_values_including_defines(self):
        absolute = os.path.abspath(os.path.join(os.sep, "tmp", "x"))
        embedded_equals = absolute + "=part"
        self.assertEqual(
            list(select_tests.paths(["-DX=" + absolute, "--tool=" + embedded_equals,
                                     "--tool=relative", "rel/x", absolute])),
            [absolute, embedded_equals, absolute],
        )

    def test_relative_returns_a_slash_separated_path_under_the_root(self):
        root = os.path.abspath(os.path.join(os.sep, "r"))
        path = os.path.join(root, "a", "b.cpp")
        self.assertEqual(select_tests.relative(path, root), "a/b.cpp")
        self.assertEqual(select_tests.relative(path, root + os.sep), "a/b.cpp")

    def test_inside_requires_a_path_below_the_root_with_a_separator(self):
        root = os.path.abspath(os.path.join(os.sep, "r"))
        self.assertTrue(select_tests.inside(os.path.join(root, "a"), root))
        self.assertFalse(select_tests.inside(root, root))
        self.assertFalse(select_tests.inside(root + "x", root))


if __name__ == "__main__":
    unittest.main(defaultTest=os.environ.get("ANYPS5_SELECT_TEST_CLASS"))
