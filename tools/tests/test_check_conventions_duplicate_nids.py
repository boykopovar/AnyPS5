import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from nid_names import compute_nid

CHECKER = Path(__file__).resolve().parents[1] / "check_conventions.py"
LIBRARY_NID = compute_nid("FT_Done_Library")
ALIAS_NID = compute_nid("OtherAlias")


def alias(nid, name):
    return f'APS5_EXPORT("{nid}", {name});\n'


def definition(name):
    return f"int APS5_VABI {name}(void* library) {{\n    return 0;\n}}\n"


class DuplicateNidTests(unittest.TestCase):
    def check(self, base_files, head_files):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test",
                     "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                    cwd=root, capture_output=True, text=True, check=True,
                )

            def commit(files, message):
                for name, text in files.items():
                    path = root / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text(text, encoding="utf-8")
                git("add", ".")
                git("commit", "-qm", message)

            git("init", "-q")
            commit(base_files, "feat: add the base libraries")
            commit(head_files, "feat: change a library")
            env = {key: value for key, value in os.environ.items()
                   if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")}
            env.update(GIT_CONFIG_COUNT="1", GIT_CONFIG_KEY_0="safe.directory", GIT_CONFIG_VALUE_0=str(root))
            return subprocess.run(
                [sys.executable, "-I", str(CHECKER), "--base", "HEAD~1", "--head", "HEAD"],
                cwd=root, capture_output=True, text=True, env=env, timeout=20,
            )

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
