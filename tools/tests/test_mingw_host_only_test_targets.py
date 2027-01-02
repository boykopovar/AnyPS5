import contextlib
import io
import json
import os
import subprocess
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_mingw_host_only_tests


class HostOnlyTargets(unittest.TestCase):
    def test_large_host_target_set_is_built_in_bounded_batches(self):
        selected = [f"host_test_{i:05d}_" + "x" * 40 for i in range(1000)]
        with mock.patch.object(build_mingw_host_only_tests, "read_reply", return_value=(Path("."), {})), \
                mock.patch.object(build_mingw_host_only_tests, "host_only_test_targets", return_value=selected), \
                mock.patch.object(build_mingw_host_only_tests.subprocess, "run") as run, \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(build_mingw_host_only_tests.main(["build"]), 0)
        batches = [call.args[0][6:] for call in run.call_args_list]
        self.assertGreater(len(batches), 1)
        self.assertEqual([target for batch in batches for target in batch], selected)
        self.assertTrue(all(len(subprocess.list2cmdline(call.args[0])) < 30000 for call in run.call_args_list))

    def test_failed_host_target_batch_stops_later_builds(self):
        selected = [f"host_test_{i:05d}_" + "x" * 40 for i in range(1000)]
        with mock.patch.object(build_mingw_host_only_tests, "read_reply", return_value=(Path("."), {})), \
                mock.patch.object(build_mingw_host_only_tests, "host_only_test_targets", return_value=selected), \
                mock.patch.object(build_mingw_host_only_tests.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "cmake")) as run, \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(build_mingw_host_only_tests.main(["build"]), 1)
        self.assertEqual(run.call_count, 1)

    def target(self, name, target_type="EXECUTABLE", source="core/libs/tests/HostOnly.cpp", dependencies=(), fragment=""):
        return {
            "artifacts": [{"path": f"tests/{name}.exe"}],
            "dependencies": [{"id": dependency} for dependency in dependencies],
            "id": name,
            "link": {"commandFragments": [{"fragment": fragment}] if fragment else []},
            "name": name,
            "paths": {"build": "core/libs", "source": "core/libs"},
            "sources": [{"path": source}],
            "type": target_type,
        }

    def fixture(self, targets):
        directory = Path(self.temporary.name)
        reply = directory / "build" / ".cmake" / "api" / "v1" / "reply"
        reply.mkdir(parents=True)
        entries = []
        for target in targets:
            filename = f"target-{target['name']}.json"
            (reply / filename).write_text(json.dumps(target), encoding="utf-8")
            entries.append({"id": target["id"], "jsonFile": filename, "name": target["name"]})
        model = {"configurations": [{"targets": entries}], "paths": {"source": str(directory)}}
        (reply / "codemodel.json").write_text(json.dumps(model), encoding="utf-8")
        index = {"reply": {"codemodel-v2": {"jsonFile": "codemodel.json"}}}
        (reply / "index-0001.json").write_text(json.dumps(index), encoding="utf-8")
        return directory / "build"

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.temporary.cleanup()

    def test_a_target_names_the_folders_that_lead_to_it(self):
        build = self.fixture([self.target("host_tests")])
        path = build / ".cmake/api/v1/reply/codemodel.json"
        model = json.loads(path.read_text(encoding="utf-8"))
        model["configurations"][0]["targets"][0]["directoryIndex"] = 2
        model["configurations"][0]["directories"] = [{"source": "."}, {"source": "core/libs", "parentIndex": 0}, {"source": "3rdparty/one", "parentIndex": 1}]
        path.write_text(json.dumps(model), encoding="utf-8")
        _, targets = build_mingw_host_only_tests.read_reply(build)
        self.assertEqual([target["folders"] for target in targets.values()], [["3rdparty/one", "core/libs", "."]])

    def test_selects_current_reply_even_if_an_old_index_has_a_later_mtime(self):
        build = self.fixture([self.target("host_tests")])
        reply = build / ".cmake/api/v1/reply"
        stale = reply / "index-0000.json"
        stale.write_text("{}", encoding="utf-8")
        os.utime(reply / "index-0001.json", (10, 10))
        os.utime(stale, (20, 20))
        _, targets = build_mingw_host_only_tests.read_reply(build)
        self.assertIn("host_tests", targets)

    def test_newer_error_index_prevents_using_previous_configuration(self):
        build = self.fixture([self.target("host_tests")])
        reply = build / ".cmake/api/v1/reply"
        (reply / "error-0000.json").write_text("{}", encoding="utf-8")
        _, targets = build_mingw_host_only_tests.read_reply(build)
        self.assertIn("host_tests", targets)
        (reply / "error-0002.json").write_text("{}", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "error-0002.json"):
            build_mingw_host_only_tests.read_reply(build)

    def test_selects_core_libs_test_executables_without_guest_libc(self):
        host = self.target("host_tests")
        guest = self.target("guest_tests", dependencies=("libc-id",),
                             fragment="C:/build/core/libs/prx/libc/libc.dll.a")
        libc = self.target("libc", target_type="SHARED_LIBRARY")
        libc["id"] = "libc-id"
        other = self.target("outside_tests", source="core/relinker/tests/Outside.cpp")
        utility = self.target("not_a_test", source="core/libs/nid/src/main.cpp")
        build_dir = self.fixture([host, guest, libc, other, utility])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), ["host_tests"])

    def test_excludes_mingw_libc_import_library_from_host_only_targets(self):
        guest = self.target("guest_mktime_tests", source="core/libs/tests/GuestMktime.cpp",
                            fragment="C:/build/core/libs/libs/implib/liblibc.dll.a")
        source_root = Path(self.temporary.name).resolve()
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, {guest["id"]: guest}), [])

    def test_shared_link_command_is_classified_once_per_selection(self):
        root = Path(self.temporary.name).resolve()
        first = self.target("first", source="core/libs/tests/First.cpp", fragment="-lfont")
        second = self.target("second", source="core/libs/tests/Second.cpp", fragment="-lfont")
        targets = {target["id"]: target for target in (first, second)}
        selector = build_mingw_host_only_tests
        with mock.patch.object(selector, "links_product_library", wraps=selector.links_product_library) as classify:
            self.assertEqual(selector.host_only_test_targets(root, targets, ["core/libs/tests/Second.cpp"]), ["second"])
            self.assertEqual(classify.call_count, 1)
            targets["font"] = self.target("font", target_type="STATIC_LIBRARY", source="core/libs/src/Font.cpp")
            self.assertEqual(selector.host_only_test_targets(root, targets), [])
            self.assertEqual(classify.call_count, 2)

    def test_tests_folder_above_the_checkout_does_not_select_a_non_test_executable(self):
        source_root = (Path(self.temporary.name) / "tests" / "repo").resolve()
        utility = self.target("not_a_test", source="core/libs/nid/src/main.cpp")
        host = self.target("host_tests")
        targets = {item["id"]: item for item in (utility, host)}
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), ["host_tests"])

    def test_libc_link_does_not_accept_similarly_named_libraries(self):
        for fragment in ("/build/notliblibc.dll.a", "/build/liblibc.dll.a.extra", "/build/liblibc.prx"):
            with self.subTest(fragment=fragment):
                target = self.target("host_tests", fragment=fragment)
                self.assertFalse(build_mingw_host_only_tests.links_guest_libc(target))

    def test_excludes_a_transitive_guest_libc_dependency(self):
        helper = self.target("guest_helper", target_type="STATIC_LIBRARY", source="core/libs/tests/GuestHelper.cpp",
                             dependencies=("libc-id",))
        guest = self.target("guest_tests", dependencies=("helper-id",),
                             fragment="C:/build/core/libs/prx/libc/libc.dll.a")
        libc = self.target("libc", target_type="SHARED_LIBRARY")
        helper["id"] = "helper-id"
        libc["id"] = "libc-id"
        build_dir = self.fixture([guest, helper, libc])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), [])

    def test_excludes_a_direct_libc_link_but_ignores_the_full_libraries_build_target(self):
        direct_file = self.target("direct_file_tests", fragment="/build/libs/libc.prx")
        all_libraries = self.target("all_libraries_tests", dependencies=("libs-id",))
        libraries = self.target("libs", target_type="UTILITY")
        libraries["id"] = "libs-id"
        build_dir = self.fixture([direct_file, all_libraries, libraries])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), ["all_libraries_tests"])

    def test_selects_host_test_linking_root_declared_native_helper(self):
        helper = self.target("host_thread_local_test_library", target_type="SHARED_LIBRARY",
                             source="core/libs/tests/HostThreadLocalLibrary.cpp")
        helper["artifacts"] = [{"path": "core/libs/libhost_thread_local_test_library.dll.a"}]
        helper["id"] = "helper-id"
        host = self.target("host_thread_local_tests", dependencies=("helper-id",),
                           source="core/libs/tests/HostThreadLocal.cpp",
                           fragment="/build/core/libs/libhost_thread_local_test_library.dll.a")
        build_dir = self.fixture([helper, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["host_thread_local_tests"],
        )

    def test_selects_host_test_linking_nested_test_directory_helper(self):
        helper = self.target("nested_helper", target_type="STATIC_LIBRARY",
                             source="core/libs/prx/custom/tests/NestedHelper.cpp")
        helper["paths"]["source"] = "core/libs/prx/custom"
        helper["artifacts"] = [{"path": "core/libs/prx/custom/libnested_helper.a"}]
        helper["id"] = "nested-helper-id"
        host = self.target("nested_helper_tests", dependencies=("nested-helper-id",),
                           source="core/libs/tests/NestedTests.cpp",
                           fragment="/build/core/libs/prx/custom/libnested_helper.a")
        build_dir = self.fixture([helper, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["nested_helper_tests"],
        )

    def test_excludes_library_with_mixed_test_and_product_sources(self):
        mixed = self.target("mixed_lib", target_type="STATIC_LIBRARY",
                            source="core/libs/tests/Helper.cpp")
        mixed["sources"].append({"path": "core/libs/src/Product.cpp"})
        mixed["artifacts"] = [{"path": "core/libs/libmixed_lib.a"}]
        mixed["id"] = "mixed-id"
        host = self.target("mixed_dependent_tests", dependencies=("mixed-id",),
                           source="core/libs/tests/HostOnly.cpp",
                           fragment="/build/core/libs/libmixed_lib.a")
        build_dir = self.fixture([mixed, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            [],
        )

    def test_excludes_host_test_when_helper_transitively_links_product_library(self):
        product = self.target("product_lib", target_type="STATIC_LIBRARY",
                              source="core/libs/utility/src/Utility.cpp")
        product["paths"]["source"] = "core/libs/utility"
        product["artifacts"] = [{"path": "core/libs/utility/libproduct_lib.a"}]
        product["id"] = "product-id"
        helper = self.target("test_helper", target_type="SHARED_LIBRARY",
                             source="core/libs/tests/Helper.cpp",
                             fragment="/build/core/libs/utility/libproduct_lib.a")
        helper["artifacts"] = [{"path": "core/libs/tests/libtest_helper.dll.a"}]
        helper["id"] = "helper-id"
        host = self.target("host_tests", dependencies=("helper-id",),
                           source="core/libs/tests/HostOnly.cpp",
                           fragment="/build/core/libs/tests/libtest_helper.dll.a")
        build_dir = self.fixture([product, helper, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            [],
        )

    def test_excludes_host_test_when_helper_links_guest_libc_without_libc_target(self):
        helper = self.target("test_helper", target_type="SHARED_LIBRARY",
                             source="core/libs/tests/Helper.cpp",
                             fragment="C:/build/core/libs/prx/libc/libc.dll.a")
        helper["artifacts"] = [{"path": "core/libs/tests/libtest_helper.dll.a"}]
        helper["id"] = "helper-id"
        host = self.target("host_tests", dependencies=("helper-id",),
                           source="core/libs/tests/HostOnly.cpp",
                           fragment="/build/core/libs/tests/libtest_helper.dll.a")
        build_dir = self.fixture([helper, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            [],
        )

    def test_ignores_helper_order_only_dependency_on_product_target(self):
        product = self.target("product_lib", target_type="STATIC_LIBRARY",
                              source="core/libs/utility/src/Utility.cpp")
        product["paths"]["source"] = "core/libs/utility"
        product["artifacts"] = [{"path": "core/libs/utility/libproduct_lib.a"}]
        product["id"] = "product-id"
        helper = self.target("test_helper", target_type="SHARED_LIBRARY",
                             source="core/libs/tests/Helper.cpp",
                             dependencies=("product-id",))
        helper["artifacts"] = [{"path": "core/libs/tests/libtest_helper.dll.a"}]
        helper["id"] = "helper-id"
        host = self.target("host_tests", dependencies=("helper-id",),
                           source="core/libs/tests/HostOnly.cpp",
                           fragment="/build/core/libs/tests/libtest_helper.dll.a")
        build_dir = self.fixture([product, helper, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["host_tests"],
        )

    def test_safely_handles_finite_helper_link_cycle(self):
        helper_a = self.target("helper_a", target_type="SHARED_LIBRARY",
                               source="core/libs/tests/HelperA.cpp",
                               fragment="/build/core/libs/tests/libhelper_b.dll.a")
        helper_a["artifacts"] = [{"path": "core/libs/tests/libhelper_a.dll.a"}]
        helper_a["id"] = "helper-a-id"
        helper_b = self.target("helper_b", target_type="SHARED_LIBRARY",
                               source="core/libs/tests/HelperB.cpp",
                               fragment="/build/core/libs/tests/libhelper_a.dll.a")
        helper_b["artifacts"] = [{"path": "core/libs/tests/libhelper_b.dll.a"}]
        helper_b["id"] = "helper-b-id"
        host = self.target("cycle_tests", dependencies=("helper-a-id",),
                           source="core/libs/tests/HostOnly.cpp",
                           fragment="/build/core/libs/tests/libhelper_a.dll.a")
        build_dir = self.fixture([helper_a, helper_b, host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["cycle_tests"],
        )

    def test_falls_back_to_declaration_directory_when_library_has_no_sources(self):
        test_dir_lib = self.target("test_dir_lib", target_type="STATIC_LIBRARY")
        test_dir_lib["paths"]["source"] = "core/libs/tests"
        test_dir_lib["sources"] = []
        test_dir_lib["artifacts"] = [{"path": "core/libs/tests/libtest_dir_lib.a"}]
        test_dir_lib["id"] = "test-dir-lib-id"
        parent_dir_lib = self.target("parent_dir_lib", target_type="STATIC_LIBRARY")
        parent_dir_lib["paths"]["source"] = "core/libs"
        parent_dir_lib["sources"] = []
        parent_dir_lib["artifacts"] = [{"path": "core/libs/libparent_dir_lib.a"}]
        parent_dir_lib["id"] = "parent-dir-lib-id"
        host_ok = self.target("host_ok", dependencies=("test-dir-lib-id",),
                              source="core/libs/tests/HostOnly.cpp",
                              fragment="/build/core/libs/tests/libtest_dir_lib.a")
        host_excluded = self.target("host_excluded", dependencies=("parent-dir-lib-id",),
                                    source="core/libs/tests/HostOnly.cpp",
                                    fragment="/build/core/libs/libparent_dir_lib.a")
        build_dir = self.fixture([test_dir_lib, parent_dir_lib, host_ok, host_excluded])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["host_ok"],
        )

    def test_excludes_product_library_dependencies_but_keeps_test_helpers(self):
        product = self.target("product_lib", target_type="STATIC_LIBRARY", source="core/libs/utility/src/Utility.cpp")
        product["artifacts"] = [{"path": "core/libs/utility/libproduct_lib.a"}]
        product["id"] = "product-id"
        production_dependent = self.target("production_dependent", dependencies=("product-id",),
                                            fragment="/build/core/libs/utility/libproduct_lib.a")
        helper = self.target("test_helper", target_type="STATIC_LIBRARY", source="core/libs/tests/GuestHelper.cpp")
        helper["paths"]["source"] = "core/libs/tests"
        helper["id"] = "helper-id"
        helper_dependent = self.target("helper_dependent", dependencies=("helper-id",), source="core/libs/tests/HostOnly.cpp")
        external = self.target("external", target_type="STATIC_LIBRARY", source="3rdparty/sdl/src/SDL.cpp")
        external["paths"]["source"] = "3rdparty/sdl/src"
        external["id"] = "external-id"
        external_dependent = self.target("external_dependent", dependencies=("external-id",))
        build_dir = self.fixture([product, production_dependent, helper, helper_dependent, external, external_dependent])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), ["external_dependent", "helper_dependent"])

    def test_ignores_build_order_dependencies_that_are_not_linked(self):
        host = self.target(
            "guest_sigvec_modules_tests",
            dependencies=("libc-id", "kernel-id", "internal-id", "patcher-id"),
        )
        libc = self.target("libc", target_type="SHARED_LIBRARY", source="core/libs/libc/src/libc.cpp")
        kernel = self.target("libkernel", target_type="SHARED_LIBRARY", source="core/libs/libkernel/src/kernel.cpp")
        internal = self.target("libSceLibcInternal", target_type="SHARED_LIBRARY", source="core/libs/internal/src/internal.cpp")
        patcher = self.target("nid_patcher", target_type="STATIC_LIBRARY", source="core/libs/nid_patcher/src/patcher.cpp")
        libc["id"], kernel["id"], internal["id"], patcher["id"] = "libc-id", "kernel-id", "internal-id", "patcher-id"
        build_dir = self.fixture([host, libc, kernel, internal, patcher])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets),
            ["guest_sigvec_modules_tests"],
        )

    def test_selects_host_tests_when_transitive_dependency_source_changes(self):
        host_a = self.target("host_a", dependencies=("static_helper",))
        host_b = self.target("host_b", dependencies=("static_helper",))
        unrelated = self.target("unrelated", dependencies=("unrelated_helper",), source="core/libs/tests/Unrelated.cpp")
        static_helper = self.target(
            "static_helper",
            target_type="STATIC_LIBRARY",
            source="core/libs/tests/StaticHelper.cpp",
            dependencies=("object_helper",),
        )
        static_helper["paths"]["source"] = "core/libs/tests"
        helper_order = self.target(
            "helper_order",
            target_type="UTILITY",
            source="core/libs/tests/BuildInput.txt",
            dependencies=("object_helper",),
        )
        object_helper = self.target(
            "object_helper",
            target_type="OBJECT_LIBRARY",
            source="core/libs/src/Helper.cpp",
        )
        unrelated_helper = self.target(
            "unrelated_helper",
            target_type="STATIC_LIBRARY",
            source="core/libs/tests/UnrelatedHelper.cpp",
        )
        unrelated_helper["paths"]["source"] = "core/libs/tests"
        build_dir = self.fixture([host_a, host_b, unrelated, static_helper, helper_order, object_helper, unrelated_helper])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/src/Helper.cpp"]
            ),
            ["host_a", "host_b"],
        )
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/tests/StaticHelper.cpp"]
            ),
            ["host_a", "host_b"],
        )
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/tests/UnrelatedHelper.cpp"]
            ),
            ["unrelated"],
        )

    def test_ignores_order_only_product_and_utility_sources(self):
        for kind in ("UTILITY", "SHARED_LIBRARY", "MODULE_LIBRARY"):
            with self.subTest(kind=kind):
                host = self.target("host_tests", dependencies=("order",))
                order = self.target("order", target_type=kind, source="core/libs/prx/libkernel/Source.cpp",
                                    dependencies=("hidden",))
                hidden = self.target("hidden", target_type="OBJECT_LIBRARY", source="core/libs/src/Hidden.cpp")
                root = Path(self.temporary.name).resolve()
                targets = {item["id"]: item for item in (host, order, hidden)}
                for changed in ("core/libs/prx/libkernel/Source.cpp", "core/libs/src/Hidden.cpp"):
                    self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(root, targets, [changed]), [])
                self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(
                    root, targets, ["core/libs/tests/HostOnly.cpp"]), ["host_tests"])

    def test_interface_sources_are_reached_and_invalid_source_paths_are_controlled(self):
        host = self.target("host_tests", dependencies=("helper",))
        helper = self.target("helper", target_type="INTERFACE_LIBRARY", source="core/libs/tests/Interface.cpp")
        helper["paths"]["source"] = "core/libs/tests"
        root = Path(self.temporary.name).resolve()
        targets = {item["id"]: item for item in (host, helper)}
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(
            root, targets, ["core/libs/tests/Interface.cpp"]), ["host_tests"])
        for entry in ({}, {"path": None}, {"path": []}, {"path": ""}, None):
            with self.subTest(entry=entry):
                helper["sources"] = [entry]
                with self.assertRaisesRegex(ValueError, "source"):
                    build_mingw_host_only_tests.host_only_test_targets(root, targets, ["core/libs/tests/Interface.cpp"])

    def test_dependency_cycle_terminates(self):
        host = self.target("cyclic_tests", dependencies=("cycle_a",))
        cycle_a = self.target(
            "cycle_a",
            target_type="STATIC_LIBRARY",
            source="core/libs/tests/CycleA.cpp",
            dependencies=("cycle_b",),
        )
        cycle_a["paths"]["source"] = "core/libs/tests"
        cycle_b = self.target(
            "cycle_b",
            target_type="OBJECT_LIBRARY",
            source="core/libs/src/CycleB.cpp",
            dependencies=("cycle_a",),
        )
        build_dir = self.fixture([host, cycle_a, cycle_b])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/src/CycleB.cpp"]
            ),
            ["cyclic_tests"],
        )

    def test_fails_when_target_dependency_is_missing(self):
        host = self.target("host_tests", dependencies=("missing_id",))
        build_dir = self.fixture([host])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        with self.assertRaisesRegex(ValueError, "missing_id"):
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/tests/HostOnly.cpp"]
            )

    def test_invalid_dependency_entries_raise_controlled_errors(self):
        source_root = Path(self.temporary.name).resolve()
        for dependencies in (None, "helper", [None], ["helper"], [{"id": ["helper"]}], [{}]):
            with self.subTest(dependencies=dependencies):
                host = self.target("host_tests")
                host["dependencies"] = dependencies
                with self.assertRaisesRegex(ValueError, "dependency"):
                    build_mingw_host_only_tests.host_only_test_targets(
                        source_root, {"host_tests": host}, ["core/libs/tests/HostOnly.cpp"]
                    )

    def test_selects_only_changed_host_test_sources(self):
        first = self.target("first_tests")
        second = self.target("second_tests", source="core/libs/tests/Second.cpp")
        build_dir = self.fixture([first, second])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        selected = build_mingw_host_only_tests.host_only_test_targets(
            source_root, targets, ["core/libs/tests/Second.cpp"]
        )
        self.assertEqual(selected, ["second_tests"])

    def test_list_only_reads_git_nul_delimited_paths(self):
        source = "core/libs/tests/Café.cpp"
        build = self.fixture([self.target("host_tests", source=source)])
        changed = Path(self.temporary.name) / "changed.txt"
        changed.write_bytes(("docs/file.md\0" + source + "\0").encode("utf-8"))
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(build_mingw_host_only_tests.main([str(build), str(changed), "--list-only"]), 0)
        self.assertIn("host_tests", output.getvalue().splitlines())

    def test_list_only_reads_the_first_changed_path_after_a_bom(self):
        build = self.fixture([self.target("host_tests")])
        changed = Path(self.temporary.name) / "changed.txt"
        changed.write_bytes(b"\xef\xbb\xbfcore/libs/tests/HostOnly.cpp\r\n")
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(build_mingw_host_only_tests.main([str(build), str(changed), "--list-only"]), 0)
        self.assertIn("host_tests", output.getvalue().splitlines())

    def test_cmake_or_header_changes_check_all_host_targets(self):
        first = self.target("first_tests")
        second = self.target("second_tests", source="core/libs/tests/Second.cpp")
        build_dir = self.fixture([first, second])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/CMakeLists.txt"]
            ),
            ["first_tests", "second_tests"],
        )
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/tests/HostOnly.hpp"]
            ),
            ["first_tests", "second_tests"],
        )

    def test_a_cmake_fragment_change_checks_all_host_targets(self):
        first = self.target("first_tests")
        second = self.target("second_tests", source="core/libs/tests/Second.cpp")
        build_dir = self.fixture([first, second])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        fragment = "core/libs/prx/libSceAgcDriver/tests/cmake/agc_frame_limit_tests.cmake"
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(source_root, targets, [fragment]),
            ["first_tests", "second_tests"],
        )

    def test_build_wide_inputs_check_all_host_targets(self):
        first = self.target("first_tests")
        second = self.target("second_tests", source="core/libs/tests/Second.cpp")
        build_dir = self.fixture([first, second])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        for path in ("3rdparty/ZArchive", "cmake/Opus.cmake", ".gitmodules"):
            with self.subTest(path=path):
                self.assertEqual(
                    build_mingw_host_only_tests.host_only_test_targets(source_root, targets, [path]),
                    ["first_tests", "second_tests"],
                )

    def test_header_listed_as_a_target_source_still_selects_all_host_targets(self):
        first = self.target("first_tests")
        second = self.target("second_tests", source="core/libs/tests/Second.cpp")
        second["sources"].append({"path": "core/libs/tests/Shared.hpp"})
        build_dir = self.fixture([first, second])
        source_root, targets = build_mingw_host_only_tests.read_reply(build_dir)
        self.assertEqual(
            build_mingw_host_only_tests.host_only_test_targets(
                source_root, targets, ["core/libs/tests/Shared.hpp"]
            ),
            ["first_tests", "second_tests"],
        )

    def test_fails_when_cmake_did_not_write_a_file_api_index(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(ValueError, "no CMake File API index"):
                build_mingw_host_only_tests.read_reply(Path(directory))

    def test_symbolic_link_loop_build_directory_is_reported_cleanly(self):
        root = Path(self.temporary.name)
        loop = root / "build"
        try:
            loop.symlink_to(root / "other")
            (root / "other").symlink_to(loop)
        except (NotImplementedError, OSError) as error:
            self.skipTest(f"symbolic links are unavailable: {error}")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            self.assertEqual(build_mingw_host_only_tests.main([str(loop), "--list-only"]), 1)
        self.assertIn("no CMake File API index", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_wrong_shaped_file_api_documents_are_reported_cleanly(self):
        cases = (
            ("index", [], "CMake File API index"),
            ("index", {"reply": []}, "CMake File API reply"),
            ("index", {"reply": {"codemodel-v2": []}}, "CMake codemodel reference"),
            ("model", [], "CMake codemodel"),
            ("model", {"configurations": [[]], "paths": {"source": "."}}, "CMake configuration"),
            ("model", {"configurations": [{"targets": [[]]}], "paths": {"source": "."}}, "CMake target reference"),
            ("target", [], "CMake target"),
        )
        for location, document, expected in cases:
            with self.subTest(location=location, expected=expected), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                reply = root / "build" / ".cmake" / "api" / "v1" / "reply"
                reply.mkdir(parents=True)
                target = self.target("host_tests")
                target_name = "target-host_tests.json"
                (reply / target_name).write_text(json.dumps(target), encoding="utf-8")
                model = {"configurations": [{"targets": [{"id": target["id"], "jsonFile": target_name}]}],
                         "paths": {"source": str(root)}}
                (reply / "codemodel.json").write_text(json.dumps(model), encoding="utf-8")
                index = {"reply": {"codemodel-v2": {"jsonFile": "codemodel.json"}}}
                (reply / "index-0001.json").write_text(json.dumps(index), encoding="utf-8")
                path = {"index": reply / "index-0001.json", "model": reply / "codemodel.json",
                        "target": reply / target_name}[location]
                path.write_text(json.dumps(document), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, expected):
                    build_mingw_host_only_tests.read_reply(root / "build")
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors):
                    self.assertEqual(build_mingw_host_only_tests.main([str(root / "build"), "--list-only"]), 1)
                self.assertIn(expected, errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())

    def test_wrong_shaped_target_members_are_reported_cleanly(self):
        cases = (
            ({"name": []}, "CMake target name"),
            ({"link": []}, "CMake target link"),
            ({"link": {"commandFragments": ["bad"]}}, "CMake link command fragments"),
            ({"artifacts": ["bad"]}, "CMake target artifacts"),
            ({"sources": ["bad"]}, "CMake target sources"),
        )
        for changes, expected in cases:
            with self.subTest(expected=expected), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                reply = root / "build" / ".cmake" / "api" / "v1" / "reply"
                reply.mkdir(parents=True)
                target = self.target("host_tests")
                target.update(changes)
                (reply / "target.json").write_text(json.dumps(target), encoding="utf-8")
                model = {"configurations": [{"targets": [{"id": "host_tests", "jsonFile": "target.json"}]}],
                         "paths": {"source": str(root)}}
                (reply / "codemodel.json").write_text(json.dumps(model), encoding="utf-8")
                index = {"reply": {"codemodel-v2": {"jsonFile": "codemodel.json"}}}
                (reply / "index-0001.json").write_text(json.dumps(index), encoding="utf-8")
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors):
                    self.assertEqual(build_mingw_host_only_tests.main([str(root / "build"), "--list-only"]), 1)
                self.assertIn(expected, errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())


    def test_library_filename_substring_does_not_exclude_a_host_test(self):
        product = self.target("product_lib", target_type="STATIC_LIBRARY", source="core/libs/utility/src/Utility.cpp")
        product["artifacts"] = [{"path": "core/libs/utility/libproduct_lib.a"}]
        host = self.target("host_tests", fragment="C:/build/external/libprefix_libproduct_lib.a")
        guest = self.target("product_tests", fragment='"C:/build/core/libs/utility/libproduct_lib.a"')
        source_root, targets = build_mingw_host_only_tests.read_reply(self.fixture([product, host, guest]))
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), ["host_tests"])

    def assert_exact_file_argument_links_product(self, fragment):
        product = self.target("product_lib", target_type="STATIC_LIBRARY", source="core/libs/utility/src/Utility.cpp")
        product["artifacts"] = [{"path": "core/libs/utility/libproduct_lib.a"}]
        guest = self.target("product_tests", fragment=fragment)
        source_root, targets = build_mingw_host_only_tests.read_reply(self.fixture([product, guest]))
        self.assertEqual(build_mingw_host_only_tests.host_only_test_targets(source_root, targets), [])

    def test_gnu_exact_file_linker_argument_links_a_product_library(self):
        self.assert_exact_file_argument_links_product("-l:libproduct_lib.a")

    def test_gnu_exact_file_linker_argument_through_wl_links_a_product_library(self):
        self.assert_exact_file_argument_links_product("-Wl,-l:libproduct_lib.a")


class WindowsPullRequestGateTests(unittest.TestCase):
    def test_build_wide_inputs_start_the_windows_pull_request_job(self):
        workflow = (Path(__file__).resolve().parents[2] / ".github/workflows/build.yml").read_text(encoding="utf-8")
        gate = workflow.split("mingwHostTests: ", 1)[1].split("),", 1)[0]
        for item in ("'CMakeLists.txt'", "'cmake/'", "'3rdparty/'", "'.gitmodules'",
                     "'tools/select_tests.py'", "'tools/configure_seed.py'"):
            with self.subTest(item=item):
                self.assertIn(item, gate)


class LinkTextHelperTests(unittest.TestCase):
    def test_link_command_joins_the_command_fragments(self):
        target = {"link": {"commandFragments": [{"fragment": "a.o"}, {"fragment": "-lc"}]}}
        self.assertEqual(build_mingw_host_only_tests.link_command(target), "a.o -lc")
        self.assertEqual(build_mingw_host_only_tests.link_command({}), "")

    def test_is_libc_link_by_target_name_or_by_libc_in_the_command(self):
        self.assertTrue(build_mingw_host_only_tests.is_libc_link("libc", {}))
        linked = {"link": {"commandFragments": [{"fragment": "build/libc.prx"}]}}
        self.assertTrue(build_mingw_host_only_tests.is_libc_link("x", linked))
        self.assertFalse(build_mingw_host_only_tests.is_libc_link("x", {"link": {"commandFragments": [{"fragment": "-lfoo"}]}}))

    def test_object_document_accepts_an_object_and_refuses_other_json(self):
        self.assertEqual(build_mingw_host_only_tests.object_document({"a": 1}, "p.json", "target"), {"a": 1})
        with self.assertRaisesRegex(ValueError, "invalid target"):
            build_mingw_host_only_tests.object_document([1], "p.json", "target")

    def test_source_relative_path_is_posix_inside_the_root_and_none_outside(self):
        root = Path(os.path.abspath(os.sep + "r"))
        self.assertEqual(build_mingw_host_only_tests.source_relative_path(root, root / "a" / "b.cpp"), "a/b.cpp")
        self.assertIsNone(build_mingw_host_only_tests.source_relative_path(root, Path(os.path.abspath(os.sep + "other")) / "x.cpp"))

    def test_is_core_libs_test_source_needs_a_tests_folder_under_core_libs(self):
        root = Path(os.path.abspath(os.sep + "r"))
        core_libs = (root / "core" / "libs").resolve()
        self.assertTrue(build_mingw_host_only_tests.is_core_libs_test_source(
            root / "core" / "libs" / "libA" / "tests" / "x.cpp", core_libs))
        self.assertFalse(build_mingw_host_only_tests.is_core_libs_test_source(
            root / "core" / "libs" / "libA" / "src" / "x.cpp", core_libs))


if __name__ == "__main__":
    unittest.main()
