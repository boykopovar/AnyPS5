import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from nid_names import compute_nid
if __package__:
    from .test_check_conventions_comments import create_template_repo, run_checker_in_process
    from .test_check_conventions_unknown_nids import import_commit_pair
else:
    from test_check_conventions_comments import create_template_repo, run_checker_in_process
    from test_check_conventions_unknown_nids import import_commit_pair

LIBRARY_NID = compute_nid("FT_Done_Library")
ALIAS_NID = compute_nid("OtherAlias")


def alias(nid, name):
    return f'APS5_EXPORT("{nid}", {name});\n'


def definition(name):
    return f"int APS5_VABI {name}(void* library) {{\n    return 0;\n}}\n"


class DuplicateNidTests(unittest.TestCase):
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

    def assertDuplicateNid(self, result, nid):
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("[duplicate-nid]", result.stdout)
        self.assertIn(nid, result.stdout)

    def assertPasses(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("[duplicate-nid]", result.stdout)

    def test_alias_with_the_nid_of_a_definition_in_the_same_library_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/Export.cpp": definition("FT_Done_Library_nid_postfix")},
            {"core/libs/prx/libSceA/ForwardExports.cpp":
             alias(LIBRARY_NID, "FT_Done_LibraryForward_nid_no_patch") + definition("FT_Done_LibraryForward_nid_no_patch")},
        )
        self.assertDuplicateNid(result, LIBRARY_NID)

    def test_alias_with_the_nid_of_a_definition_in_another_library_passes(self):
        self.assertPasses(self.check(
            {"core/libs/prx/libSceA/Export.cpp": definition("FT_Done_Library_nid_postfix")},
            {"core/libs/prx/libSceB/ForwardExports.cpp":
             alias(LIBRARY_NID, "FT_Done_LibraryForward_nid_no_patch") + definition("FT_Done_LibraryForward_nid_no_patch")},
        ))

    def test_two_aliases_with_the_same_nid_in_one_library_fail(self):
        result = self.check(
            {"README.md": "base\n"},
            {"core/libs/prx/libSceA/ForwardExports.cpp":
             alias(ALIAS_NID, "FirstForward_nid_no_patch") + definition("FirstForward_nid_no_patch") +
             alias(ALIAS_NID, "SecondForward_nid_no_patch") + definition("SecondForward_nid_no_patch")},
        )
        self.assertDuplicateNid(result, ALIAS_NID)

    def test_alias_of_a_name_with_another_nid_passes(self):
        self.assertPasses(self.check(
            {"core/libs/prx/libSceA/Export.cpp": definition("Helper_nid_postfix")},
            {"core/libs/prx/libSceA/ForwardExports.cpp":
             alias(ALIAS_NID, "HelperForward_nid_no_patch") + definition("HelperForward_nid_no_patch")},
        ))

    def test_definition_with_the_nid_of_an_existing_alias_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/ForwardExports.cpp": alias(ALIAS_NID, "OtherAliasForward_nid_no_patch")},
            {"core/libs/prx/libSceA/Export.cpp": definition("OtherAlias")},
        )
        self.assertDuplicateNid(result, ALIAS_NID)

    def test_an_assembly_export_with_the_nid_of_an_alias_fails(self):
        result = self.check(
            {"core/libs/prx/libSceA/ForwardExports.cpp": alias(ALIAS_NID, "OtherAliasForward_nid_no_patch")},
            {"core/libs/prx/libSceA/Asm.cpp":
             'asm(\n    APS5_ASM_FUNCTION("OtherAlias")\n    "ret\\n");\n'},
        )
        self.assertDuplicateNid(result, ALIAS_NID)

    def test_alias_to_a_no_patch_helper_with_an_unrelated_nid_passes(self):
        self.assertPasses(self.check(
            {"README.md": "base\n"},
            {"core/libs/prx/libSceA/ForwardExports.cpp":
             alias(ALIAS_NID, "HelperForward_nid_no_patch") + definition("HelperForward_nid_no_patch")},
        ))


if __name__ == "__main__":
    unittest.main()
