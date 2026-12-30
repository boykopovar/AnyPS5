import re
import unittest
from fnmatch import fnmatchcase
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
PORTABILITY = ".github/workflows/emscripten-libraries.yml"
WORKFLOWS = (".github/workflows/release.yml", PORTABILITY)
CLONE = re.compile(r"git clone --depth 1 --branch (\S+) https://github.com/emscripten-core/emsdk\.git")
INSTALL = re.compile(r'"\$RUNNER_TEMP/emsdk/emsdk" (install|activate) (\S+)')
RELEASE = re.compile(r"^\d+\.\d+\.\d+$")


class EmsdkPinTests(unittest.TestCase):
    def workflow(self, name):
        return (REPOSITORY / name).read_text(encoding="utf-8")

    def clone_version(self, text):
        match = CLONE.search(text)
        self.assertIsNotNone(match)
        return match.group(1)

    def assert_pinned_workflow(self, text):
        clone = self.clone_version(text)
        self.assertRegex(clone, RELEASE)
        self.assertEqual(INSTALL.findall(text), [("install", clone), ("activate", clone)])

    def test_every_emsdk_clone_is_a_release_tag(self):
        for name in WORKFLOWS:
            with self.subTest(workflow=name):
                self.assertEqual(len(CLONE.findall(self.workflow(name))), 1)

    def test_each_job_installs_and_activates_the_version_it_clones(self):
        for name in WORKFLOWS:
            with self.subTest(workflow=name):
                self.assert_pinned_workflow(self.workflow(name))

    def test_invalid_release_and_setup_order_are_rejected(self):
        for name in WORKFLOWS:
            text = self.workflow(name)
            version = self.clone_version(text)
            install = f'"$RUNNER_TEMP/emsdk/emsdk" install {version}'
            activate = f'"$RUNNER_TEMP/emsdk/emsdk" activate {version}'
            reordered = re.sub(
                re.escape(install) + r"(\r?\n[ \t]*)" + re.escape(activate),
                lambda match: activate + match.group(1) + install,
                text,
                count=1,
            )
            self.assertNotEqual(reordered, text)
            mutations = {
                "latest instead of a release tag": text.replace(version, "latest"),
                "repeated install without activation": text.replace(activate, install, 1),
                "activation before installation": reordered,
            }
            for mutation, changed in mutations.items():
                with self.subTest(workflow=name, mutation=mutation):
                    with self.assertRaises(AssertionError):
                        self.assert_pinned_workflow(changed)

    def test_the_release_and_the_portability_job_use_the_same_version(self):
        clones = {name: self.clone_version(self.workflow(name)) for name in WORKFLOWS}
        self.assertEqual(len(set(clones.values())), 1, clones)


class PortabilityPathTests(unittest.TestCase):
    def setUp(self):
        workflow = (REPOSITORY / PORTABILITY).read_text(encoding="utf-8")
        self.pull_request, self.push = workflow.split("\n  push:\n", 1)
        self.patterns = re.findall(r"^      - (\S+)$", self.pull_request, re.M)

    def matches(self, path):
        included = False
        for entry in self.patterns:
            pattern = entry.strip("'\"")
            if fnmatchcase(path, pattern.removeprefix("!")):
                included = not pattern.startswith("!")
        return included

    def test_push_reuses_pull_request_paths(self):
        anchor = re.search(r"pull_request:\s+paths: &(\w+)", self.pull_request)
        self.assertIsNotNone(anchor)
        self.assertIn(f"    paths: *{anchor[1]}\n", self.push)

    def test_portability_paths_cover_cmake_sources(self):
        cmake = REPOSITORY / "core/libs/tests/emscripten/CMakeLists.txt"
        text = cmake.read_text(encoding="utf-8").replace("${libs}", "../..")
        sources = re.findall(r'[^()\s"]+\.cpp\b', text)
        self.assertTrue(sources)
        for source in sources:
            path = (cmake.parent / source).resolve().relative_to(REPOSITORY).as_posix()
            self.assertTrue(self.matches(path), path)

    def test_portability_paths_cover_shared_inputs(self):
        for path in (PORTABILITY, "core/libs/SceTypes.hpp", "core/libs/prx/libSceJxr/Factory.hpp",
                     "core/libs/CMakeLists.txt", "core/libs/tests/emscripten/CMakeLists.txt"):
            self.assertTrue(self.matches(path), path)

    def test_portability_paths_skip_unrelated_sources(self):
        for path in ("core/libs/prx/libSceJxr/Export.cpp", "core/libs/tests/GuestJxrBitIo.cpp"):
            self.assertFalse(self.matches(path), path)

    def test_portability_paths_run_for_mixed_changes(self):
        changes = ("core/libs/prx/libSceJxr/Export.cpp", "core/libs/SceTypes.hpp")
        self.assertTrue(any(self.matches(path) for path in changes))


if __name__ == "__main__":
    unittest.main()
