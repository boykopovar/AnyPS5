import contextlib
import io
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_changed_guest_tests
import select_tests


def run_result(stdout=""):
    return mock.Mock(returncode=0, stdout=stdout, stderr="")


def runs_selected_tests(command):
    return "-I" in command and "--show-only=json-v1" not in command


class GuestTestTargets(unittest.TestCase):
    def target(self, name, target_type="EXECUTABLE", source="core/libs/tests/Guest.cpp", fragment=""):
        return {
            "artifacts": [{"path": f"tests/{name}.exe"}],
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

    def selections(self, build, changed):
        source_root, targets = build_changed_guest_tests.host_only.read_reply(build.resolve())
        return build_changed_guest_tests.guest_test_targets(source_root, targets, changed)

    def test_selects_core_libs_test_executables_with_guest_libc(self):
        guest = self.target("guest_pad_tests", fragment="libc.prx")
        host = self.target("host_tests")
        product = self.target("libScePad", target_type="SHARED_LIBRARY", source="core/libs/prx/libScePad/Export.cpp")
        self.assertEqual(self.selections(self.fixture([guest, host, product]), None), ["guest_pad_tests"])

    def test_selects_changed_guest_test_with_mingw_libc_import_library(self):
        for fragment in (
            "core/libs/libs/implib/liblibc.dll.a",
            r'"C:\build with spaces\core\libs\libs\implib\liblibc.dll.a"',
        ):
            with self.subTest(fragment=fragment):
                guest = self.target("guest_mktime_tests", source="core/libs/tests/GuestMktime.cpp", fragment=fragment)
                targets = {guest["id"]: guest}
                source_root = Path(self.temporary.name).resolve()
                for changed in (["core/libs/tests/GuestMktime.cpp"], ["core/libs/prx/libc/include/SonyCrt.hpp"]):
                    self.assertEqual(
                        build_changed_guest_tests.guest_test_targets(source_root, targets, changed),
                        ["guest_mktime_tests"],
                    )

    def test_changed_source_selects_only_the_changed_target(self):
        guest_a = self.target("guest_a_tests", source="core/libs/tests/GuestA.cpp", fragment="libc.prx")
        guest_b = self.target("guest_b_tests", source="core/libs/tests/GuestB.cpp", fragment="libc.prx")
        self.assertEqual(self.selections(self.fixture([guest_a, guest_b]), ["core/libs/tests/GuestB.cpp"]), ["guest_b_tests"])

    @unittest.skipUnless(shutil.which("git"), "needs git")
    def test_windows_pr_selects_guest_tests_when_header_moves_out_of_core_libs(self):
        workflow = Path(__file__).resolve().parents[2] / ".github/workflows/build.yml"
        step = workflow.read_text(encoding="utf-8").split("- name: List changed files for core/libs tests\n", 1)[1]
        run = next(line.strip().removeprefix("run: ") for line in step.splitlines() if line.strip().startswith("run: "))
        command = ["HEAD^" if arg == "$BASE" else arg for arg in shlex.split(run.split(" > ", 1)[0])]

        root = Path(self.temporary.name)
        subprocess.run(["git", "init", "-q"], cwd=root, check=True, capture_output=True)
        subprocess.run(["git", "config", "diff.renames", "true"], cwd=root, check=True, capture_output=True)
        old = Path("core/libs/old input.h")
        new = Path("core/shared/new input.h")
        for path in (old, new):
            (root / path.parent).mkdir(parents=True, exist_ok=True)
        (root / old).write_text("input\n", encoding="utf-8")
        subprocess.run(["git", "add", "--", str(old)], cwd=root, check=True, capture_output=True)
        commit = ["git", "-c", "user.name=Test", "-c", "user.email=test@example.com", "commit", "-qm"]
        subprocess.run([*commit, "before"], cwd=root, check=True, capture_output=True)
        subprocess.run(["git", "mv", str(old), str(new)], cwd=root, check=True, capture_output=True)
        subprocess.run([*commit, "after"], cwd=root, check=True, capture_output=True)

        changed_file = root / "changed.txt"
        changed_file.write_bytes(subprocess.check_output(command, cwd=root))
        changed = build_changed_guest_tests.host_only.read_changed_paths(changed_file)
        guest = self.target("guest_pad_tests", fragment="libc.prx")
        self.assertEqual(self.selections(self.fixture([guest]), changed), ["guest_pad_tests"])

    def test_tests_in_checkout_path_do_not_make_a_production_tool_a_guest_test(self):
        root = Path(self.temporary.name).resolve() / "tests" / "AnyPS5"
        guest = self.target("guest_clock_tests", fragment="libc.prx")
        helper = self.target("helper", source="core/libs/prx/libc/Helper.cpp", fragment="libc.prx")
        targets = {target["id"]: target for target in (guest, helper)}
        self.assertEqual(build_changed_guest_tests.guest_test_targets(root, targets), ["guest_clock_tests"])

    def test_a_production_source_change_selects_no_test_but_reaches_the_run(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        self.assertEqual(self.selections(self.fixture([guest]), ["core/libs/prx/libc/src/FloatBuiltins.cpp"]), [])

    def test_a_product_library_source_change_selects_its_guest_consumer(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/GuestPad.cpp", fragment="libc.prx")
        unrelated = self.target("guest_http_tests", source="core/libs/tests/GuestHttp.cpp", fragment="libc.prx")
        product = self.target("libScePad", target_type="SHARED_LIBRARY", source="core/libs/prx/libScePad/Export.cpp")
        guest["dependencies"] = [{"id": product["id"]}]
        build = self.fixture([guest, unrelated, product])
        self.assertEqual(self.selections(build, ["core/libs/prx/libScePad/Export.cpp"]), ["guest_pad_tests"])

    def test_changed_static_fixture_selects_its_guest_consumer(self):
        guest = self.target("guest_jxr_tests", source="core/libs/tests/GuestJxr.cpp", fragment="libc.prx")
        unrelated = self.target("guest_pad_tests", fragment="libc.prx")
        fixture_source = "core/libs/tests/JxrTileInfoFixture.c"
        fixture = self.target("jxr_tile_info_fixture", target_type="STATIC_LIBRARY", source=fixture_source)
        guest["dependencies"] = [{"id": fixture["id"]}]
        build = self.fixture([guest, unrelated, fixture])
        self.assertEqual(self.selections(build, [fixture_source]), ["guest_jxr_tests"])

    def test_a_product_source_included_by_a_guest_test_selects_it(self):
        root = Path(self.temporary.name)
        sources = {
            "core/libs/tests/NetEpollLifetime.cpp": (
                "#ifdef _WIN32\n#define WIN32_LEAN_AND_MEAN\n#include <winsock2.h>\n"
                "static int InterceptPoll(WSAPOLLFD* descriptors, ULONG count, INT timeout);\n#define WSAPoll InterceptPoll\n"
                "#else\n#include <poll.h>\nstatic int InterceptPoll(pollfd* descriptors, nfds_t count, int timeout);\n"
                "#define poll InterceptPoll\n#endif\n#include \"../prx/libSceNet/Export.cpp\"\n"),
            "core/libs/tests/NetBlockingSend.cpp": (
                "#ifdef _WIN32\n#define WIN32_LEAN_AND_MEAN\n#include <winsock2.h>\n"
                "static int InterceptSend(SOCKET socket, const char* buffer, int length, int flags);\n"
                "static int InterceptSendto(SOCKET socket, const char* buffer, int length, int flags, "
                "const sockaddr* address, int addressLength);\n"
                "#define send(...) InterceptSend(__VA_ARGS__)\n#define sendto(...) InterceptSendto(__VA_ARGS__)\n"
                "#endif\n#include \"../prx/libSceNet/Export.cpp\"\n"),
            "core/libs/tests/GuestPad.cpp": "// #include \"../prx/libSceNet/Export.cpp\"\n",
            "core/libs/prx/libSceNet/Export.cpp": "",
        }
        for path, text in sources.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text, encoding="utf-8")
        epoll = self.target("net_epoll_lifetime_tests", source="core/libs/tests/NetEpollLifetime.cpp", fragment="libc.prx")
        send = self.target("net_blocking_send_tests", source="core/libs/tests/NetBlockingSend.cpp", fragment="libc.prx")
        pad = self.target("guest_pad_tests", source="core/libs/tests/GuestPad.cpp", fragment="libc.prx")
        build = self.fixture([epoll, send, pad])
        self.assertEqual(self.selections(build, ["core/libs/prx/libSceNet/Export.cpp"]),
                         ["net_epoll_lifetime_tests", "net_blocking_send_tests"])

    def test_a_test_linked_to_a_static_product_library_without_guest_libc_is_selected(self):
        test_source = "core/libs/prx/libSceAjm.native/tests/Atrac9Gradient.c"
        guest = self.target("atrac9_gradient_tests", source=test_source, fragment="lib/libatrac9.a")
        library = self.target("atrac9", target_type="STATIC_LIBRARY", source="core/libs/prx/libSceAjm.native/src/Atrac9.c")
        library["artifacts"] = [{"path": "lib/libatrac9.a"}]
        host = self.target("host_tests", source="core/libs/tests/Host.cpp")
        build = self.fixture([guest, library, host])
        self.assertEqual(self.selections(build, None), ["atrac9_gradient_tests"])
        self.assertEqual(self.selections(build, [test_source]), ["atrac9_gradient_tests"])

    def test_real_codemodel_selects_a_guest_test_linked_to_static_product(self):
        cmake, ninja = shutil.which("cmake"), shutil.which("ninja")
        compiler = shutil.which("gcc") or shutil.which("cc")
        if not all((cmake, ninja, compiler)):
            self.skipTest("requires CMake, Ninja and a C compiler")
        root = Path(self.temporary.name)
        build = root / "build"
        query = build / ".cmake/api/v1/query/codemodel-v2"
        query.parent.mkdir(parents=True)
        query.touch()
        (root / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(guest_product C)\nenable_testing()\n"
            "add_subdirectory(core/libs)\n", encoding="utf-8")
        libs = root / "core/libs"
        (libs / "tests").mkdir(parents=True)
        (libs / "product.c").write_text("int probe(void) { return 42; }\n", encoding="utf-8")
        (libs / "tests/guest.c").write_text(
            "int probe(void); int main(void) { return probe() != 42; }\n", encoding="utf-8")
        (libs / "tests/host.c").write_text("int main(void) { return 0; }\n", encoding="utf-8")
        (libs / "CMakeLists.txt").write_text(
            "add_library(product STATIC product.c)\n"
            "add_executable(guest_product_tests tests/guest.c)\n"
            "target_link_libraries(guest_product_tests PRIVATE product)\n"
            "add_executable(host_only_tests tests/host.c)\n"
            "add_test(NAME guest_product COMMAND guest_product_tests)\n", encoding="utf-8")
        subprocess.run([cmake, "-S", str(root), "-B", str(build), "-G", "Ninja",
                        f"-DCMAKE_C_COMPILER={compiler}", f"-DCMAKE_MAKE_PROGRAM={ninja}"],
                       check=True, capture_output=True, timeout=30)
        self.assertEqual(self.selections(build, None), ["guest_product_tests"])
        selected = self.selections(build, ["core/libs/tests/guest.c"])
        self.assertEqual(selected, ["guest_product_tests"])
        subprocess.run([cmake, "--build", str(build), "--target", *selected],
                       check=True, capture_output=True, timeout=30)
        result = subprocess.run(["ctest", "--test-dir", str(build), "-R", "^guest_product$", "--no-tests=error"],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_header_change_selects_every_guest_test(self):
        guest_a = self.target("guest_a_tests", source="core/libs/tests/GuestA.cpp", fragment="libc.prx")
        guest_b = self.target("guest_b_tests", source="core/libs/tests/GuestB.cpp", fragment="libc.prx")
        self.assertEqual(self.selections(self.fixture([guest_a, guest_b]), ["core/libs/prx/libScePad/include/Pad.hpp"]), ["guest_a_tests", "guest_b_tests"])

    def test_a_cmake_fragment_change_selects_every_guest_test(self):
        guest_a = self.target("guest_a_tests", source="core/libs/tests/GuestA.cpp", fragment="libc.prx")
        guest_b = self.target("guest_b_tests", source="core/libs/tests/GuestB.cpp", fragment="libc.prx")
        fragment = "core/libs/prx/libSceAgcDriver/tests/cmake/agc_driver_flip_tests.cmake"
        self.assertEqual(self.selections(self.fixture([guest_a, guest_b]), [fragment]), ["guest_a_tests", "guest_b_tests"])

    def test_a_build_wide_input_selects_every_guest_test_and_reaches_the_libs(self):
        guest_a = self.target("guest_a_tests", source="core/libs/tests/GuestA.cpp", fragment="libc.prx")
        guest_b = self.target("guest_b_tests", source="core/libs/tests/GuestB.cpp", fragment="libc.prx")
        build = self.fixture([guest_a, guest_b])
        for path in ("3rdparty/ZArchive", "cmake/Opus.cmake", ".gitmodules"):
            with self.subTest(path=path):
                self.assertTrue(build_changed_guest_tests.reaches_libs({path}))
                self.assertEqual(self.selections(build, [path]), ["guest_a_tests", "guest_b_tests"])

    def test_a_prx_change_runs_the_test_that_loads_every_built_library(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        loader = self.target("patched_libraries_tests", source="core/libs/tests/PatchedLibraries.cpp")
        build = self.fixture([guest, loader])
        for path in ("core/libs/prx/libcairo/Export.cpp", "core/libs/prx/libcairo/CMakeLists.txt"):
            with self.subTest(path=path):
                self.assertIn("patched_libraries_tests", self.selections(build, [path]))
        self.assertEqual(self.selections(build, ["core/libs/prx/libcairo/Export.cpp"]), ["patched_libraries_tests"])
        self.assertEqual(self.selections(build, ["core/libs/prx/libScePad/include/Pad.hpp"]), ["guest_pad_tests", "patched_libraries_tests"])
        self.assertEqual(self.selections(build, ["3rdparty/ZArchive"]), ["guest_pad_tests", "patched_libraries_tests"])

    def test_a_change_that_cannot_alter_a_built_library_does_not_run_the_loader(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        loader = self.target("patched_libraries_tests", source="core/libs/tests/PatchedLibraries.cpp")
        build = self.fixture([guest, loader])
        self.assertEqual(self.selections(build, ["core/libs/tests/Guest.cpp"]), ["guest_pad_tests"])
        self.assertEqual(self.selections(build, ["core/relinker/codegen/src/Amd64OnlyConverter.cpp"]), [])

    def test_an_unrelated_change_selects_nothing(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        self.assertEqual(self.selections(self.fixture([guest]), ["core/relinker/codegen/src/Amd64OnlyConverter.cpp"]), [])


class ChangedCTestVerdicts(unittest.TestCase):
    fragment = "core/libs/prx/libSceAgcDriver/tests/cmake/readback_tests.cmake"
    base = "a" * 40
    before = (
        "if(BUILD_TESTING)\n"
        '    add_test(NAME label_off COMMAND target)\n'
        '    set_tests_properties(label_off PROPERTIES ENVIRONMENT "MODE=off" '
        'PASS_REGULAR_EXPRESSION "first message" TIMEOUT 60)\n'
        '    set_tests_properties(label_on PROPERTIES PASS_REGULAR_EXPRESSION "third message")\n'
        "endif()\n"
    )
    after = before.replace('"first message"', '"first message;second (message)"')

    def verdicts(self, after, base_content=None, paths=None):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fragment = root / self.fragment
            fragment.parent.mkdir(parents=True)
            fragment.write_text(after, encoding="utf-8")
            with mock.patch.object(build_changed_guest_tests.subprocess, "run",
                                   return_value=run_result(self.before if base_content is None else base_content)):
                return select_tests.changed_verdict_tests(root, paths or [self.fragment], self.base)

    def test_selects_only_named_verdict_changes(self):
        self.assertEqual(self.verdicts(self.after), {"label_off"})

    def test_unknown_syntax_and_nonverdict_edits_keep_broad_selection(self):
        for after in (
            self.after.replace("TIMEOUT 60", "TIMEOUT 90"),
            self.after.replace("COMMAND target", "COMMAND other"),
            self.after.replace('"first message;second (message)"', '"${selected_matcher}"'),
            self.after.replace('set_tests_properties(label_off ', 'set_tests_properties(label_off;label_on '),
            self.after.replace('set_tests_properties(label_off ', '# set_tests_properties(label_off '),
            'set(OTHER [=[\n' + self.after + ']=])\n',
        ):
            with self.subTest(after=after):
                self.assertFalse(self.verdicts(after))
        self.assertFalse(self.verdicts(self.after, paths=[self.fragment, "core/libs/lib.cpp"]))

    def test_command_looking_text_in_bracket_string_is_not_a_verdict(self):
        def wrap(content):
            return 'set(OTHER [=[\n' + content + ']=])\n'
        self.assertFalse(self.verdicts(wrap(self.after), base_content=wrap(self.before)))

    def test_nested_argument_looking_like_a_property_command_is_not_a_verdict(self):
        def wrap(content):
            return "custom_call(\n" + content + ")\n"
        self.assertFalse(self.verdicts(wrap(self.after), base_content=wrap(self.before)))

    def test_named_verdict_includes_fixture_consumers_and_missing_name_falls_back(self):
        tests = [
            {"name": "unrelated"},
            {"name": "label_off", "properties": [{"name": "FIXTURES_SETUP", "value": ["readback"]}]},
            {"name": "consumer", "properties": [{"name": "FIXTURES_REQUIRED", "value": ["readback"]}]},
        ]
        with mock.patch.object(select_tests, "ctest_tests", return_value=tests):
            self.assertEqual(select_tests.verdict_test_names(Path("build"), {"label_off"}),
                             {"label_off", "consumer"})
            self.assertFalse(select_tests.verdict_test_names(Path("build"), {"label_off", "missing"}))
            for prop in ("DEPENDS", "FIXTURES_CLEANUP"):
                with self.subTest(property=prop):
                    tests[0]["properties"] = [{"name": prop, "value": ["readback"]}]
                    self.assertFalse(select_tests.verdict_test_names(Path("build"), {"unrelated"}))


class NarrowedChanges(unittest.TestCase):
    run_process = staticmethod(subprocess.run)
    library = "core/libs/prx/libSceOne/CMakeLists.txt"
    fragment = "core/libs/prx/libSceOne/tests/cmake/one_state_tests.cmake"
    registration = (
        "add_test_executable(one_state_tests tests/State.cpp)\n"
        "target_link_libraries(one_state_tests PRIVATE libSceOne)\n"
        "add_test(NAME one_state COMMAND one_state_tests)\n"
    )

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name).resolve()
        folder = "core/libs/prx/libSceOne"
        self.targets = [
            self.target("libSceOne", folder, f"{folder}/Export.cpp", kind="SHARED_LIBRARY"),
            self.target("one_tests", folder, f"{folder}/tests/One.cpp", uses=["libSceOne"]),
            self.target("one_state_tests", folder, f"{folder}/tests/State.cpp", uses=["libSceOne"], declared=[self.fragment, self.library]),
            self.target("one_packed", folder, None, kind="UTILITY", uses=["libSceOne"]),
            self.target("one_packed_tests", "core/libs", "core/libs/tests/Packed.cpp", uses=["one_packed"]),
            self.target("libSceTwo", "core/libs/prx/libSceTwo", "core/libs/prx/libSceTwo/Export.cpp", kind="SHARED_LIBRARY"),
            self.target("two_tests", "core/libs/prx/libSceTwo", "core/libs/tests/Two.cpp", uses=["libSceTwo"]),
        ]
        self.tests = [("one", "one_tests", [self.library]), ("one_state", "one_state_tests", [self.fragment, self.library]),
                      ("one_state_again", "one_state_tests", [self.library]), ("two", "two_tests", ["core/libs/prx/libSceTwo/CMakeLists.txt"])]
        self.commands, self.listing_error = {}, None
        self.files = {"CMakeLists.txt": "project(x)\n", "core/libs/CMakeLists.txt": "", self.library: "add_library(libSceOne SHARED Export.cpp)\n", self.fragment: self.registration}
        for target in self.targets:
            self.files.update({source["path"]: "" for source in target["sources"]})

    def target(self, name, folder, source, kind="EXECUTABLE", uses=(), declared=()):
        return {"id": name, "name": name, "type": kind, "paths": {"build": folder, "source": folder}, "artifacts": [{"path": f"tests/{name}.exe"}],
                "sources": [{"path": source, "compileGroupIndex": 0}] if source else [], "compileGroups": [{"includes": []}],
                "dependencies": [{"id": use} for use in uses], "backtraceGraph": {"files": list(declared)},
                "folders": [folder, "core/libs", "."]}

    def program(self, name):
        return f'"{(self.root / "build" / name).as_posix()}.exe"'

    def write(self, files):
        for path, text in files.items():
            (self.root / path).parent.mkdir(parents=True, exist_ok=True)
            (self.root / path).write_text(text, encoding="utf-8", newline="\n")

    def reached(self, changes, fails=False):
        for folder in ("core", "cmake", "3rdparty", "tools"):
            shutil.rmtree(self.root / folder, ignore_errors=True)
        self.write({path: text for path, text in (self.files | changes).items() if text is not None})
        files = sorted({file for _, _, registered in self.tests for file in registered})
        nodes, listed = [], []
        for name, owner, registered in self.tests:
            for file in reversed(registered):
                nodes.append({"file": files.index(file)} | ({"parent": len(nodes) - 1} if file != registered[-1] else {}))
            listed.append({"name": name, "backtrace": len(nodes) - 1})
        listing = {"backtraceGraph": {"files": [str(self.root / file) for file in files], "nodes": nodes}, "tests": listed}
        build = self.root / "build"
        self.write({"build/CTestTestfile.cmake": "".join(
            f'add_test({name} {self.commands.get(name, self.program(owner))})\n' for name, owner, _ in self.tests)})
        changed = list(changes)
        names = {target["name"]: target["name"] for target in self.targets if target["type"] == "EXECUTABLE"}
        with (mock.patch.object(build_changed_guest_tests, "ctest_listing", return_value=listing, side_effect=self.listing_error),
              mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=self.run_process),
              contextlib.redirect_stdout(io.StringIO()) as output):
            found = build_changed_guest_tests.narrowed_changes(
                build, self.root, {target["id"]: target for target in self.targets}, names, changed)
        self.assertEqual("The selection failed" in output.getvalue(), fails)
        if build_changed_guest_tests.broad_guest_change(set(found)):
            return None
        return {target["name"] for target in self.targets for source in target["sources"] if source["path"] in found}

    def test_a_fragment_reaches_the_targets_and_tests_it_declares(self):
        longer = self.registration + "set_tests_properties(one_state PROPERTIES TIMEOUT 20)\n"
        self.assertEqual(self.reached({self.fragment: longer}), {"one_state_tests"})
        block = self.registration + "if(WIN32)\n    set_tests_properties(one_state PROPERTIES TIMEOUT 20)\nendif()\n"
        self.assertEqual(self.reached({self.fragment: block}), {"one_state_tests"})
        new = self.fragment.replace("state", "late")
        self.targets.append(self.target("one_late_tests", "core/libs/prx/libSceOne", "core/libs/tests/Late.cpp", declared=[new, self.library]))
        self.assertEqual(self.reached({new: self.registration.replace("state", "late"), "core/libs/tests/Late.cpp": ""}), {"one_late_tests"})
        self.tests.append(("one_again", "one_tests", [self.fragment, self.library]))
        self.assertEqual(self.reached({self.fragment: longer}), {"one_state_tests", "one_tests"})

    def test_a_library_file_reaches_its_folder_and_what_uses_it(self):
        folder = {"libSceOne", "one_tests", "one_state_tests", "one_packed_tests"}
        self.assertEqual(self.reached({self.library: "add_library(libSceOne SHARED Export.cpp Two.cpp)\n"}), folder)
        self.targets.append(self.target("two", "3rdparty/two", "3rdparty/two/two.c", kind="STATIC_LIBRARY"))
        self.targets[-1]["folders"] = ["3rdparty/two", "core/libs/prx/libSceOne", "core/libs", "."]
        self.targets[-2]["dependencies"].append({"id": "two"})
        self.assertEqual(self.reached({self.library: ""}), folder | {"two_tests"})
        del self.targets[-1], self.targets[-1]["dependencies"][-1]
        self.assertEqual(self.reached({self.library: ""}), folder)
        self.targets[-1]["backtraceGraph"]["files"] = [self.library]
        self.assertEqual(self.reached({self.library: ""}), folder | {"two_tests"})
        self.targets[-1]["backtraceGraph"]["files"] = []
        self.tests.append(("two_again", "two_tests", ["core/libs/prx/libSceOne/tests/CMakeLists.txt"]))
        self.assertEqual(self.reached({self.library: ""}), folder | {"two_tests"})

    def test_an_included_source_reaches_its_user(self):
        self.files["core/libs/prx/libSceOne/tests/Shared.cpp"] = '#include "tests/Wait.hpp"\n'
        header = "core/libs/tests/Wait.hpp"
        self.files[header] = ""
        for text, expected in (('#include "Shared.cpp"\n', {"one_state_tests"}), ('one.include("a"), read("Shared.cpp");\n', set())):
            with self.subTest(text=text):
                self.files["core/libs/prx/libSceOne/tests/State.cpp"] = text
                self.assertEqual(self.reached({header: "int changed;\n"}), expected)

    def test_build_files_outside_a_library_folder_select_everything(self):
        for path in ("CMakeLists.txt", "core/libs/CMakeLists.txt", "cmake/Opus.cmake", "core/libs/prx/libSceOne/Library.cmake", "3rdparty/ZArchive"):
            with self.subTest(path=path):
                self.assertIsNone(self.reached({path: "add_test(NAME one_more COMMAND one_tests)\n", self.fragment: self.registration + "\n"}))

    def test_a_target_is_represented_by_a_source_of_its_own(self):
        self.targets[1]["sources"].insert(0, {"path": "core/libs/prx/libSceTwo/Export.cpp", "compileGroupIndex": 0})
        self.assertEqual(self.reached({self.library: self.files[self.library] + "set(oneMore on)\n"}),
                         {"libSceOne", "one_tests", "one_state_tests", "one_packed_tests"})
        self.targets.append(self.target("one_tool", "core/libs/prx/libSceOne", "core/libs/prx/libSceOne/tools/Tool.cpp"))
        self.assertNotIn("one_tool", self.reached({self.library: self.files[self.library] + "set(oneMore on)\n"}))
        self.targets[0]["sources"] = [{"path": "core/libs/prx/libSceOne/Generated.cpp", "compileGroupIndex": 0, "isGenerated": True}]
        self.assertIsNone(self.reached({self.library: self.files[self.library] + "set(oneMore on)\n"}))

    def test_a_header_reaches_the_sources_that_include_it(self):
        header = "core/libs/tests/Wait.hpp"
        self.files.update({
            header: "", "core/libs/prx/libSceOne/tests/Chain.hpp": '#include "../../../tests/Wait.hpp"\n',
            "core/libs/prx/libSceOne/tests/State.cpp": '  #  include "Chain.hpp"\n', "core/libs/tests/Two.cpp": '#include "other/Wait.hpp"\n',
        })
        self.assertEqual(self.reached({header: "int changed;\n"}), {"one_state_tests"})
        self.assertIsNone(self.reached({"core/libs/tests/Unused.hpp": "int added;\n"}))
        self.files["core/libs/prx/libSceOne/Export.cpp"] = "#include <tests/Wait.hpp>\n"
        self.assertEqual(self.reached({header: "int changed;\n"}), {"libSceOne", "one_tests", "one_state_tests", "one_packed_tests"})

    def test_a_header_named_by_a_macro_reaches_its_users(self):
        header = "core/libs/tests/Wait.hpp"
        self.files.update({header: "", "core/libs/tests/Names.hpp": '#define WAIT_HEADER "tests/Wait.hpp"\n',
                           "core/libs/tests/Two.cpp": '#include "Names.hpp"\n#include WAIT_HEADER\n'})
        self.assertEqual(self.reached({header: "int changed;\n"}), {"two_tests"})

    def test_any_spelling_of_a_header_reaches_its_user(self):
        header = "core/libs/tests/Wait.hpp"
        self.files.update({header: "", "core/libs/tests/Two.cpp": '#include "Wait.hpp"\n', "tools/check.py": 'NAME = "Wait.hpp"\n', "tools/check.js": 'read("Wait.hpp")\n', "core/libs/tests/Notes.md": "Wait.hpp\n"})
        self.targets.append(self.target("one_tool", "tools", "tools/Tool.cpp"))
        state = "core/libs/prx/libSceOne/tests/State.cpp"
        for text in ('# include \\\n    "Wait.hpp"\n', '#\\\ninclude "Wait.hpp"\n', '\ufeff#include "Wait.hpp"\n', '#include /* one */ "Wait.hpp"\n', '/* one */ #include "Wait.hpp"\n',
                     '#include "tests//Wait.hpp"\n', '#define WAIT \\\n    "Wait.hpp"\n#include WAIT\n', '#define WAIT /* one */ "Wait.hpp"\n#include WAIT\n', '#if __has_include(<Other.hpp>) || __has_include(<tests/Wait.hpp>)\n',
                     f'#include "{(self.root / header).as_posix()}"\n', '#include "..\\\\..\\\\tests\\\\Wait.hpp"\n', '#include "./Wait.hpp"\r\n'):
            with self.subTest(text=text):
                self.files[state] = text
                self.assertEqual(self.reached({header: "int changed;\n"}), {"one_state_tests", "two_tests"})
        for text in ('// Wait.hpp\n', 'int one; // "Wait.hpp"\n', '#include "other/Wait.hpp"\n', '#include "LongWait.hpp"\n', '#include "Wait.hpp2"\n'):
            with self.subTest(text=text):
                self.files[state] = text
                self.assertEqual(self.reached({header: "int changed;\n"}), {"two_tests"})

    def test_a_header_in_a_folder_that_third_party_sources_search_reaches_them(self):
        self.targets[-1]["compileGroups"][0]["includes"] = [{"path": str(self.root / "core/libs")}, {"path": str(self.root / "core/libs/tests/port")}]
        for path in ({"path": "3rdparty/lib/lib.c"}, {"path": "build/patched/lib.c"}, {"path": "build/made.c", "isGenerated": True}):
            with self.subTest(path=path):
                self.targets[-1]["sources"][1:] = [path | {"compileGroupIndex": 0}]
                self.assertEqual(self.reached({"core/libs/tests/port/syslog.h": "int changed;\n"}), {"two_tests"})
                self.assertEqual(build_changed_guest_tests.searched_folders(self.root / "build", self.root, {"two": self.targets[-1]}), ["core"])
        self.assertIsNone(self.reached({"core/libs/tests/syslog.h": "int changed;\n"}))

    def test_a_header_that_something_else_reads_selects_everything(self):
        header = "core/libs/tests/Wait.hpp"
        for path, text in (
            ("core/libs/CMakeLists.txt", "target_compile_options(libSceOne PRIVATE -include tests/Wait.hpp)\n"),
            ("core/libs/prx/libSceOne/Probe.cmake", "file(SHA256 tests/Wait.hpp digest)\n"), ("core/libs/tests/generate.py", "print('Wait.hpp')\n"),
            ("cmake/Probe.cmake", "file(SHA256 tests/Wait.hpp digest)\n"), ("core/libs/tests/Shader.comp", '#include "Wait.hpp"\n'),
        ):
            with self.subTest(path=path):
                self.files = {"core/libs/tests/Two.cpp": '#include "Wait.hpp"\n', header: "", self.library: "", path: text}
                self.assertIsNone(self.reached({header: "int changed;\n"}))

    def test_a_header_that_a_library_or_fragment_names_reaches_what_these_declare(self):
        header = "core/libs/tests/Wait.hpp"
        option = "target_compile_options(one_state_tests PRIVATE -include ${LIBS_INCLUDE_DIR}/tests/Wait.hpp)\n"
        self.files.update({header: "", self.fragment: self.registration + option})
        self.assertEqual(self.reached({header: "int changed;\n"}), {"one_state_tests"})
        self.files.update({self.library: self.files[self.library] + option, "core/libs/tests/Two.cpp": '#include "Wait.hpp"\n'})
        self.assertEqual(self.reached({header: "int changed;\n"}), {"libSceOne", "one_tests", "one_state_tests", "one_packed_tests", "two_tests"})

    def test_a_header_in_the_compile_flags_reaches_the_target(self):
        header = "core/libs/tests/Wait.hpp"
        self.files[header] = ""
        for group in ({"compileCommandFragments": [{"fragment": f"-O3 -include {self.root.as_posix()}/{header}"}]},
                      {"defines": [{"define": f'WAIT_HEADER=\\"{self.root.as_posix()}/{header}\\"'}]}):
            with self.subTest(group=group):
                self.targets[-1]["compileGroups"] = [group]
                self.assertEqual(self.reached({header: "int changed;\n"}), {"two_tests"})

    def test_a_header_outside_the_libraries_counts_beside_one_of_them(self):
        header = "core/shader/Key.hpp"
        beside = "core/libs/tests/Wait.hpp"
        self.files.update({header: "", beside: "", "core/libs/tests/Two.cpp": '#include "shader/Key.hpp"\n', "core/libs/prx/libSceOne/tests/State.cpp": '#include "Wait.hpp"\n'})
        both = {header: "int changed;\n", beside: "int changed;\n"}
        self.assertEqual(self.reached({header: "int changed;\n"}), set())
        self.assertEqual(self.reached(both), {"one_state_tests", "two_tests"})
        self.files["core/shader/CMakeLists.txt"] = "file(SHA256 Key.hpp digest)\n"
        self.assertEqual(self.reached({header: "int changed;\n"}), set())
        self.assertIsNone(self.reached(both))

    def test_a_header_selects_everything_when_git_cannot_search(self):
        for option in ("-E", "-F"):
            with self.subTest(option=option):
                self.run_process = lambda command, **options: mock.Mock(returncode=128 if option in command else 1, stdout="", stderr="")
                self.files["core/libs/tests/Two.cpp"] = '#include "Wait.hpp"\n'
                self.assertIsNone(self.reached({"core/libs/tests/Wait.hpp": "int added;\n"}, fails=True))

    def test_a_header_and_a_build_file_together(self):
        self.files["core/libs/tests/Two.cpp"] = '#include "Wait.hpp"\n'
        header, text = "core/libs/tests/Wait.hpp", self.registration + "set_tests_properties(one_state PROPERTIES TIMEOUT 9)\n"
        self.assertEqual(self.reached({header: "int added;\n", self.fragment: text}), {"two_tests", "one_state_tests"})
        self.assertIsNone(self.reached({header: "int added;\n", self.fragment: text, "core/libs/CMakeLists.txt": "option(EVERYTHING text ON)\n"}))

    def test_a_path_that_leads_to_no_target_selects_everything(self):
        header, source = "core/libs/tests/Wait.hpp", "core/libs/prx/libSceOne/src/Gone.cpp"
        self.files.update({header: "", source: '#include "tests/Wait.hpp"\n', "core/libs/data.txt": ""})
        for changes in ({header: None, source: None}, {source: None}, {self.fragment: None}, {self.fragment.replace("state", "note"): "# text\n"}, {"core/libs/data.txt": "changed"}):
            with self.subTest(changes=changes):
                self.assertIsNone(self.reached(changes))

    def test_a_file_that_this_build_does_not_compile_selects_nothing(self):
        header, source = "core/libs/tests/Wait.hpp", "core/libs/tests/OnlyElsewhere.cpp"
        self.files.update({header: "", source: '#include "Wait.hpp"\n'})
        for changes in ({header: "int changed;\n"}, {source: ""}, {"core/libs/tests/check.py": ""}, {"core/libs/tests/check.py": None}, {"core/libs/README.md": ""}):
            with self.subTest(changes=changes):
                self.assertEqual(self.reached(changes), set())

    def test_a_registration_without_a_known_program_selects_everything(self):
        change = {self.fragment: self.registration + "set_tests_properties(one_state PROPERTIES TIMEOUT 9)\n"}
        self.tests.append(("one_script", "", [self.fragment, self.library]))
        self.commands["one_script"] = f'"cmake" "-DPROGRAM={self.root.as_posix()}/build/one_tests.exe" "-P" "Script.cmake"'
        self.assertEqual(self.reached(change), {"one_state_tests", "one_tests"})
        self.commands["one_script"] = f'{self.program("two_tests")} {self.program("one_tests")}'
        self.assertEqual(self.reached(change), {"one_state_tests", "one_tests", "two_tests"})
        self.commands["one_script"] = '"python" "check.py"'
        self.assertEqual(self.reached(change), {"one_state_tests"})
        self.commands["one_script"] = self.program("one_unknown_tests")
        self.assertIsNone(self.reached(change))
        self.tests[-1] = ("one_script", "", [self.library])
        self.assertEqual(self.reached(change), {"one_state_tests"})

    def test_a_header_reaches_the_tests_that_read_its_folder(self):
        header = "core/libs/prx/libSceOne/tests/Wait.hpp"
        self.files.update({header: "", "core/libs/prx/libSceOne/tests/State.cpp": '#include "Wait.hpp"\n'})
        for folder, expected in (("libSceOne", {"one_state_tests", "two_tests"}), ("libSceOne/tests/Wait.hpp", {"one_state_tests", "two_tests"}),
                                 ("libSceOn", {"one_state_tests"}), ("libSceTwo", {"one_state_tests"})):
            with self.subTest(folder=folder):
                self.commands["two"] = f'{self.program("two_tests")} "{self.root.as_posix()}/core/libs/prx/{folder}"'
                self.assertEqual(self.reached({header: "int changed;\n"}), expected)

    def test_a_header_reaches_a_program_outside_core(self):
        header = "core/libs/tests/Wait.hpp"
        self.targets += [self.target("replay", "tools", "tools/oracle/replay.cpp"),
                         self.target("one_tool", "core/libs/prx/libSceOne", "core/libs/prx/libSceOne/tools/Tool.cpp")]
        self.files.update({header: "", "tools/oracle/replay.cpp": '#include "tests/Wait.hpp"\n', "core/libs/prx/libSceOne/tools/Tool.cpp": '#include "tests/Wait.hpp"\n'})
        self.assertEqual(self.reached({header: "int changed;\n"}), {"replay"})

    def test_a_failure_selects_everything(self):
        for error in (KeyError("one"), IndexError("one"), subprocess.CalledProcessError(8, "ctest")):
            with self.subTest(error=error):
                self.listing_error = error
                self.assertIsNone(self.reached({self.fragment: self.registration}, fails=True))

    def test_a_reply_that_cannot_be_read_ends_the_run(self):
        for error in (KeyError("one"), IndexError("one")):
            with (self.subTest(error=error), mock.patch.object(build_changed_guest_tests.host_only, "read_reply", side_effect=error),
                  contextlib.redirect_stderr(io.StringIO())):
                self.assertEqual(build_changed_guest_tests.main([str(self.root)]), 1)

    def test_a_source_reaches_the_tests_that_load_or_start_what_it_builds(self):
        self.targets += [self.target("one_tool", "core/libs/prx/libSceOne", "core/libs/prx/libSceOne/tools/Tool.cpp"),
                         self.target("one_tool_tests", "core/libs/prx/libSceOne", "core/libs/prx/libSceOne/tests/Tool.cpp", uses=["one_tool"])]
        self.assertEqual(self.reached({"core/libs/prx/libSceOne/tools/Tool.cpp": ""}), {"one_tool", "one_tool_tests"})
        self.assertEqual(self.reached({"core/libs/prx/libSceOne/Export.cpp": ""}), {"libSceOne", "one_tests", "one_state_tests", "one_packed_tests"})
        self.assertEqual(self.reached({"core/libs/tests/Two.cpp": ""}), {"two_tests"})
        self.assertEqual(self.reached({"core/libs/tests/Two.cpp": "", self.fragment: self.registration + "set_tests_properties(one_state PROPERTIES TIMEOUT 9)\n"}),
                         {"two_tests", "one_state_tests"})
        header = "core/libs/prx/libSceOne/tools/Tool.hpp"
        self.files.update({header: "", "core/libs/prx/libSceOne/tools/Tool.cpp": '#include "Tool.hpp"\n'})
        self.commands["two"] = f'{self.program("two_tests")} {self.program("one_tool")}'
        self.assertEqual(self.reached({header: "int changed;\n"}), {"one_tool_tests", "two_tests"})
        self.targets[-3]["paths"]["source"] = "core/relinker"
        self.assertEqual(self.reached({header: "int changed;\n"}), {"one_tool_tests"})
        self.targets.append(self.target("libSceMade", "core/libs/prx/libSceMade", None, "SHARED_LIBRARY", ["one_tool"]))
        self.assertIsNone(self.reached({"core/libs/prx/libSceOne/tools/Tool.cpp": ""}))


class PhaseReport(unittest.TestCase):
    def report(self, label, seconds, detail=""):
        with mock.patch.object(build_changed_guest_tests.time, "perf_counter", return_value=10.0 + seconds):
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                elapsed = build_changed_guest_tests.phase_report(label, 10.0, detail)
        return output.getvalue(), elapsed

    def test_prints_the_elapsed_seconds_with_one_decimal(self):
        self.assertEqual(self.report("build libs", 2.5), ("[ci-timing] build libs: 2.5 s\n", 2.5))

    def test_appends_the_detail_in_parentheses(self):
        self.assertEqual(
            self.report("build selected test targets", 123.4, "12 targets in 2 batches"),
            ("[ci-timing] build selected test targets: 123.4 s (12 targets in 2 batches)\n", 123.4),
        )


    def test_start_retains_known_counts_when_the_phase_is_terminated(self):
        script = """
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import build_changed_guest_tests as helper

def run(command, **kwargs):
    phase = sys.argv[3]
    if (phase == "ctest" and command[0] == "ctest") or (command[0] == "cmake" and command[-1] == phase):
        Path(sys.argv[2]).touch()
        sys.stdin.read()
    return subprocess.CompletedProcess(command, 0)

helper.subprocess.run = run
helper.ctest_resolutions = lambda *args: {f"test_{i}": ("fixture", i) for i in range(1, 4)}
helper.ctest_tests = lambda *args: [
    {"name": f"test_{i}", "command": ["fixture.exe" if i <= 3 else "extra.exe"]}
    for i in range(1, 6)
]
helper.registered_test_commands = lambda *args: {}
if sys.argv[3] == "second":
    helper.build_targets(Path("build"), [["a", "b"], ["second"]], "selected test targets")
else:
    helper.run(Path("build"), ["fixture"], {"fixture": "fixture", "extra": "extra"})
"""
        tools = Path(build_changed_guest_tests.__file__).parent
        phases = (
            ("libs", "build libs (requested_targets=1)"),
            ("fixture", "build selected test targets (requested_targets=1, batches=1)"),
            ("second", "selected test targets batch 2/2 (requested_targets=1)"),
            ("extra", "build additional test owners (requested_targets=1, batches=1)"),
            ("ctest", "ctest (scheduled_tests=5, selected_indices=3)"),
        )
        for target, expected in phases:
            with self.subTest(target=target), tempfile.TemporaryDirectory() as directory:
                ready = Path(directory) / "ready"
                with subprocess.Popen([sys.executable, "-c", script, str(tools), str(ready), target],
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                      text=True) as child:
                    try:
                        deadline = time.monotonic() + 10
                        while not ready.exists() and child.poll() is None and time.monotonic() < deadline:
                            time.sleep(0.01)
                    finally:
                        if child.poll() is None:
                            child.kill()
                        stdout, stderr = child.communicate(timeout=10)
                    self.assertTrue(ready.exists(), stderr)
                self.assertEqual(stdout.splitlines()[-1:], [f"[ci-timing] starting {expected}"])
                if target == "second":
                    self.assertRegex(stdout.splitlines()[-2],
                                     r"^\[ci-timing\] selected test targets batch 1/2: \d+\.\d s \(requested_targets=2\)$")


class CompilerCacheReport(unittest.TestCase):
    def test_runs_ccache_show_stats(self):
        with mock.patch.object(build_changed_guest_tests.subprocess, "run") as run:
            build_changed_guest_tests.report_compiler_cache()
        run.assert_called_once_with(["ccache", "--show-stats"], check=False)

    def test_a_missing_ccache_is_ignored(self):
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=FileNotFoundError):
            build_changed_guest_tests.report_compiler_cache()


class OwnerResolution(unittest.TestCase):
    def test_cmake_owner_marker_precedes_tool_options_and_client_arguments(self):
        owner = build_changed_guest_tests.test_owner(
            ["C:/cmake.exe", "-DPATCHER=C:/b/nid_patcher.exe", "-P", "wrapper.cmake", "--",
             "C:/b/guest_owner_tests.exe", "C:/b/guest_client_tests.exe"],
            {"nid_patcher": "nid_patcher", "guest_owner_tests": "guest_owner_tests",
             "guest_client_tests": "guest_client_tests"})
        self.assertEqual(owner, "guest_owner_tests")

    def test_cmake_owner_marker_also_resolves_extensionless_executables(self):
        owner = build_changed_guest_tests.test_owner(
            ["/usr/bin/cmake", "-P", "wrapper.cmake", "--", "/build/guest_owner_tests", "/build/guest_client_tests"],
            {"guest_owner_tests": "guest_owner_tests", "guest_client_tests": "guest_client_tests"})
        self.assertEqual(owner, "guest_owner_tests")

    def test_resolves_the_executable_not_a_test_argument(self):
        owner = build_changed_guest_tests.test_owner(
            ["C:/b/tests/guest_np_common_tests.exe", "build"], {"guest_np_common_tests": "guest_np_common_tests"})
        self.assertEqual(owner, "guest_np_common_tests")

    def test_cmake_wrapper_without_marker_resolves_an_extensionless_path(self):
        owner = build_changed_guest_tests.test_owner(
            ["/usr/bin/cmake", "-DPATCHER=/build/patcher", "-P", "wrapper.cmake", "/build/host_tests", "write"],
            {"patcher": "patcher", "host_tests": "host_tests"})
        self.assertEqual(owner, "host_tests")

    def test_argumentless_registration_resolves(self):
        owner = build_changed_guest_tests.test_owner(
            ["C:/b/tests/guest_pad_tests.exe"], {"guest_pad_tests": "guest_pad_tests"})
        self.assertEqual(owner, "guest_pad_tests")

    def test_an_argument_that_merely_looks_like_a_target_does_not_own_the_test(self):
        owner = build_changed_guest_tests.test_owner(
            ["C:/b/tests/other_tests.exe", "guest_pad_tests"], {"guest_pad_tests": "guest_pad_tests"})
        self.assertIsNone(owner)


class Main(unittest.TestCase):
    def target(self, name, target_type="EXECUTABLE", source="core/libs/tests/Guest.cpp", fragment=""):
        return {
            "artifacts": [{"path": f"tests/{name}.exe"}],
            "id": name,
            "link": {"commandFragments": [{"fragment": fragment}] if fragment else []},
            "name": name,
            "paths": {"build": "core/libs", "source": "core/libs"},
            "sources": [{"path": source}],
            "type": target_type,
        }

    def listing(self):
        return json.dumps({"tests": [
            {"name": "guest_np_common_build", "command": ["C:/b/tests/guest_np_common_tests.exe", "build"]},
            {"name": "guest_np_common_fetch", "command": ["C:/b/tests/guest_np_common_tests.exe", "fetch"]},
            {"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]},
        ]})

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

    def main(self, build, changed_lines):
        changed = Path(self.temporary.name) / "changed.txt"
        for path in map(Path(self.temporary.name).joinpath, changed_lines):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        changed.write_text("\n".join(changed_lines), encoding="utf-8")
        return build_changed_guest_tests.main([str(build), str(changed)])

    def test_the_narrowed_paths_choose_what_is_built_and_run(self):
        fixture = self.target("fixture", "SHARED_LIBRARY")
        fixture["artifacts"] = [{"path": "modules/fixture.prx"}]
        build = self.fixture([
            self.target("guest_a_tests", source="core/libs/tests/GuestA.cpp", fragment="libc.prx"), fixture,
            self.target("guest_b_tests", source="core/libs/tests/GuestB.cpp", fragment="libc.prx"), self.target("library_oracle_replay")])
        (build / "CTestTestfile.cmake").write_text(f'add_test(uses_fixture "program" "{(build / "modules/fixture.prx").as_posix()}")\n', encoding="utf-8")
        header = "core/libs/prx/libSceXml/include/Xml.hpp"
        header_tests, uses_fixture = build_changed_guest_tests.PUBLIC_HEADER_TESTS, build_changed_guest_tests.re.compile("^uses_fixture$")
        for narrowed, selected, patterns, libraries in (
            ([header], ["guest_a_tests", "guest_b_tests", "library_oracle_replay"],
             [header_tests, uses_fixture, build_changed_guest_tests.LIBRARY_ORACLE_TESTS], True),
            (["core/libs/tests/GuestA.cpp"], ["guest_a_tests"], [header_tests], False),
        ):
            with (self.subTest(narrowed=narrowed), mock.patch.object(build_changed_guest_tests, "run") as run,
                  mock.patch.object(build_changed_guest_tests, "narrowed_changes", return_value=narrowed),
                  contextlib.redirect_stdout(io.StringIO())):
                self.assertEqual(self.main(build, [header]), 0)
                self.assertEqual(run.call_args.args[1], selected)
                self.assertEqual(run.call_args.args[4:], (patterns, set(), {"uses_fixture": {"fixture"}}, (libraries, set())))

    def test_both_windows_steps_use_the_verdict_selection(self):
        fixture = self.target("fixture", "SHARED_LIBRARY")
        fixture["artifacts"] = [{"path": "modules/fixture.prx"}]
        unrelated = self.target("unrelated", "MODULE_LIBRARY")
        unrelated["artifacts"] = [{"path": "modules/unrelated.prx"}]
        build = self.fixture([
            self.target("guest_np_common_tests", fragment="libc.prx"),
            self.target("guest_pad_tests", fragment="libc.prx"),
            fixture, unrelated,
        ])
        (build / "CTestTestfile.cmake").write_text(
            f'add_test(cleanup "cmake" "-DLIB={build.as_posix()}/modules/fixture.prx" "-P" "cleanup.cmake")\n'
            f'add_test(guest_pad "{build.as_posix()}/tests/guest_pad_tests.exe" "{build.as_posix()}/modules/unrelated.prx")\n',
            encoding="utf-8")
        root = Path(self.temporary.name)
        fragment = root / ChangedCTestVerdicts.fragment
        fragment.parent.mkdir(parents=True)
        before = ('set_tests_properties(guest_np_common_build PROPERTIES '
                  'PASS_REGULAR_EXPRESSION "first")\n')
        fragment.write_text(before.replace('"first"', '"second"'), encoding="utf-8")
        changed = root / "changed.txt"
        changed.write_text(ChangedCTestVerdicts.fragment + "\n", encoding="utf-8")
        commands = []
        selections = []

        def execute(command, **_):
            commands.append(command)
            if command[0] == "git":
                return run_result(before)
            if runs_selected_tests(command):
                selections.append(Path(command[command.index("-I") + 1]).read_text())
            if "--show-only=json-v1" in command:
                listing = json.loads(self.listing())
                listing["tests"][0]["properties"] = [{"name": "FIXTURES_REQUIRED", "value": ["modules"]}]
                listing["tests"].append({"name": "cleanup", "properties": [{"name": "FIXTURES_CLEANUP", "value": ["modules"]}]})
                if "-I" in command:
                    listing["tests"] = [listing["tests"][0], listing["tests"][-1]]
                return run_result(json.dumps(listing))
            return run_result()

        with (
            mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute),
            mock.patch.dict(build_changed_guest_tests.os.environ, {"ANYPS5_CTEST_BASE_SHA": ChangedCTestVerdicts.base}),
        ):
            host_code = build_changed_guest_tests.host_only.main([str(build), str(changed)])
            self.assertFalse(any(cmd[0] == "cmake" for cmd in commands))
            code = build_changed_guest_tests.main([str(build), str(changed)])

        self.assertEqual(host_code, 0)
        self.assertEqual(code, 0)
        self.assertEqual(selections, ["0,0,0,1\n"])
        builds = [cmd[cmd.index("--target") + 1:] for cmd in commands if cmd[0] == "cmake"]
        self.assertEqual(builds, [["libs"], ["fixture", "guest_np_common_tests"]])

    def test_mixed_argument_bearing_and_argumentless_tests_all_run(self):
        build = self.fixture([
            self.target("guest_np_common_tests", source="core/libs/tests/GuestNp.cpp", fragment="libc.prx"),
            self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx"),
        ])
        calls = []
        selections = []
        def execute(cmd, **_):
            calls.append(cmd)
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(self.listing() if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            code = self.main(build, ["core/libs/tests/GuestNp.cpp", "core/libs/tests/Guest.cpp"])
        self.assertEqual(code, 0)
        run_cmd = [cmd for cmd in calls if cmd[0] == "ctest" and not any("--show-only" in part for part in cmd)][0]
        self.assertEqual(selections, ["0,0,0,1,2,3\n"])
        self.assertIn("--no-tests=error", run_cmd)
        self.assertIn("--repeat", run_cmd)
        self.assertEqual(run_cmd[run_cmd.index("--repeat") + 1], "until-pass:2")

    def test_cmake_wrapper_is_not_owned_by_its_guest_client_argument(self):
        build = self.fixture([
            self.target("guest_http_client_tests", source="core/libs/tests/HttpClient.cpp", fragment="libc.prx"),
            self.target("guest_avplayer_tests", source="core/libs/tests/AvPlayer.cpp", fragment="libc.prx"),
            self.target("avplayer_http_patched_modules_tests", source="core/libs/tests/AvPlayerHttpModules.cpp"),
            self.target("nid_patcher", source="core/nid_patcher/main.cpp"),
        ])
        listing = json.dumps({"tests": [
            {"name": "guest_http_client", "command": ["C:/b/tests/guest_http_client_tests.exe"]},
            {"name": "guest_avplayer", "command": ["C:/b/tests/guest_avplayer_tests.exe"]},
            {"name": "avplayer_http_patched_modules", "command": [
                "C:/cmake/bin/cmake.exe", "-DPATCHER=C:/b/nid_patcher.exe",
                "-P", "AvPlayerHttpModules.cmake", "--",
                "C:/b/tests/avplayer_http_patched_modules_tests.exe",
                "C:/b/tests/guest_http_client_tests.exe", "C:/b/tests/guest_avplayer_tests.exe",
            ]},
            {"name": "public_headers", "command": ["C:/python.exe", "test_public_headers.py"]},
        ]})
        selections = []
        builds = []
        def execute(cmd, **_):
            if cmd[0] == "cmake":
                builds.append(cmd[cmd.index("--target") + 1:])
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            code = self.main(build, ["core/libs/include/Changed.hpp"])
        self.assertEqual(code, 0)
        self.assertEqual(selections, ["0,0,0,1,2,3,4\n"])
        self.assertTrue(any("avplayer_http_patched_modules_tests" in batch for batch in builds))

    def test_a_header_change_also_runs_the_public_header_tests(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [
            {"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]},
            {"name": "public_headers", "command": ["C:/python.exe", "test_public_headers.py"]},
            {"name": "public_headers_compile_0", "command": ["C:/python.exe", "test_public_headers.py"]},
            {"name": "public_headers_compile_63", "command": ["C:/python.exe", "test_public_headers.py"]},
            {"name": "public_headers_manifest_other", "command": ["C:/python.exe", "x.py"]},
        ]})
        selections = []
        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(self.main(build, ["core/libs/prx/libSceXml/include/Xml.hpp"]), 0)
        self.assertEqual(selections, ["0,0,0,1,2,3,4\n"])

    def test_selects_guest_sources_in_git_nul_delimited_paths(self):
        source = "core/libs/tests/Café.cpp"
        build = self.fixture([self.target("guest_tests", source=source, fragment="libc.prx")])
        changed = Path(self.temporary.name) / "changed.txt"
        changed.write_bytes(("docs/file.md\0" + source + "\0").encode("utf-8"))
        with mock.patch.object(build_changed_guest_tests, "run") as run:
            self.assertEqual(build_changed_guest_tests.main([str(build), str(changed)]), 0)
        run.assert_called_once()
        self.assertEqual(run.call_args.args[1], ["guest_tests"])

    def test_a_changed_list_with_a_bom_keeps_the_first_path(self):
        build = self.fixture([self.target("guest_pad_tests", fragment="libc.prx")])
        listing = json.dumps({"tests": [
            {"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]},
            {"name": "public_headers", "command": ["C:/python.exe", "test_public_headers.py"]},
        ]})
        changed = Path(self.temporary.name) / "changed.txt"
        changed.write_bytes(b"\xef\xbb\xbfcore/libs/include/Changed.hpp\r\n")
        selections = []

        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")

        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(build_changed_guest_tests.main([str(build), str(changed)]), 0)
        self.assertEqual(selections, ["0,0,0,1,2\n"])

    def test_a_production_source_change_does_not_run_the_public_header_tests(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [{"name": "public_headers", "command": ["C:/python.exe", "x.py"]}]})
        selections = []
        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(self.main(build, ["core/libs/prx/libSceXml/src/Xml.cpp"]), 0)
        self.assertEqual(selections, [])

    def test_a_change_a_measured_library_is_built_from_runs_the_library_oracle(self):
        libc = {**self.target("libc", "SHARED_LIBRARY", "core/libs/prx/libc/src/Strings.cpp"), "dependencies": [{"id": "shared_code"}]}
        shared_code = self.target("shared_code", "STATIC_LIBRARY", "core/libs/shared/src/Text.cpp")
        other = self.target("libScePad", "SHARED_LIBRARY", "core/libs/prx/libScePad/src/Pad.cpp")
        replay = {**self.target("library_oracle_replay", source="tools/library-oracle/replay.cpp"), "dependencies": [{"id": "libc"}]}
        build = self.fixture([libc, shared_code, other, replay])
        listing = json.dumps({"tests": [
            {"name": "library_oracle", "command": ["C:/python.exe", "test_library_oracle.py"]},
            {"name": "library_oracle_libc", "command": ["C:/python.exe", "library_oracle.py", "libc", "--replay", "C:/b/tests/library_oracle_replay.exe"]},
            {"name": "library_oracles", "command": ["C:/python.exe", "x.py"]},
        ]})
        ran, built = [], []

        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                ran.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            if "--build" in cmd:
                built.extend(cmd[cmd.index("--target") + 1:])
            return run_result(listing if "--show-only=json-v1" in cmd else "")

        for path, runs in (("core/libs/prx/libc/src/Strings.cpp", True), ("core/libs/shared/src/Text.cpp", True), ("core/libs/prx/libc/CMakeLists.txt", True),
                           ("core/libs/tests/test_public_headers.py", True), ("core/libs/nid/src/PeNidPatcher.cpp", True),
                           ("tools/library-oracle/replay.cpp", True), ("tools/library-oracle/known.tsv", True), ("core/libs/prx/libScePad/src/Pad.cpp", False), ("core/libs/tests/Guest.cpp", False)):
            with self.subTest(path=path), mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), \
                    mock.patch.object(build_changed_guest_tests, "script_test_patterns", return_value=[]):
                ran.clear()
                built.clear()
                self.assertEqual(self.main(build, [path]), 0)
                self.assertEqual(ran, ["0,0,0,1,2\n"] if runs else [])
                self.assertEqual("library_oracle_replay" in built, runs)

    def test_a_missing_public_header_registration_is_an_error(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [{"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]}]})
        def execute(cmd, **_):
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(self.main(build, ["core/libs/prx/libSceXml/include/Xml.hpp"]), 1)

    def test_a_nid_change_runs_the_nid_script_tests(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [
            {"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]},
            {"name": "nid_gnu_hash", "command": ["C:/python.exe", "test_gnu_hash.py"]},
            {"name": "nid_patcher_native_paths", "command": ["C:/python.exe", "test_native_paths.py"]},
            {"name": "nidx_not_a_nid_test", "command": ["C:/python.exe", "x.py"]},
        ]})
        selections = []
        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(self.main(build, ["core/libs/nid/src/main.cpp"]), 0)
            self.assertEqual(self.main(build, ["core/libs/nid/tests/test_native_paths.py"]), 0)
        self.assertEqual(selections, ["0,0,0,2,3\n", "0,0,0,2,3\n"])

    def test_a_nid_change_builds_the_executable_behind_a_nid_test(self):
        build = self.fixture([
            self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx"),
            self.target("nid_buffer_validation_tests", source="core/libs/nid/tests/BufferValidation.cpp"),
        ])
        listing = json.dumps({"tests": [
            {"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]},
            {"name": "nid_buffer_validation", "command": []},
            {"name": "nid_gnu_hash", "command": ["C:/python.exe", "test_gnu_hash.py"]},
        ]})
        testfile = build / "core" / "libs" / "CTestTestfile.cmake"
        testfile.parent.mkdir(parents=True)
        (build / "CTestTestfile.cmake").write_text('subdirs("core/libs")\n', encoding="utf-8")
        testfile.write_text('add_test("guest_pad" "C:/b/tests/guest_pad_tests.exe")\n'
                            'add_test("nid_buffer_validation" "C:/b/tests/nid_buffer_validation_tests.exe")\n'
                            'set_tests_properties("nid_buffer_validation" PROPERTIES TIMEOUT "10")\n'
                            'add_test("nid_gnu_hash" "C:/python.exe" "test_gnu_hash.py")\n', encoding="utf-8")
        commands = []
        def execute(cmd, **_):
            commands.append(list(cmd))
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(self.main(build, ["core/libs/nid/src/main.cpp"]), 0)
        built = [target for cmd in commands if "--target" in cmd for target in cmd[cmd.index("--target") + 1:]]
        self.assertIn("nid_buffer_validation_tests", built)
        ran = [index for index, cmd in enumerate(commands) if runs_selected_tests(cmd)]
        builds = [index for index, cmd in enumerate(commands) if "--target" in cmd and "nid_buffer_validation_tests" in cmd]
        self.assertTrue(ran and builds and max(builds) < min(ran))

    def test_registered_commands_ignore_stale_testfiles(self):
        build = Path(self.temporary.name) / "tree"
        (build / "sub").mkdir(parents=True)
        (build / "stale").mkdir()
        (build / "CTestTestfile.cmake").write_text(
            'add_test("a b" "/x/a_tests" "arg \\"q\\"")\nsubdirs("sub")\n', encoding="utf-8")
        (build / "sub" / "CTestTestfile.cmake").write_text(
            '  add_test([=[nid_one]=] "/x/nid_one_tests")\nset_tests_properties("nid_one" PROPERTIES TIMEOUT "5")\n', encoding="utf-8")
        (build / "stale" / "CTestTestfile.cmake").write_text(
            'add_test("nid_one" "/old/nid_one_tests")\nadd_test("removed" "/old/removed_tests")\n', encoding="utf-8")
        self.assertEqual(build_changed_guest_tests.registered_test_commands(build), {
            "a b": ["/x/a_tests", 'arg "q"'], "nid_one": ["/x/nid_one_tests"]})

    def test_changed_python_wrapper_matches_its_absolute_source_path(self):
        root = Path(self.temporary.name).resolve()
        script = "core/libs/prx/libc/tests/GuestLibcxxVerboseAbort.py"
        absolute = (root / script).as_posix()
        other = (root / "other" / Path(script).name).as_posix()
        tests = [
            {"name": "guest_libcxx", "command": ["python", absolute, "/b/guest_libcxx_tests"]},
            {"name": "same_filename", "command": ["python", other]},
            {"name": "cmake_wrapper", "command": ["cmake", "-DSERVER=" + absolute, "-P", "run.cmake"]},
            {"name": "other_wrapper", "command": ["cmake", "-DSERVER=" + other, "-P", "run.cmake"]},
            {"name": "relative_wrapper", "command": ["cmake", "-DSERVER=" + script, "-P", "run.cmake"]},
            {"name": "guest_pad", "command": ["/b/guest_pad_tests"]},
        ]
        changes = [script, "core/libs/tests/Guest.cpp", "tools/Guest.py"]
        wrappers = build_changed_guest_tests.changed_python_wrappers(root, changes)
        self.assertEqual(wrappers, {root / script})
        with mock.patch.object(build_changed_guest_tests, "ctest_tests", return_value=tests):
            self.assertEqual(build_changed_guest_tests.script_test_indices(root / "build", (), wrappers), [1, 3])

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ctest") and shutil.which("ninja")
                         and (shutil.which("gcc") or shutil.which("cc")), "requires CMake, CTest, Ninja and a C compiler")
    def test_changed_python_wrapper_runs_only_its_cases_and_builds_both_executables(self):
        source = Path(self.temporary.name)
        build = source / "build"
        script = "core/libs/tests/test_timed_join_imports.py"
        wrapper = source / script
        wrapper.parent.mkdir(parents=True)
        wrapper.write_text(
            "from pathlib import Path\n"
            "import subprocess\n"
            "import sys\n"
            "subprocess.run([sys.argv[1]], check=True)\n"
            "subprocess.run([sys.argv[3]], check=True)\n"
            "Path(sys.argv[2]).touch()\n", encoding="utf-8")
        (source / "CMakeLists.txt").write_text(
            """cmake_minimum_required(VERSION 3.20)
project(ChangedWrapper LANGUAGES C)
enable_testing()
add_custom_target(libs)
add_executable(relinker EXCLUDE_FROM_ALL main.c)
add_executable(guest_timed_join_tests EXCLUDE_FROM_ALL main.c)
foreach(provider libkernel_sys libkernel_web)
    add_test(NAME guest_timed_join_import_${provider} COMMAND "${wrapper_python}"
        "${CMAKE_CURRENT_SOURCE_DIR}/core/libs/tests/test_timed_join_imports.py"
        $<TARGET_FILE:relinker> ${provider} $<TARGET_FILE:guest_timed_join_tests>)
endforeach()
add_test(NAME unrelated COMMAND "${wrapper_python}" -c "raise SystemExit(1)" $<TARGET_FILE:relinker>)
""", encoding="utf-8")
        (source / "main.c").write_text("int main(void) { return 0; }\n", encoding="utf-8")
        query = build / ".cmake" / "api" / "v1" / "query" / "codemodel-v2"
        query.parent.mkdir(parents=True)
        query.touch()
        compiler = shutil.which("gcc") or shutil.which("cc")
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        f"-DCMAKE_C_COMPILER={compiler}", f"-Dwrapper_python={Path(sys.executable).as_posix()}"],
                       check=True, capture_output=True, text=True)
        self.assertEqual(self.main(build, [script]), 0)
        for provider in ("libkernel_sys", "libkernel_web"):
            self.assertTrue((build / provider).is_file(), provider)

    def test_registered_commands_preserve_empty_arguments(self):
        build = Path(self.temporary.name)
        (build / "CTestTestfile.cmake").write_text(
            'add_test([=[fixture]=] "/x/fixture" "" [=[]=] tail "")\n', encoding="utf-8")
        self.assertEqual(build_changed_guest_tests.registered_test_commands(build),
                         {"fixture": ["/x/fixture", "", "", "tail", ""]})

    def test_a_change_outside_nid_does_not_run_the_nid_script_tests(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [{"name": "nid_gnu_hash", "command": ["C:/python.exe", "x.py"]}]})
        selections = []
        def execute(cmd, **_):
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            self.assertEqual(self.main(build, ["core/libs/prx/libSceXml/src/Xml.cpp"]), 0)
        self.assertEqual(selections, [])

    def test_a_missing_nid_registration_is_an_error(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [{"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]}]})
        def execute(cmd, **_):
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(self.main(build, ["core/libs/nid/src/main.cpp"]), 1)

    def test_nid_inputs(self):
        for path in ("core/libs/nid/src/main.cpp", "core/libs/nid/tests/test_gnu_hash.py", "core/libs/CMakeLists.txt", "3rdparty/ZArchive"):
            with self.subTest(path=path):
                self.assertTrue(build_changed_guest_tests.checks_nid([path]))
        for path in ("core/libs/prx/libSceXml/src/Xml.cpp", "core/libs/tests/Guest.cpp", "core/relinker/R.cpp", "README.md"):
            with self.subTest(path=path):
                self.assertFalse(build_changed_guest_tests.checks_nid([path]))

    def test_script_test_indices_are_one_based_sorted_and_unmatched_pattern_raises(self):
        listing = json.dumps({"tests": [{"name": "nid_b"}, {"name": "guest"}, {"name": "public_headers"}, {"name": "nid_a"}]})
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", return_value=run_result(listing)) as run:
            self.assertEqual(build_changed_guest_tests.script_test_indices(
                "build", [build_changed_guest_tests.NID_TESTS, build_changed_guest_tests.PUBLIC_HEADER_TESTS]), [1, 3, 4])
            with self.assertRaises(ValueError):
                build_changed_guest_tests.script_test_indices("build", [build_changed_guest_tests.re.compile("^absent$")])
        self.assertEqual(run.call_args.kwargs["encoding"], "utf-8")

    def test_public_header_inputs(self):
        for path in ("core/libs/prx/libSceXml/include/Xml.hpp", "core/libs/include/X.h", "core/libs/tests/test_public_headers.py",
                     "tools/nid_names.py", "core/libs/CMakeLists.txt", "3rdparty/ZArchive"):
            with self.subTest(path=path):
                self.assertTrue(build_changed_guest_tests.checks_public_headers([path]))
        for path in ("core/libs/prx/libSceXml/src/Xml.cpp", "core/libs/tests/Guest.cpp", "core/relinker/include/R.hpp", "README.md"):
            with self.subTest(path=path):
                self.assertFalse(build_changed_guest_tests.checks_public_headers([path]))

    def test_output_log_reaches_the_ctest_run(self):
        build = self.fixture([self.target("guest_pad_tests", fragment="libc.prx")])
        changed = Path(self.temporary.name) / "changed.txt"
        changed.write_text("core/libs/tests/Guest.cpp", encoding="utf-8")
        calls = []
        def execute(cmd, **_):
            calls.append(cmd)
            return run_result(self.listing() if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            code = build_changed_guest_tests.main([str(build), str(changed), "--output-log", "ctest.log"])
        self.assertEqual(code, 0)
        run_cmd = [cmd for cmd in calls if runs_selected_tests(cmd)]
        self.assertEqual(len(run_cmd), 1)
        self.assertEqual(run_cmd[0][run_cmd[0].index("--output-log") + 1], "ctest.log")

    def test_large_selection_fits_windows_commands_and_preserves_every_test(self):
        selected = ["guest_" + "long_name_" * 8 + str(index) for index in range(600)]
        tests = [{"name": "unrelated", "command": ["other.exe"]}]
        tests += [{"name": f"case [{index}].+ \U0001f600", "command": [f"C:/b/{name}.exe"]}
                  for index, name in enumerate(selected)]
        listing = json.dumps({"tests": tests})
        calls = []
        seen_indices = []
        def execute(cmd, **_):
            length = len(subprocess.list2cmdline(cmd).encode("utf-16-le")) // 2
            if length >= 32767:
                raise OSError(206, "Windows command line is too long")
            calls.append(cmd)
            if runs_selected_tests(cmd):
                content = Path(cmd[cmd.index("-I") + 1]).read_text()
                seen_indices.extend(map(int, content.split(",")[3:]))
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), \
                mock.patch("select_tests.sys.platform", "win32"):
            build_changed_guest_tests.run(Path(self.temporary.name), selected, {name: name for name in selected})
        builds = [cmd[cmd.index("--target") + 1:] for cmd in calls if cmd[0] == "cmake"]
        self.assertEqual(builds[0], ["libs"])
        self.assertGreater(len(builds), 2)
        self.assertEqual([name for batch in builds[1:] for name in batch], selected)
        self.assertEqual(seen_indices, list(range(2, len(tests) + 1)))
        self.assertEqual(len([cmd for cmd in calls if runs_selected_tests(cmd)]), 1)

    @unittest.skipUnless(shutil.which("ctest"), "CTest is required to run the selected tests")
    def test_ctest_index_file_runs_every_resolved_test(self):
        build = Path(self.temporary.name) / "ctest-build"
        build.mkdir()
        python = Path(sys.executable).as_posix()
        body = 'add_test("unrelated" "cmake" "-E" "touch" "unrelated")\n'
        for index in range(11):
            body += f'add_test("selected [{index}].+" "{python}" "-c" "open(\'ran-{index}\', \'w\')")\n'
        (build / "CTestTestfile.cmake").write_text(body)
        real_run = subprocess.run
        def execute(cmd, **kwargs):
            if cmd[0] == "cmake":
                return run_result()
            return real_run(cmd, **{**kwargs, "capture_output": True})
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            target = {"name": "python_target", "artifacts": [{"path": python}]}
            build_changed_guest_tests.run(build, ["python_target"], build_changed_guest_tests.target_artifact_names(target))
        self.assertEqual(sorted(path.name for path in build.glob("ran-*")), sorted(f"ran-{index}" for index in range(11)))
        self.assertFalse((build / "unrelated").exists())

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ctest"), "CMake and CTest are required")
    def test_changed_fixture_setup_runs_its_consumer(self):
        build = Path(self.temporary.name)
        python = Path(sys.executable).as_posix()
        cmake = Path(shutil.which("cmake")).as_posix()
        (build / "CTestTestfile.cmake").write_text(
            f'add_test(setup "{python}" -c "open(\'fixture\', \'w\').close()")\n'
            'set_tests_properties(setup PROPERTIES FIXTURES_SETUP artifact)\n'
            f'add_test(consumer "{cmake}" -E false)\n'
            'set_tests_properties(consumer PROPERTIES FIXTURES_REQUIRED artifact)\n'
            f'add_test(unrelated "{cmake}" -E touch unrelated)\n', encoding="utf-8")
        real_run = subprocess.run

        def execute(cmd, **kwargs):
            if cmd[0] == "cmake":
                return run_result()
            return real_run(cmd, **{**kwargs, "capture_output": True, "text": True})

        target = {"name": "fixture_target", "artifacts": [{"path": python}]}
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            with self.assertRaises(subprocess.CalledProcessError) as failure:
                build_changed_guest_tests.run(build, ["fixture_target"],
                                              build_changed_guest_tests.target_artifact_names(target))
        self.assertIn("consumer", failure.exception.stdout)
        self.assertTrue((build / "fixture").exists())
        self.assertFalse((build / "unrelated").exists())

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ctest") and shutil.which("ninja")
                         and (shutil.which("gcc") or shutil.which("cc")), "requires CMake, CTest, Ninja and a C compiler")
    def test_fresh_fixture_schedule_builds_required_setup_and_cleanup(self):
        source = Path(self.temporary.name)
        build = source / "build"
        (source / "CMakeLists.txt").write_text(
            """cmake_minimum_required(VERSION 3.20)
project(FixtureSchedule LANGUAGES C)
enable_testing()
add_custom_target(libs)
foreach(target producer aux_producer validator verifier cleaner unrelated)
    add_executable(${target} EXCLUDE_FROM_ALL marker.c)
endforeach()
add_test(NAME produce COMMAND producer artifact)
add_test(NAME prepare_aux COMMAND aux_producer auxiliary)
add_test(NAME validate COMMAND validator validated artifact auxiliary)
add_test(NAME verify COMMAND verifier verified validated)
add_test(NAME clean COMMAND cleaner cleaned verified)
add_test(NAME unrelated COMMAND unrelated unrelated)
set_tests_properties(produce PROPERTIES FIXTURES_SETUP artifact)
set_tests_properties(prepare_aux PROPERTIES FIXTURES_SETUP auxiliary)
set_tests_properties(validate PROPERTIES FIXTURES_REQUIRED "artifact;auxiliary" FIXTURES_SETUP validated)
set_tests_properties(verify PROPERTIES FIXTURES_REQUIRED "artifact;validated")
set_tests_properties(clean PROPERTIES FIXTURES_CLEANUP artifact)
""", encoding="utf-8")
        (source / "marker.c").write_text(
            """#include <stdio.h>
int main(int argc, char **argv) {
    for (int i = 2; i < argc; ++i) {
        FILE *input = fopen(argv[i], "r");
        if (!input) return 1;
        fclose(input);
    }
    FILE *marker = fopen(argv[1], "w");
    if (!marker) return 1;
    return fclose(marker);
}
""", encoding="utf-8")
        compiler = Path(shutil.which("gcc") or shutil.which("cc")).as_posix()
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        f"-DCMAKE_C_COMPILER={compiler}"], check=True, capture_output=True)
        targets = {name: name for name in ("producer", "aux_producer", "validator", "verifier", "cleaner", "unrelated")}
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            build_changed_guest_tests.run(build, ["producer"], targets)
        report = output.getvalue()
        self.assertIn("(owner_targets=5, additional_owner_targets=4)", report)
        self.assertRegex(report, r"\[ci-timing\] build additional test owners: \d+\.\d s \(requested_targets=4, batches=1\)")
        self.assertIn("(scheduled_tests=5, selected_indices=3)", report)
        self.assertRegex(report, r"(?m)^\[ci-timing\] total: \d+\.\d s$")
        for marker in ("artifact", "auxiliary", "validated", "verified", "cleaned"):
            self.assertTrue((build / marker).is_file(), marker)
        self.assertFalse((build / "unrelated").exists())

    @unittest.skipUnless(shutil.which("ctest"), "CTest is required to run the selected tests")
    def test_changed_host_fixture_runs_its_cases_and_propagates_failure(self):
        host = self.target("host_tests", source="core/libs/tests/Host.cpp")
        python = Path(sys.executable).as_posix()
        host["artifacts"] = [{"path": python}]
        build = self.fixture([host])
        real_run = subprocess.run
        builds = []

        def execute(cmd, **kwargs):
            if cmd[0] == "cmake":
                builds.append(cmd[cmd.index("--target") + 1:])
                return run_result()
            return real_run(cmd, **{**kwargs, "capture_output": True})

        for failing in (False, True):
            with self.subTest(failing=failing):
                body = 'add_test("unrelated" "cmake" "-E" "touch" "unrelated")\n'
                for index in range(2):
                    marker = f"ran-host-{index}"
                    (build / marker).unlink(missing_ok=True)
                    status = int(failing and index == 1)
                    code = f"open('{marker}', 'w').close(); raise SystemExit({status})"
                    body += f'add_test("host [{index}].+" "{python}" "-c" "{code}")\n'
                (build / "CTestTestfile.cmake").write_text(body)
                with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
                    result = self.main(build, ["core/libs/tests/Host.cpp"])
                self.assertEqual(result, int(failing))
                self.assertTrue(all((build / f"ran-host-{index}").exists() for index in range(2)))
                self.assertFalse((build / "unrelated").exists())
        self.assertEqual(builds, [["host_tests"], ["host_tests"]])

    def test_changed_shared_test_library_selects_registered_commands_and_builds_their_inputs(self):
        source = "core/libs/tests/SharedFixture.cpp"
        fixture = self.target("fixture", "SHARED_LIBRARY", source)
        fixture["artifacts"] = [{"path": "modules/fixture.prx"}]
        companion = self.target("companion", "MODULE_LIBRARY", "core/libs/tests/Companion.cpp")
        companion["artifacts"] = [{"path": "modules/companion.prx"}]
        runner = self.target("runner", source="core/relinker/Runner.cpp")
        build = self.fixture([fixture, companion, runner])
        program = (build / "tests/runner.exe").as_posix()
        library = (build / "modules/fixture.prx").as_posix()
        other = (build / "elsewhere/fixture.prx").as_posix()
        dependency = (build / "modules/companion.prx").as_posix()
        names = ["argument.one", "argument[2]", "unrelated"]
        (build / "CTestTestfile.cmake").write_text(
            f'add_test("argument.one" "{program}" "{library}" "{dependency}")\n'
            f'add_test("argument[2]" "{program}" "-DLIB={library}")\n'
            f'add_test("unrelated" "{program}" "{other}")\n', encoding="utf-8")
        builds, selections = [], []

        def execute(command, **kwargs):
            if "--target" in command:
                builds.append(command[command.index("--target") + 1:])
            elif "--show-only=json-v1" in command:
                scheduled = names[:2] if "-I" in command else names
                return run_result(json.dumps({"tests": [{"name": name} for name in scheduled]}))
            elif runs_selected_tests(command):
                selections.append(Path(command[command.index("-I") + 1]).read_text())
            return run_result()

        output = io.StringIO()
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), contextlib.redirect_stdout(output):
            self.assertEqual(self.main(build, [source]), 0)
        self.assertEqual(selections, ["0,0,0,1,2\n"])
        self.assertEqual(builds, [["companion", "fixture", "runner"]])
        self.assertIn("additional_owner_targets=3", output.getvalue())
        self.assertIn("selected_indices=2", output.getvalue())

    def test_a_production_only_change_still_builds_libs_and_runs_nothing(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        calls = []
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=lambda cmd, **_: calls.append(cmd) or run_result()):
            code = self.main(build, ["core/libs/prx/libc/src/FloatBuiltins.cpp"])
        self.assertEqual(code, 0)
        self.assertIn(["cmake", "--build", str(build), "--parallel", "3", "--target", "libs"], calls)
        self.assertFalse([cmd for cmd in calls if cmd[0] == "ctest"])

    def test_a_test_only_change_skips_the_full_library_build(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        calls = []
        def execute(cmd, **_):
            calls.append(cmd)
            return run_result(self.listing() if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            code = self.main(build, ["core/libs/tests/Guest.cpp"])
        self.assertEqual(code, 0)
        builds = [cmd[cmd.index("--target") + 1:] for cmd in calls if cmd[0] == "cmake" and "--target" in cmd]
        flattened = [name for batch in builds for name in batch]
        self.assertNotIn("libs", flattened)
        self.assertIn("guest_pad_tests", flattened)
        self.assertTrue([cmd for cmd in calls if cmd[0] == "ctest" and "--show-only=json-v1" not in cmd])

    def test_changed_product_library_selects_runtime_loaders(self):
        source = "core/libs/prx/libc/src/specifics/windows/CrashReport.cpp"
        libc = self.target("libc", "SHARED_LIBRARY", source)
        libc["artifacts"] = [{"path": "libs/unpatched/libc.prx"}]
        pad = self.target("libScePad", "SHARED_LIBRARY", "core/libs/prx/libScePad/Export.cpp")
        pad["artifacts"] = [{"path": "libs/unpatched/libScePad.prx"}]
        loader = self.target("windows_crash_text_tests", source="core/libs/tests/WindowsCrashText.cpp")
        ordered = self.target("ordered_tests")
        for target in (loader, ordered):
            target["dependencies"] = [{"id": "libc"}]
        build = self.fixture([libc, pad, loader, ordered])
        program = (build / "tests/windows_crash_text_tests.exe").as_posix()
        library = (build / "libs/unpatched/libc.prx").as_posix()
        (build / "CTestTestfile.cmake").write_text(
            f'add_test("windows_crash_text" "{program}" "{library}")\n'
            f'add_test("windows_crash_in_page" "{program}" "{library}" "in-page")\n'
            f'add_test("pad" "{program}" "{build.as_posix()}/libs/unpatched/libScePad.prx")\n'
            f'add_test("ordered" "{build.as_posix()}/tests/ordered_tests.exe")\n', encoding="utf-8")
        root, targets = build_changed_guest_tests.host_only.read_reply(build.resolve())
        self.assertEqual(build_changed_guest_tests.core_lib_test_targets(root, targets, [source]), [])
        required = build_changed_guest_tests.shared_library_test_inputs(build, root, targets, [source])
        self.assertEqual(required, {"windows_crash_text": {"libc", "windows_crash_text_tests"},
                                    "windows_crash_in_page": {"libc", "windows_crash_text_tests"}})

    def test_a_product_source_change_builds_only_its_owning_library(self):
        product = self.target("libScePad", "SHARED_LIBRARY", "core/libs/prx/libScePad/Export.cpp")
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        build = self.fixture([product, guest])
        calls = []
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=lambda cmd, **_: calls.append(cmd) or run_result()):
            code = self.main(build, ["core/libs/prx/libScePad/Export.cpp"])
        self.assertEqual(code, 0)
        builds = [cmd[cmd.index("--target") + 1:] for cmd in calls if cmd[0] == "cmake" and "--target" in cmd]
        self.assertEqual(builds, [["libScePad"]])
        self.assertFalse([cmd for cmd in calls if cmd[0] == "ctest"])

    def test_library_build_plan_scopes_to_changed_product_libraries(self):
        product = self.target("libScePad", "SHARED_LIBRARY", "core/libs/prx/libScePad/Export.cpp")
        build = self.fixture([product])
        source_root, targets = build_changed_guest_tests.host_only.read_reply(build.resolve())

        def plan(changed):
            return build_changed_guest_tests.library_build_plan(source_root, targets, changed)

        self.assertEqual(plan(None), (True, set()))
        self.assertEqual(plan(["core/libs/tests/Guest.cpp"]), (False, set()))
        self.assertEqual(plan(["core/libs/prx/libScePad/Export.cpp"]), (False, {"libScePad"}))
        self.assertEqual(plan(["core/libs/prx/libScePad/include/Pad.hpp"]), (True, set()))
        self.assertEqual(plan(["CMakeLists.txt"]), (True, set()))
        self.assertEqual(plan(["3rdparty/ZArchive"]), (True, set()))
        self.assertEqual(plan(["core/libs/prx/Other/Source.cpp"]), (True, set()))
        self.assertEqual(plan(["core/libs/prx/libScePad/tests/Test.cpp"]), (False, set()))

    def test_selected_target_with_a_renamed_executable_runs_its_ctest(self):
        guest = self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")
        guest["artifacts"] = [{"path": "tests/pad-renamed.exe"}]
        build = self.fixture([guest])
        listing = json.dumps({"tests": [{"name": "guest_pad", "command": ["C:/b/tests/pad-renamed.exe"]}]})
        calls = []
        selections = []
        def execute(cmd, **_):
            calls.append(cmd)
            if runs_selected_tests(cmd):
                selections.append(Path(cmd[cmd.index("-I") + 1]).read_text())
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute):
            code = self.main(build, ["core/libs/tests/Guest.cpp"])
        self.assertEqual(code, 0)
        commands = [cmd for cmd in calls if cmd[0] == "ctest" and "--show-only=json-v1" not in cmd]
        self.assertEqual(len(commands), 1)
        self.assertEqual(selections, ["0,0,0,1\n"])

    def test_reports_every_phase_even_when_ctest_fails(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        listing = json.dumps({"tests": [{"name": "guest_pad", "command": ["C:/b/tests/guest_pad_tests.exe"]}]})
        output = io.StringIO()
        def execute(cmd, **_):
            if cmd[0] == "ctest" and "--show-only=json-v1" not in cmd:
                raise subprocess.CalledProcessError(8, cmd)
            return run_result(listing if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), \
                contextlib.redirect_stdout(output):
            code = self.main(build, ["core/libs/tests/Guest.cpp"])
        self.assertEqual(code, 1)
        reported = output.getvalue()
        self.assertIn("[ci-timing] build libraries:", reported)
        self.assertIn("[ci-timing] build selected test targets: ", reported)
        self.assertIn("[ci-timing] ctest discovery: ", reported)
        self.assertIn("[ci-timing] ctest: ", reported)

    def test_an_unrelated_change_runs_nothing(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        calls = []
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=lambda cmd, **_: calls.append(cmd) or run_result()):
            code = self.main(build, ["core/relinker/codegen/src/Amd64OnlyConverter.cpp"])
        self.assertEqual(code, 0)
        self.assertEqual(calls, [])

    def test_partial_target_to_test_coverage_is_rejected(self):
        build = self.fixture([
            self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx"),
            self.target("guest_unregistered_tests", source="core/libs/tests/GuestUnregistered.cpp", fragment="libc.prx"),
        ])
        calls = []
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=lambda cmd, **_: calls.append(cmd) or run_result(self.listing() if "--show-only=json-v1" in cmd else "")):
            code = self.main(build, ["core/libs/tests/Guest.cpp", "core/libs/tests/GuestUnregistered.cpp"])
        self.assertEqual(code, 1)
        self.assertFalse([cmd for cmd in calls if cmd[0] == "ctest" and not any("--show-only" in part for part in cmd)])

    def test_a_ctest_failure_propagates(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        def fail(cmd, **_):
            if cmd[0] == "ctest" and "--show-only=json-v1" not in cmd:
                raise subprocess.CalledProcessError(2, cmd)
            return run_result(self.listing() if "--show-only=json-v1" in cmd else "")
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=fail):
            code = self.main(build, ["core/libs/tests/Guest.cpp"])
        self.assertEqual(code, 1)

    def test_a_libs_build_failure_propagates(self):
        build = self.fixture([self.target("guest_pad_tests", source="core/libs/tests/Guest.cpp", fragment="libc.prx")])
        with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=subprocess.CalledProcessError(2, "cmake")):
            code = self.main(build, ["core/libs/prx/libc/src/FloatBuiltins.cpp"])
        self.assertEqual(code, 1)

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
            self.assertEqual(build_changed_guest_tests.main([str(loop)]), 1)
        self.assertIn("no CMake File API index", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())


class ArtifactOwnerNames(unittest.TestCase):
    def test_dotted_artifact_names_keep_non_executable_suffixes(self):
        target = {"name": "guest_target", "artifacts": [{"path": "tests/guest.check"}]}
        aliases = build_changed_guest_tests.target_artifact_names(target)
        self.assertEqual(build_changed_guest_tests.test_owner(["/build/tests/guest.check"], aliases), "guest_target")
        self.assertIsNone(build_changed_guest_tests.test_owner(["/build/tests/guest.other"], aliases))
        self.assertIsNone(build_changed_guest_tests.test_owner(["/build/tests/guest.check"], {"guest": "unrelated"}))

    def test_dotted_windows_artifact_names_remove_only_exe(self):
        target = {"name": "guest_target", "artifacts": [{"path": "tests/guest.check.EXE"}]}
        aliases = build_changed_guest_tests.target_artifact_names(target)
        self.assertEqual(build_changed_guest_tests.test_owner(["C:/build/tests/guest.check.EXE"], aliases), "guest_target")
        self.assertEqual(build_changed_guest_tests.test_owner(["python", "C:/build/tests/guest.check.EXE"], aliases), "guest_target")


class ChangeClassification(unittest.TestCase):
    def test_reaches_libs_only_for_library_and_build_inputs(self):
        for path in ("CMakeLists.txt", "core/libs/a.cpp", ".github/workflows/build.yml", "tools/x.py"):
            self.assertTrue(build_changed_guest_tests.reaches_libs([path]), path)
        self.assertFalse(build_changed_guest_tests.reaches_libs(["docs/readme.md", "core/other/a.cpp"]))
        self.assertFalse(build_changed_guest_tests.reaches_libs([]))

    def test_script_test_patterns_follow_the_changed_inputs(self):
        patterns = build_changed_guest_tests.script_test_patterns
        self.assertEqual(patterns(["docs/readme.md"]), [])
        self.assertEqual(patterns(["core/libs/nid/a.cpp"]), [build_changed_guest_tests.NID_TESTS])
        self.assertEqual(
            patterns(["CMakeLists.txt"]),
            [build_changed_guest_tests.PUBLIC_HEADER_TESTS, build_changed_guest_tests.NID_TESTS])

    def test_test_owner_of_an_empty_command_is_none(self):
        self.assertIsNone(build_changed_guest_tests.test_owner([], {"guest": "guest"}))

class CoreLibTestTargetsTests(unittest.TestCase):
    def test_guest_and_host_only_targets_are_merged_sorted_and_deduplicated(self):
        root, targets, changed = Path("root"), {"t": {}}, ["core/libs/x.cpp"]
        with mock.patch.object(build_changed_guest_tests, "guest_test_targets", return_value=["beta", "Alpha", "shared"]) as guest, \
                mock.patch.object(build_changed_guest_tests.host_only, "host_only_test_targets", return_value=["shared", "alpha2"]) as host:
            result = build_changed_guest_tests.core_lib_test_targets(root, targets, changed)
        self.assertEqual(result, ["Alpha", "alpha2", "beta", "shared"])
        guest.assert_called_once_with(root, targets, changed)
        host.assert_called_once_with(root, targets, changed)

    def test_changed_paths_default_to_none(self):
        with mock.patch.object(build_changed_guest_tests, "guest_test_targets", return_value=[]) as guest, \
                mock.patch.object(build_changed_guest_tests.host_only, "host_only_test_targets", return_value=[]) as host:
            self.assertEqual(build_changed_guest_tests.core_lib_test_targets(Path("root"), {}), [])
        guest.assert_called_once_with(Path("root"), {}, None)
        host.assert_called_once_with(Path("root"), {}, None)


class ScheduledTestOwnersTests(unittest.TestCase):
    TARGETS = {"alpha": "Alpha", "beta": "beta"}

    def owners(self, tests, registered):
        with mock.patch.object(build_changed_guest_tests.subprocess, "run") as run, \
                mock.patch.object(build_changed_guest_tests, "registered_test_commands", return_value=registered):
            run.return_value.stdout = json.dumps({"tests": tests})
            owners = build_changed_guest_tests.scheduled_test_owners(Path("build"), "indices.txt", self.TARGETS)
        self.assertEqual(run.call_args.args[0], ["ctest", "--test-dir", "build", "--show-only=json-v1", "-I", "indices.txt"])
        return owners

    def test_scheduled_tests_contribute_owners(self):
        tests = [
            {"name": "py_beta", "command": ["python", "bin/beta.exe"]},
            {"name": "py_alpha", "command": ["python", "bin/alpha.exe"]},
        ]
        self.assertEqual(self.owners(tests, {}), ({"Alpha", "beta"}, 2))

    def test_registered_commands_are_used_when_the_listed_command_has_no_owner(self):
        tests = [{"name": "py_beta", "command": ["python", "script.py"]}, {"name": "unbuilt"}]
        tool = (Path.cwd() / "bin/alpha.exe").as_posix()
        registered = {"py_beta": ["python", "bin/beta.exe"], "unbuilt": ["cmake", f"-DTOOL={tool}", "-P", "verify.cmake"]}
        self.assertEqual(self.owners(tests, registered), ({"Alpha", "beta"}, 2))
        self.assertEqual(self.owners(tests, {}), (set(), 2))

    def test_owner_is_reported_once(self):
        tests = [{"name": "py_a", "command": ["bin/alpha.exe"]}, {"name": "py_b", "command": ["bin/alpha.exe", "--x"]}]
        self.assertEqual(self.owners(tests, {}), ({"Alpha"}, 2))


class CtestResolutionsTests(unittest.TestCase):
    TARGETS = {"alpha": "alpha", "beta": "beta"}

    def resolve(self, tests, **kwargs):
        with mock.patch.object(build_changed_guest_tests.subprocess, "run") as run:
            run.return_value.stdout = json.dumps({"tests": tests})
            result = build_changed_guest_tests.ctest_resolutions(Path("build"), self.TARGETS, **kwargs)
        self.assertEqual(run.call_args.args[0], ["ctest", "--test-dir", "build", "--show-only=json-v1"])
        return result

    def ctest_entries(self):
        return [
            {"name": "a1", "command": ["bin/alpha.exe"]},
            {"name": "b1", "command": ["cmake", "-P", "x.cmake", "--", "bin/beta.exe"]},
            {"name": "unknown", "command": ["bin/other.exe"]},
            {"name": "c1", "command": ["bin/alpha.exe", "bin/beta.exe"]},
        ]

    def test_every_test_with_a_known_owner_is_resolved_with_its_position(self):
        self.assertEqual(self.resolve(self.ctest_entries()), {"a1": ("alpha", 1), "b1": ("beta", 2), "c1": ("alpha", 4)})

    def test_cmake_env_preserves_the_owner_before_an_application_separator(self):
        tests = [
            {"name": "env_application_separator", "command": [
                "C:/Tools/cmake.exe", "-E", "env", "--modify", "MODE=set:bin/beta.exe",
                "bin/alpha.exe", "--", "bin/beta.exe"]},
            {"name": "env_wrapper_separator", "command": [
                "C:/Tools/cmake.exe", "-E", "env", "--unset=MODE", "--", "bin/beta.exe", "--", "sample"]},
        ]
        self.assertEqual(self.resolve(tests), {"env_application_separator": ("alpha", 1), "env_wrapper_separator": ("beta", 2)})

    def test_selection_matches_the_owner_or_a_referenced_target(self):
        self.assertEqual(self.resolve(self.ctest_entries(), selected={"beta"}), {"b1": ("beta", 2), "c1": ("alpha", 4)})
        self.assertEqual(self.resolve(self.ctest_entries(), selected=set()), {})

    def test_fixture_consumers_can_set_up_fixtures(self):
        tests = [
            {"name": "first", "command": ["bin/alpha.exe"],
             "properties": [{"name": "FIXTURES_SETUP", "value": ["first_artifact"]}]},
            {"name": "second", "properties": [{"name": "FIXTURES_REQUIRED", "value": ["first_artifact"]},
                                               {"name": "FIXTURES_SETUP", "value": ["second_artifact"]}]},
            {"name": "third", "command": ["cmake", "-P", "verify.cmake"],
             "properties": [{"name": "FIXTURES_REQUIRED", "value": ["second_artifact"]}]},
            {"name": "unrelated", "command": ["cmake", "-P", "verify.cmake"]},
        ]
        self.assertEqual(self.resolve(tests, selected={"alpha"}),
                         {"first": ("alpha", 1), "second": (None, 2), "third": (None, 3)})

    def test_document_without_tests_resolves_nothing(self):
        self.assertEqual(self.resolve([]), {})


class NinjaBuildTimings(unittest.TestCase):
    def test_only_lists_the_ten_slowest_new_commands_after_log_compaction(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            log = build / ".ninja_log"
            header = b"# ninja log v7\n"
            old = b"1\t9000\t123\told.obj\t1a\n"
            log.write_bytes(header + old * 2)
            previous = build_changed_guest_tests.ninja_log_entries(build)
            rows = [f"5\t{5 + i}\t123\tstep {i}.obj\t{i:x}\n".encode() for i in range(12)]
            log.write_bytes(header + old + b"".join(rows) + b"5\t16\t124\tsecond output.lib\tb\n"
                            + b"99\t0\t123\tbackwards.obj\tc\n" + b"0\t99000\t123\tpartial.obj\td")
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                build_changed_guest_tests.report_ninja_steps(build, previous, "libs")
            self.assertEqual(output.getvalue().splitlines(),
                             [f"[ci-timing] libs Ninja step: {i} ms 'step {i}.obj'" for i in range(11, 1, -1)])

    def test_each_build_phase_reports_its_own_completed_commands_after_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            log = build / ".ninja_log"
            phases = {"libs": "libs", "selected": "selected test targets", "additional": "additional test owners"}
            for failing in phases:
                with self.subTest(failing=failing):
                    log.write_bytes(b"# ninja log v5\n1\t9000\t23\tprepass.obj\tff\n")
                    expected = []

                    def execute(command, **_):
                        self.assertEqual(command[0], "cmake")
                        target = command[-1]
                        with log.open("ab") as stream:
                            stream.write(f"3\t15\t23\t{target}.obj\t{len(expected):x}\n".encode())
                        expected.append(f"[ci-timing] {phases[target]} Ninja step: 12 ms '{target}.obj'")
                        if target == failing:
                            raise subprocess.CalledProcessError(7, command)

                    output = io.StringIO()
                    with mock.patch.object(build_changed_guest_tests.subprocess, "run", side_effect=execute), \
                            mock.patch.object(build_changed_guest_tests, "ctest_resolutions", return_value={"test": ("selected", 1)}), \
                            mock.patch.object(build_changed_guest_tests, "scheduled_test_owners", return_value=({"additional"}, 1)), \
                            contextlib.redirect_stdout(output), self.assertRaises(subprocess.CalledProcessError) as error:
                        build_changed_guest_tests.run(build, ["selected"], {})
                    self.assertEqual(error.exception.returncode, 7)
                    self.assertEqual(error.exception.cmd[-1], failing)
                    self.assertEqual([line for line in output.getvalue().splitlines() if "Ninja step:" in line], expected)


class CtestReferenceTests(unittest.TestCase):
    def test_dotted_aliases_resolve_by_their_full_name(self):
        targets = {"host": "host", "client": "client", "client.debug": "client.debug"}
        tests = [
            {"name": "dotted", "command": ["/build/client.debug"]},
            {"name": "dotted_exe", "command": ["/build/client.debug.exe"]},
            {"name": "host_wrapper", "command": ["/build/host", "/build/client.debug"]},
            {"name": "plain", "command": ["/build/client"]},
        ]
        with mock.patch.object(build_changed_guest_tests, "ctest_tests", return_value=tests):
            dotted = build_changed_guest_tests.ctest_resolutions(Path("build"), targets, {"client.debug"})
            plain = build_changed_guest_tests.ctest_resolutions(Path("build"), targets, {"client"})
        self.assertEqual(set(dotted), {"dotted", "dotted_exe", "host_wrapper"})
        self.assertEqual(set(plain), {"plain"})


if __name__ == "__main__":
    with contextlib.redirect_stdout(io.StringIO()):
        unittest.main()
