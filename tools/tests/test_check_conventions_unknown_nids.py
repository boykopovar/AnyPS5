import subprocess
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_conventions
from nid_names import compute_nid
if __package__:
    from .test_check_conventions_comments import create_template_repo, git_test_env, run_checker_in_process
else:
    from test_check_conventions_comments import create_template_repo, git_test_env, run_checker_in_process

HELPER_NID = compute_nid("Helper")


def import_commit_pair(root, base_ref, head_ref, base_files, head_files, base_message, head_message):
    chunks = []

    def append_commit(ref, files, message, parent=None):
        encoded_message = (message + "\n").encode("utf-8")
        chunks.append(f"commit {ref}\n".encode("utf-8"))
        if parent is None:
            chunks.append(b"mark :1\n")
        chunks.append(b"committer Conventions Test <test@example.com> 1700000000 +0000\n")
        chunks.append(f"data {len(encoded_message)}\n".encode("utf-8"))
        chunks.append(encoded_message)
        if parent is not None:
            chunks.append(f"from {parent}\n".encode("utf-8"))
        for name, text in files.items():
            if text is None:
                chunks.append(f"D {name}\n".encode("utf-8"))
                continue
            payload = text.encode("utf-8")
            chunks.append(f"M 100644 inline {name}\ndata {len(payload)}\n".encode("utf-8"))
            chunks.append(payload)
            chunks.append(b"\n")
        chunks.append(b"\n")

    append_commit(base_ref, base_files, base_message)
    append_commit(head_ref, head_files, head_message, parent=":1")
    subprocess.run(
        ["git", "fast-import", "--quiet"],
        cwd=root,
        input=b"".join(chunks),
        capture_output=True,
        check=True,
        env=git_test_env(root),
    )


UNKNOWN_NIDS_TEST_SHARDS = 4


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def unknown_nids_test_shard(shard, shard_count=UNKNOWN_NIDS_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(UNKNOWN_NIDS_TEST_SHARDS)
                   for test in iter_test_cases(unknown_nids_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(unknown_nids_test_shard(shard)))) > 0
                            for shard in range(UNKNOWN_NIDS_TEST_SHARDS)))


def unknown_export(nid):
    return (f'APS5_EXPORT("{nid}", sceBUnknown_{nid});\n'
            f"int APS5_VABI sceBUnknown_{nid}() {{\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}}\n")


class UnknownNidTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.template_dir, cls.template_root = create_template_repo()
        cls.case_index = 0

    @classmethod
    def tearDownClass(cls):
        cls.template_dir.cleanup()

    def check(self, base_files, head_files):
        type(self).case_index += 1
        base_ref = f"refs/heads/case-{self.case_index}-base"
        head_ref = f"refs/heads/case-{self.case_index}-head"
        import_commit_pair(
            self.template_root,
            base_ref,
            head_ref,
            base_files,
            head_files,
            "feat: add the base libraries",
            "feat: change a library",
        )
        return run_checker_in_process(self.template_root, base=base_ref, head=head_ref)

    def assertUnknownNid(self, result, symbol):
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("[unknown-nid]", result.stdout)
        self.assertIn(symbol, result.stdout)

    def assertPasses(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("[unknown-nid]", result.stdout)

    def test_a_binary_file_that_holds_the_export_macro_does_not_stop_the_check(self):
        export = "int APS5_VABI sceFooBar(int a) {\n    return a + 1;\n}\n"
        blob = "\x00\x01APS5_VABI\x00\n"
        for base in ({"README.md": "base\n"}, {"core/libs/prx/libSceFoo/blob.bin": blob}):
            with self.subTest(base=sorted(base)):
                result = self.check(base, {"core/libs/prx/libSceFoo/a.cpp": export, "core/libs/prx/libSceFoo/blob.bin": blob})
                self.assertNotIn("Traceback", result.stderr)
                self.assertNotIn("[unknown-nid]", result.stdout)
                self.assertEqual("[binary]" in result.stdout, "README.md" in base, result.stdout + result.stderr)
                self.assertEqual(result.returncode, 1 if "README.md" in base else 0, result.stdout + result.stderr)

    def test_unknown_export_with_the_nid_of_a_helper_in_another_library_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/Export.cpp": 'extern "C" bool Helper_nid_postfix() {\n    return true;\n}\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
        )
        self.assertUnknownNid(result, f"{HELPER_NID} (sceBUnknown_{HELPER_NID}) is Helper_nid_postfix at core/libs/prx/libSceA/Export.cpp:1")

    def test_unknown_export_with_the_nid_of_an_import_declaration_fails(self):
        result = self.check(
            {"core/libs/prx/libSceB/include/Helper.hpp": 'extern "C" bool Helper_nid_postfix();\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
        )
        self.assertUnknownNid(result, "Helper_nid_postfix at core/libs/prx/libSceB/include/Helper.hpp:1")

    def test_unknown_export_with_the_nid_of_a_named_export_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/Export.cpp": "int APS5_VABI sceAFoo() {\n    return 0;\n}\n"},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(compute_nid("sceAFoo"))},
        )
        self.assertUnknownNid(result, "sceAFoo at core/libs/prx/libSceA/Export.cpp:1")

    def test_unknown_export_with_the_nid_of_an_assembly_function_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/Asm.cpp": 'asm(\n    APS5_ASM_FUNCTION("Helper_nid_postfix")\n    "ret\\n");\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
        )
        self.assertUnknownNid(result, "Helper_nid_postfix at core/libs/prx/libSceA/Asm.cpp:2")

    def test_unknown_export_with_the_nid_of_a_disambiguated_helper_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/Export.cpp": 'extern "C" bool Helper_nid_disambig1_nid_postfix() {\n    return true;\n}\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
        )
        self.assertUnknownNid(result, "Helper_nid_disambig1_nid_postfix")

    def test_helper_with_the_nid_of_an_unknown_export_fails(self):
        result = self.check(
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
            {"core/libs/prx/libSceA/Export.cpp": 'extern "C" bool Helper_nid_postfix() {\n    return true;\n}\n'},
        )
        self.assertUnknownNid(result, f"Helper_nid_postfix has the NID {HELPER_NID} of sceBUnknown_{HELPER_NID} at core/libs/prx/libSceB/Unimplemented.cpp:1")

    def test_unknown_export_with_an_unused_nid_passes(self):
        self.assertPasses(self.check(
            {"core/libs/prx/libSceA/Export.cpp": 'extern "C" bool Helper_nid_postfix() {\n    return true;\n}\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(compute_nid("sceBStillUnknown"))},
        ))

    def test_no_patch_helper_does_not_take_the_nid(self):
        self.assertPasses(self.check(
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
            {"core/libs/prx/libSceA/Export.cpp": 'extern "C" bool Helper_nid_no_patch() {\n    return true;\n}\n'},
        ))

    def test_named_alias_of_another_library_export_passes(self):
        nid = compute_nid("sceAFoo")
        self.assertPasses(self.check(
            {"core/libs/prx/libSceA/Export.cpp": "int APS5_VABI sceAFoo() {\n    return 0;\n}\n"},
            {"core/libs/prx/libSceB/Export.cpp": f'APS5_EXPORT("{nid}", libSceB_sceAFoo);\nint APS5_VABI libSceB_sceAFoo() {{\n    return 0;\n}}\n'},
        ))

    def test_symbols_in_library_tests_are_ignored(self):
        self.assertPasses(self.check(
            {"core/libs/prx/libSceA/tests/Helper.cpp": 'extern "C" bool Helper_nid_postfix() {\n    return true;\n}\n'},
            {"core/libs/prx/libSceB/Unimplemented.cpp": unknown_export(HELPER_NID)},
        ))


class AsmExportTests(unittest.TestCase):
    def test_asm_exports_keys_valid_names_by_line(self):
        text = 'int x;\nAPS5_ASM_FUNCTION("sceFoo")\nAPS5_SIGNAL_ASM_FUNCTION("sceBar")\n'
        self.assertEqual(dict(check_conventions.asm_exports(text)), {2: ["sceFoo"], 3: ["sceBar"]})

    def test_asm_exports_skips_invalid_names_and_comments(self):
        self.assertEqual(dict(check_conventions.asm_exports('APS5_ASM_FUNCTION("bad name")\n')), {})
        self.assertEqual(dict(check_conventions.asm_exports('// APS5_ASM_FUNCTION("sceNo")\n')), {})


class NidSymbolTests(unittest.TestCase):
    def test_nid_symbols_lists_exported_names_and_skips_comments(self):
        text = "int APS5_VABI sceFoo(int a) {}\n// APS5_VABI sceNo(\nAPS5_VABI sceBar(void)\n"
        self.assertEqual(check_conventions.nid_symbols(text), ["sceFoo", "sceBar"])

    def test_nid_symbols_ignores_a_name_that_is_not_an_identifier(self):
        self.assertEqual(check_conventions.nid_symbols("APS5_VABI 1bad(\n"), [])


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_check_conventions_unknown_nids.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = unknown_nids_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
