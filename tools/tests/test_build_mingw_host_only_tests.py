import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_mingw_host_only_tests


class BuildMingwHostOnlyTestsTests(unittest.TestCase):
    def test_link_command_joins_fragments_and_tolerates_missing_link(self):
        target = {"link": {"commandFragments": [{"fragment": "a.o"}, {"fragment": "-lm"}]}}
        self.assertEqual(build_mingw_host_only_tests.link_command(target), "a.o -lm")
        self.assertEqual(build_mingw_host_only_tests.link_command({}), "")

    def test_is_libc_link_by_name_or_link_line(self):
        self.assertTrue(build_mingw_host_only_tests.is_libc_link("libc", {}))
        with_libc = {"link": {"commandFragments": [{"fragment": "/out/libc.prx"}]}}
        self.assertTrue(build_mingw_host_only_tests.is_libc_link("test", with_libc))
        without = {"link": {"commandFragments": [{"fragment": "/out/libfoo.a"}]}}
        self.assertFalse(build_mingw_host_only_tests.is_libc_link("test", without))

    def test_is_core_libs_test_source_matches_only_tests_folders(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            core_libs = Path(directory).resolve()
            in_tests = core_libs / "libX" / "tests" / "T.cpp"
            in_source = core_libs / "libX" / "src" / "S.cpp"
            self.assertTrue(build_mingw_host_only_tests.is_core_libs_test_source(in_tests, core_libs))
            self.assertFalse(build_mingw_host_only_tests.is_core_libs_test_source(in_source, core_libs))
            self.assertFalse(build_mingw_host_only_tests.is_core_libs_test_source(Path("/elsewhere/tests/x.cpp"), core_libs))

    def test_source_relative_path_inside_and_outside_root(self):
        root = Path("/repo")
        self.assertEqual(build_mingw_host_only_tests.source_relative_path(root, root / "core" / "a.cpp"), "core/a.cpp")
        self.assertIsNone(build_mingw_host_only_tests.source_relative_path(root, Path("/other/a.cpp")))

    def test_link_command_mentions_target_by_artifact_name_or_link_flag(self):
        target = {"name": "foo", "artifacts": [{"path": "out/libfoo.a"}]}
        self.assertTrue(build_mingw_host_only_tests.link_command_mentions_target("a.o out/libfoo.a", target))
        self.assertTrue(build_mingw_host_only_tests.link_command_mentions_target("a.o -lfoo", target))
        self.assertFalse(build_mingw_host_only_tests.link_command_mentions_target("a.o -lfoobar", target))
        self.assertFalse(build_mingw_host_only_tests.link_command_mentions_target("a.o -lbar", target))

class IsProductLibraryTests(unittest.TestCase):
    ROOT = Path("root")

    def target(self, source_dir, sources, kind="STATIC_LIBRARY"):
        return {"type": kind, "paths": {"source": source_dir}, "sources": sources}

    def test_non_library_targets_are_not_products(self):
        target = self.target("core/libs/prx/libX", [{"path": "core/libs/prx/libX/a.cpp"}], kind="EXECUTABLE")
        self.assertFalse(build_mingw_host_only_tests.is_product_library(target, self.ROOT))

    def test_libraries_outside_core_libs_are_not_products(self):
        target = self.target("tools/x", [{"path": "tools/x/a.cpp"}])
        self.assertFalse(build_mingw_host_only_tests.is_product_library(target, self.ROOT))

    def test_library_with_a_non_test_source_is_a_product(self):
        sources = [{"path": "core/libs/prx/libX/tests/t.cpp"}, {"path": "core/libs/prx/libX/a.cpp"}]
        for kind in ("STATIC_LIBRARY", "SHARED_LIBRARY", "MODULE_LIBRARY"):
            self.assertTrue(build_mingw_host_only_tests.is_product_library(self.target("core/libs/prx/libX", sources, kind), self.ROOT))

    def test_library_with_only_test_sources_is_not_a_product(self):
        target = self.target("core/libs/prx/libX", [{"path": "core/libs/prx/libX/tests/t.cpp"}])
        self.assertFalse(build_mingw_host_only_tests.is_product_library(target, self.ROOT))

    def test_library_with_only_generated_sources_depends_on_its_directory(self):
        generated = [{"path": "build/g.cpp", "isGenerated": True}]
        self.assertTrue(build_mingw_host_only_tests.is_product_library(self.target("core/libs/prx/libX", generated), self.ROOT))
        self.assertFalse(build_mingw_host_only_tests.is_product_library(self.target("core/libs/tests/helpers", generated), self.ROOT))

    def test_malformed_sources_are_refused(self):
        for sources in ("a.cpp", ["a.cpp"]):
            with self.assertRaisesRegex(ValueError, "invalid library sources"):
                build_mingw_host_only_tests.is_product_library(self.target("core/libs/prx/libX", sources), self.ROOT)


class TargetReachedSourcesTests(unittest.TestCase):
    ROOT = Path("root")

    def target(self, identifier="t", kind="EXECUTABLE", source_dir="core/libs/tests/x",
               sources=(), dependencies=(), fragments=(), artifacts=()):
        return {"id": identifier, "name": identifier, "type": kind, "paths": {"source": source_dir},
                "sources": list(sources), "dependencies": [{"id": dependency} for dependency in dependencies],
                "artifacts": [{"path": artifact} for artifact in artifacts],
                "link": {"commandFragments": [{"fragment": fragment} for fragment in fragments]}}

    def test_collects_original_sources_and_skips_generated_ones(self):
        target = self.target(sources=[{"path": "core/libs/tests/a.cpp"}, {"path": "build/g.cpp", "isGenerated": True}])
        self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, self.ROOT),
                         {"core/libs/tests/a.cpp"})

    def test_skips_a_source_outside_the_root(self):
        target = self.target(sources=[{"path": "/elsewhere/a.cpp"}])
        self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, self.ROOT), set())

    def write_sources(self, root, sources):
        for path, text in sources.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text, encoding="utf-8")

    def test_follows_included_sources_through_include_directories_and_nested_includes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            self.write_sources(root, {
                "core/libs/tests/SslContextLifetime.cpp": '#include "prx/libSceSsl/Export.cpp"\n',
                "core/libs/prx/libSceSsl/Export.cpp": '#include "Session.cpp"\n#include "Missing.cpp"\n',
                "core/libs/prx/libSceSsl/Session.cpp": "",
            })
            target = self.target(sources=[{"path": "core/libs/tests/SslContextLifetime.cpp", "compileGroupIndex": 0}])
            target["compileGroups"] = [{"includes": [{"path": (root / "core/libs").as_posix()}]}]
            self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, root),
                             {"core/libs/tests/SslContextLifetime.cpp", "core/libs/prx/libSceSsl/Export.cpp",
                              "core/libs/prx/libSceSsl/Session.cpp"})
            del target["compileGroups"]
            self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, root),
                             {"core/libs/tests/SslContextLifetime.cpp"})

    def test_ignores_commented_includes_and_sources_outside_the_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "root"
            self.write_sources(root, {
                "core/libs/tests/a.cpp": '/* #include "b.cpp" */\n// #include "b.cpp"\n#include "../../../../outside.cpp"\n',
                "core/libs/tests/b.cpp": "",
            })
            self.write_sources(root.parent, {"outside.cpp": ""})
            target = self.target(sources=[{"path": "core/libs/tests/a.cpp"}])
            self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, root),
                             {"core/libs/tests/a.cpp"})

    def test_walks_object_library_dependencies(self):
        object_library = self.target("obj", kind="OBJECT_LIBRARY", source_dir="core/libs/prx/libX",
                                     sources=[{"path": "core/libs/prx/libX/a.cpp"}])
        target = self.target(sources=[{"path": "core/libs/tests/t.cpp"}], dependencies=["obj"])
        self.assertEqual(
            build_mingw_host_only_tests.target_reached_sources(target, {"t": target, "obj": object_library}, self.ROOT),
            {"core/libs/tests/t.cpp", "core/libs/prx/libX/a.cpp"})

    def test_prunes_a_product_shared_library_unless_asked_for_it(self):
        shared = self.target("shared", kind="SHARED_LIBRARY", source_dir="core/libs/prx/libX",
                             sources=[{"path": "core/libs/prx/libX/a.cpp"}])
        target = self.target(dependencies=["shared"])
        targets = {"t": target, "shared": shared}
        self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, targets, self.ROOT), set())
        self.assertEqual(build_mingw_host_only_tests.target_reached_sources(target, targets, self.ROOT, True),
                         {"core/libs/prx/libX/a.cpp"})

    def test_does_not_walk_a_dependency_that_is_not_a_library(self):
        other = self.target("other", source_dir="core/libs/tests/other",
                            sources=[{"path": "core/libs/tests/other.cpp"}])
        target = self.target(dependencies=["other"])
        self.assertEqual(
            build_mingw_host_only_tests.target_reached_sources(target, {"t": target, "other": other}, self.ROOT),
            set())

    def test_an_unknown_dependency_is_refused(self):
        target = self.target(dependencies=["missing"])
        with self.assertRaisesRegex(ValueError, "unknown dependency target id"):
            build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, self.ROOT)

    def test_malformed_sources_are_refused(self):
        for sources in (["a.cpp"], [{"path": ""}]):
            target = self.target(sources=sources)
            with self.assertRaisesRegex(ValueError, "invalid target source"):
                build_mingw_host_only_tests.target_reached_sources(target, {"t": target}, self.ROOT)


class LinksProductLibraryTests(unittest.TestCase):
    ROOT = Path("root")

    def target(self, identifier, kind="EXECUTABLE", source_dir="core/libs/tests/x", sources=(),
               fragments=(), artifacts=(), name=None):
        return {"id": identifier, "name": name or identifier, "type": kind, "paths": {"source": source_dir},
                "sources": list(sources), "dependencies": [],
                "artifacts": [{"path": artifact} for artifact in artifacts],
                "link": {"commandFragments": [{"fragment": fragment} for fragment in fragments]}}

    def product(self, identifier="libX", kind="STATIC_LIBRARY"):
        return self.target(identifier, kind=kind, source_dir="core/libs/prx/libX",
                           sources=[{"path": "core/libs/prx/libX/a.cpp"}],
                           artifacts=[f"core/libs/prx/libX/lib{identifier}.a"])

    def test_a_guest_libc_link_is_a_product_link(self):
        for name, fragment in (("libc", None), ("probe", "out/core/libs/prox/libc.prx")):
            fragments = () if fragment is None else (fragment,)
            target = self.target("probe", name=name, fragments=fragments)
            with self.subTest(name=name):
                self.assertTrue(build_mingw_host_only_tests.links_product_library(target, {"probe": target}, self.ROOT))

    def test_a_product_library_reached_through_the_link_line_counts(self):
        product = self.product()
        target = self.target("probe", fragments=("out/core/libs/prx/libX/liblibX.a",))
        self.assertTrue(build_mingw_host_only_tests.links_product_library(
            target, {"probe": target, "libX": product}, self.ROOT))

    def test_a_library_built_only_from_test_sources_is_not_a_product(self):
        helper = self.target("helper", kind="STATIC_LIBRARY", source_dir="core/libs/tests/helpers",
                             sources=[{"path": "core/libs/tests/helpers/h.cpp"}],
                             artifacts=["core/libs/tests/helpers/libhelper.a"])
        target = self.target("probe", fragments=("out/core/libs/tests/helpers/libhelper.a",))
        self.assertFalse(build_mingw_host_only_tests.links_product_library(
            target, {"probe": target, "helper": helper}, self.ROOT))

    def test_an_executable_that_links_a_product_library_is_not_traversed(self):
        product = self.product()
        wrapper = self.target("wrapper", fragments=("out/core/libs/prx/libX/liblibX.a",),
                              artifacts=["out/wrapper.exe"])
        target = self.target("probe", fragments=("out/wrapper.exe",))
        self.assertEqual(wrapper["type"], "EXECUTABLE")
        self.assertFalse(build_mingw_host_only_tests.links_product_library(
            target, {"probe": target, "wrapper": wrapper, "libX": product}, self.ROOT))


class HostOnlyTestTargetsTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name).resolve()

    def tearDown(self):
        self.directory.cleanup()

    def target(self, name, kind="EXECUTABLE", source_dir="core/libs/prx/libX/tests",
               sources=("core/libs/prx/libX/tests/t.cpp",), fragments=(), artifacts=(), identifier=None):
        return {"id": identifier or name, "name": name, "type": kind, "paths": {"source": source_dir},
                "sources": [{"path": path} for path in sources], "dependencies": [],
                "artifacts": [{"path": artifact} for artifact in artifacts],
                "link": {"commandFragments": [{"fragment": fragment} for fragment in fragments]}}

    def product(self, name="libY"):
        return self.target(name, kind="STATIC_LIBRARY", source_dir="core/libs/prx/libY",
                           sources=("core/libs/prx/libY/a.cpp",),
                           artifacts=(f"core/libs/prx/libY/lib{name}.a",))

    def select(self, targets, changed_paths=None):
        return build_mingw_host_only_tests.host_only_test_targets(
            self.root, {target["id"]: target for target in targets}, changed_paths)

    def test_only_a_core_libs_test_executable_qualifies(self):
        targets = [self.target("good"),
                   self.target("library", kind="STATIC_LIBRARY"),
                   self.target("outside", source_dir="tools/x"),
                   self.target("no_test_source", sources=("core/libs/prx/libX/src/a.cpp",))]
        self.assertEqual(self.select(targets), ["good"])

    def test_the_fixture_root_is_already_resolved(self):
        self.assertEqual(self.root, self.root.resolve())

    def test_a_generated_source_is_not_a_test_source(self):
        target = self.target("generated", sources=())
        target["sources"] = [{"path": "core/libs/prx/libX/tests/generated.cpp", "isGenerated": True}]
        self.assertEqual(self.select([target]), [])

    def test_a_target_that_links_the_guest_libc_is_not_selected(self):
        self.assertEqual(self.select([self.target("probe", fragments=("libs/libc.prx",))]), [])
        self.assertEqual(self.select([self.target("libc")]), [])

    def test_a_product_library_link_disqualifies(self):
        self.assertEqual(self.select([self.target("probe", fragments=("out/core/libs/prx/libY/liblibY.a",)),
                                      self.product()]), [])

    def test_without_changed_paths_every_selected_target_is_returned(self):
        self.assertEqual(self.select([self.target("b"), self.target("a")], None), ["a", "b"])

    def test_a_broad_change_returns_every_selected_target(self):
        targets = [self.target("a"), self.target("b")]
        for path in ("CMakeLists.txt", ".gitmodules", "cmake/Platform.cmake",
                     "core/libs/prx/libX/include/Api.hpp", "core/libs/prx/libX/CMakeLists.txt"):
            with self.subTest(path=path):
                self.assertEqual(self.select(targets, [path]), ["a", "b"])

    def test_a_specific_change_selects_only_the_target_that_reaches_it(self):
        targets = [self.target("a", sources=("core/libs/prx/libX/tests/a.cpp",)),
                   self.target("b", sources=("core/libs/prx/libY/tests/b.cpp",))]
        self.assertEqual(self.select(targets, ["core/libs/prx/libY/tests/b.cpp"]), ["b"])

    def test_a_change_that_no_target_reaches_selects_nothing(self):
        self.assertEqual(self.select([self.target("a")], ["docs/notes.md"]), [])

    def test_names_are_sorted_case_folded_and_deduplicated(self):
        targets = [self.target("Beta", identifier="beta_one"), self.target("alpha"),
                   self.target("Beta", identifier="beta_two")]
        self.assertEqual(self.select(targets), ["alpha", "Beta"])

    def test_the_changed_path_selection_also_deduplicates(self):
        targets = [self.target("Beta", identifier="beta_one", sources=("core/libs/prx/libX/tests/a.cpp",)),
                   self.target("Beta", identifier="beta_two", sources=("core/libs/prx/libX/tests/a.cpp",))]
        self.assertEqual(self.select(targets, ["core/libs/prx/libX/tests/a.cpp"]), ["Beta"])


class TargetDocumentTests(unittest.TestCase):
    def test_minimal_and_full_targets_are_accepted(self):
        full = {"name": "t", "link": {"commandFragments": [{}]}, "artifacts": [{}], "sources": [{}]}
        self.assertIs(build_mingw_host_only_tests.target_document(full, "t.json"), full)
        self.assertEqual(build_mingw_host_only_tests.target_document({}, "t.json"), {})

    def test_invalid_fields_name_what_was_wrong(self):
        cases = (
            ([], "CMake target"),
            ({"name": 3}, "CMake target name"),
            ({"link": []}, "CMake target link"),
            ({"link": {"commandFragments": [1]}}, "CMake link command fragments"),
            ({"artifacts": {}}, "CMake target artifacts"),
            ({"sources": ["a"]}, "CMake target sources"),
        )
        for value, message in cases:
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, message):
                build_mingw_host_only_tests.target_document(value, "t.json")


class ObjectShapeTests(unittest.TestCase):
    def test_object_document_returns_a_dict_and_refuses_other_types(self):
        document = {"a": 1}
        self.assertIs(build_mingw_host_only_tests.object_document(document, "p.json", "thing"), document)
        for value in ([], "text", None, 3):
            with self.assertRaisesRegex(ValueError, r"p\.json: invalid thing \(expected an object\)"):
                build_mingw_host_only_tests.object_document(value, "p.json", "thing")

    def test_object_entries_requires_a_list_of_objects(self):
        entries = [{"a": 1}, {}]
        self.assertIs(build_mingw_host_only_tests.object_entries(entries, "p.json", "items"), entries)
        self.assertEqual(build_mingw_host_only_tests.object_entries([], "p.json", "items"), [])
        for value in ({}, "text", [1], [{}, None]):
            with self.assertRaisesRegex(ValueError, r"p\.json: invalid items \(expected a list of objects\)"):
                build_mingw_host_only_tests.object_entries(value, "p.json", "items")


class CmakeReplyTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.reply = self.root / ".cmake/api/v1/reply"
        self.reply.mkdir(parents=True)
        self.index = self.reply / "index-001.json"
        self.index.write_text('{"reply":{"codemodel-v2":{"jsonFile":"model.json"}}}', encoding="utf-8")

    def write_model(self, configurations):
        model = {"paths": {"source": str(self.root)}, "configurations": configurations}
        (self.reply / "model.json").write_text(json.dumps(model), encoding="utf-8")

    def test_reads_codemodel_from_a_client_query(self):
        codemodel = {"kind": "codemodel", "version": {"major": 2, "minor": 9}, "jsonFile": "model.json"}
        self.index.write_text(json.dumps({
            "objects": [{"kind": "cache", "version": {"major": 2}, "jsonFile": "cache.json"}, codemodel],
            "reply": {"client-vscode": {"query.json": {"responses": [codemodel]}}},
        }), encoding="utf-8")
        self.write_model([{"targets": []}])
        self.assertEqual(build_mingw_host_only_tests.read_reply(self.root), (self.root.resolve(), {}))

    def test_duplicate_index_fields_are_rejected(self):
        self.index.write_text('{"reply":{},"reply":{}}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, r"index-001\.json: duplicate JSON field"):
            build_mingw_host_only_tests.read_reply(self.root)

    def test_deeply_nested_index_has_a_controlled_diagnostic(self):
        depth = 1_000_000
        self.index.write_text("[" * depth + "]" * depth, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, r"index-001\.json: CMake reply is nested too deeply"):
            build_mingw_host_only_tests.read_reply(self.root)

    def test_error_reply_with_the_same_timestamp_takes_precedence(self):
        (self.reply / "error-001.json").write_text("{}", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "latest CMake generation failed"):
            build_mingw_host_only_tests.read_reply(self.root)

    def test_malformed_configurations_and_target_lists_are_diagnosed(self):
        for value, label in (({}, "configurations"), ([{"targets": {}}], "target references")):
            with self.subTest(value=value):
                self.write_model(value)
                with self.assertRaisesRegex(ValueError, f"invalid CMake {label}"):
                    build_mingw_host_only_tests.read_reply(self.root)

    def test_target_ids_must_be_distinct_nonempty_strings(self):
        (self.reply / "target.json").write_text("{}", encoding="utf-8")
        valid = {"id": "test", "jsonFile": "target.json"}
        for target, message in ((valid, "duplicate CMake target id"), (dict(valid, id=1), "invalid CMake target id")):
            with self.subTest(target=target):
                self.write_model([{"targets": [valid, target]}])
                with self.assertRaisesRegex(ValueError, message):
                    build_mingw_host_only_tests.read_reply(self.root)


if __name__ == "__main__":
    unittest.main()
