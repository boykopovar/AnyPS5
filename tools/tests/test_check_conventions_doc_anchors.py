from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_conventions
from test_check_conventions_env_reference import repository


DOC_ANCHORS_TEST_SHARDS = 4


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def doc_anchors_test_shard(shard, shard_count=DOC_ANCHORS_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(DOC_ANCHORS_TEST_SHARDS)
                   for test in iter_test_cases(doc_anchors_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(doc_anchors_test_shard(shard)))) > 0
                            for shard in range(DOC_ANCHORS_TEST_SHARDS)))


def feature(name):
    value = getattr(check_conventions, name, None)
    assert value is not None, f"check_conventions.{name} is missing"
    return value


class HeadingAnchorTests(unittest.TestCase):
    def test_headings_become_github_fragments(self):
        text = "# Build and test\n\n## Overlap, reviewed\n\n### 3.1 Notes\n"
        self.assertEqual(feature("heading_anchors")(text), {"build-and-test", "overlap-reviewed", "31-notes"})

    def test_code_spans_and_closing_hashes_are_dropped(self):
        text = "## `ANYPS5_LOG_FILE` ##\n\n## a/b\n"
        self.assertEqual(feature("heading_anchors")(text), {"anyps5_log_file", "ab"})

    def test_closing_hashes_are_dropped_from_crlf_lines(self):
        self.assertEqual(feature("heading_anchors")("## Foo ##\r\n\r\n## Bar\r\n"), {"foo", "bar"})

    def test_combining_marks_stay_in_the_fragment(self):
        text = "# \u0b85\u0bb1\u0bbf\u0bae\u0bc1\u0b95\u0bae\u0bcd\n\n## Cafe\u0301 menu\n"
        self.assertEqual(feature("heading_anchors")(text),
                         {"\u0b85\u0bb1\u0bbf\u0bae\u0bc1\u0b95\u0bae\u0bcd", "cafe\u0301-menu"})

    def test_underscore_emphasis_is_markup_and_other_underscores_are_text(self):
        text = ("## _italics_ in names\n\n## __Setup__ (_draft_)\n\n## snake_case `_private_` \\_literal\\_\n\n"
                "## [_ZN3FooE_]\n\n## [_ZN3Bar, _ZN3BazE_]\n\n## [_Guide_](guide.md)s\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"italics-in-names", "setup-draft", "snake_case-_private_-_literal_", "zn3fooe",
                          "_zn3bar-zn3baze", "guides"})

    def test_crossing_emphasis(self):
        text = ("## *foo _bar* baz_\n\n## **foo __bar** baz__\n\n## *foo _bar_* baz_\n\n"
                "## _foo *bar_ baz*\n\n## a*b _c*d e_\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"foo-_bar-baz_", "foo-__bar-baz__", "foo-bar-baz_", "foo-bar-baz", "ab-_cd-e_"})

    def test_rejected_emphasis_openers(self):
        text = "## " + "_a!__!" * 4000 + "_\n"
        self.assertEqual(feature("heading_anchors")(text), {"_a" * 3998 + "a_a"})

    def test_link_title_backticks(self):
        text = ('## [Guide](guide.md "a ` character") and `code`\n\n'
                "## [Guide](docs/`path) and `code`\n\n"
                "## [Guide](`path) and `code`\n\n"
                "## [Guide]( x(y).md (a ` title)) and `code`\n\n"
                '## [Guide](<x (a)> "a ) ` title") and `_code_`\n\n'
                "## [`array[0]`](a 'a ` title') and `x`\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"guide-and-code", "guide-and-code-1", "guide-and-code-2", "guide-and-code-3",
                          "guide-and-_code_", "array0-and-x"})

    def test_a_destination_without_a_link_label_keeps_its_markup_rules(self):
        self.assertEqual(feature("heading_anchors")("## a](_x_)\n\n## [b] c](_y_)\n"), {"ax", "b-cy"})

    def test_nested_brackets_in_a_link_label(self):
        text = "## [a [b] c](u)\n\n## [d [e] f](_u_) g\n\n## [h [i](j) k](l)\n"
        self.assertEqual(feature("heading_anchors")(text), {"a-b-c", "d-e-f-g", "h-i-kl"})

    def test_an_unclosed_label_after_many_links(self):
        self.assertEqual(feature("heading_anchors")("## [" + "[a](b)" * 4000 + "[[](u)\n"), {"a" * 4000})

    def test_a_non_ascii_attribute_name_is_not_a_tag(self):
        text = '## x <a \u00e9="1"> y\n\n## z <a data-e="\u00e9"> y\n'
        self.assertEqual(feature("heading_anchors")(text), {"x-a-\u00e91-y", "z--y"})

    def test_a_code_span_after_an_escaped_backtick(self):
        self.assertEqual(feature("heading_anchors")("## \\``_foo_`\n"), {"_foo_"})

    def test_spaces_left_inside_the_rendered_heading_are_kept(self):
        text = '## ` a`\n\n## `b `\n\n## &#32;c\n\n## <a id="d"></a> d\n\n## e <br>\n'
        self.assertEqual(feature("heading_anchors")(text), {"-a", "b-", "-c", "-d", "e-"})

    def test_formatting_does_not_make_a_repeated_heading_different(self):
        self.assertEqual(feature("heading_anchors")("## _Notes_\n\n## Notes\n"), {"notes", "notes-1"})

    def test_code_spans_keep_link_syntax(self):
        self.assertEqual(feature("heading_anchors")("## `[a](b)` and [`c[0]`](x.md)\n"), {"ab-and-c0"})

    def test_html_tags_and_entities_in_headings_are_markup(self):
        text = ("## Press <kbd>Enter</kbd> now\n\n## change [ctype<char> widen]\n\n## `vector<int>` &amp; `&amp;`\n\n"
                "## a < b > c\n\n## <https://example.test/a>\n\n## <a id=\"x\"></a> Setup\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"press-enter-now", "change-ctype-widen", "vectorint--amp", "a--b--c", "httpsexampletesta", "-setup"})

    def test_heading_code_padding(self):
        text = ("## Use ` foo_bar ` now\n\n## Use `foo_bar` now\n\n## Use `` `key` `` now\n\n"
                "## Use `  padded  ` now\n\n## Use `  ` now\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"use-foo_bar-now", "use-foo_bar-now-1", "use-key-now", "use--padded--now", "use----now"})

    def test_heading_angle_destinations(self):
        text = ("## See [Usage](<USAGE (Windows).md>) notes\n\n## See [Usage](<guide.md>) notes\n\n"
                "## [A](<files/(one)/a.md>) and [B](<files/(two)/b.md>)\n\n"
                "## Example `[A](<files/(one)/a.md>)`\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"see-usage-notes", "see-usage-notes-1", "a-and-b", "example-afilesoneamd"})

    def test_escaped_markup(self):
        text = ("## Use &copycat; or &copy; here\n\n## Shortcut \ue0001\ue001 menu\n\n"
                "## More \ue0000\ue001 and `code`\n\n## A &#95; B\n")
        self.assertEqual(feature("heading_anchors")(text),
                         {"use-copycat-or--here", "shortcut-1-menu", "more-0-and-code", "a-_-b"})

    def test_underscores_in_link_labels(self):
        text = ('## _em_Notes[A_b_](<p q.md>)foo_bar\n\n## [_Build_](<a (b).md> "Usage") steps\n\n'
                '## _See [`_x_`](guide.md) now_\n')
        self.assertEqual(feature("heading_anchors")(text), {"_em_notesa_b_foo_bar", "build-steps", "see-_x_-now"})

    def test_tabs_and_non_breaking_spaces_in_headings_are_dropped(self):
        text = "## Foo\tBar\n\n## Foo\u00a0Bar\n\n## Foo Bar\n"
        self.assertEqual(feature("heading_anchors")(text), {"foobar", "foobar-1", "foo-bar"})

    def test_link_text_is_used_not_the_destination(self):
        self.assertEqual(feature("heading_anchors")("## See [the usage guide](USAGE.md)\n"), {"see-the-usage-guide"})

    def test_repeated_headings_get_numbered_fragments(self):
        self.assertEqual(feature("heading_anchors")("## Notes\n\n## Notes\n\n## Notes\n"), {"notes", "notes-1", "notes-2"})

    def test_headings_inside_code_blocks_are_not_headings(self):
        text = "```\n# Not a heading\n```\n\n## Real\n"
        self.assertEqual(feature("heading_anchors")(text), {"real"})

    def test_headings_inside_a_longer_code_fence_are_not_headings(self):
        text = "````markdown\n```\n# Not a heading\n```\n````\n\n## Real\n"
        self.assertEqual(feature("heading_anchors")(text), {"real"})

    def test_setext_headings_become_fragments(self):
        text = "Setup\n-----\n\nTitle\n=====\n"
        self.assertEqual(feature("heading_anchors")(text), {"setup", "title"})

    def test_a_thematic_break_is_not_a_setext_heading(self):
        self.assertEqual(feature("heading_anchors")("## Foo\n---\n"), {"foo"})
        self.assertEqual(feature("heading_anchors")("Text\n\n---\n"), set())

    def test_headings_inside_indented_code_blocks_are_not_headings(self):
        text = "# Real\n\n    # Not a heading\n\n    Setup\n    -----\n"
        self.assertEqual(feature("heading_anchors")(text), {"real"})

    def test_an_emphasized_setext_title_is_a_heading(self):
        self.assertEqual(feature("heading_anchors")("*Setup*\n-----\n"), {"setup"})

    def test_a_multiline_setext_heading_uses_the_whole_paragraph(self):
        text = "First line\nsecond line\n============\n"
        self.assertEqual(feature("heading_anchors")(text), {"first-line-second-line"})

    def test_a_nested_list_paragraph_is_prose_not_code(self):
        text = "- outer\n\n    - inner\n\n      [setup](docs/guide.md#setup)\n"
        self.assertNotIn(5, feature("indented_code_lines")(text))

    def test_a_deeply_indented_block_after_a_list_is_still_code(self):
        text = "- outer\n\n    - inner\n\n          [setup](docs/guide.md#setup)\n"
        self.assertIn(5, feature("indented_code_lines")(text))


class FragmentLinkTests(unittest.TestCase):
    def test_a_link_to_a_markdown_file_with_a_fragment_is_checked(self):
        self.assertEqual(feature("fragment_links")("docs/x.md", "[a](guide.md#setup)"), [("guide.md#setup", "docs/guide.md", "setup")])

    def test_a_fragment_only_link_points_at_its_own_document(self):
        self.assertEqual(feature("fragment_links")("docs/x.md", "[a](#here)"), [("#here", "docs/x.md", "here")])

    def test_external_links_and_links_without_a_fragment_are_not_fragment_links(self):
        text = "[a](https://example.test/page#part) [b](guide.md) [c](guide.md#)"
        self.assertEqual(feature("fragment_links")("docs/x.md", text), [])

    def test_the_fragment_is_decoded(self):
        self.assertEqual(feature("fragment_links")("docs/x.md", "[a](guide.md#Upper%20Case)"), [("guide.md#Upper%20Case", "docs/guide.md", "Upper Case")])

    def test_angle_brackets_and_query_parameters_are_stripped(self):
        self.assertEqual(feature("fragment_links")("docs/x.md", "[a](<guide.md#setup>) [b](guide.md?v=1#setup)"),
                         [("guide.md#setup", "docs/guide.md", "setup"),
                          ("guide.md?v=1#setup", "docs/guide.md", "setup")])

    def test_reference_definitions_are_checked_for_files_and_fragments(self):
        text = '[build]: <guides/build.md#linux> "Build guide"'
        self.assertEqual(feature("links")("docs/x.md", text),
                         [("guides/build.md#linux", "docs/guides/build.md")])
        self.assertEqual(feature("fragment_links")("docs/x.md", text),
                         [("guides/build.md#linux", "docs/guides/build.md", "linux")])

    def test_reference_definitions_ignore_external_targets(self):
        text = "[build]: https://example.test/guide#linux"
        self.assertEqual(feature("links")("docs/x.md", text), [])
        self.assertEqual(feature("fragment_links")("docs/x.md", text), [])


class DocAnchorCommandTests(unittest.TestCase):
    def run_checker(self, root):
        checker = str(Path(check_conventions.__file__))
        return subprocess.run([sys.executable, checker, "--base", "base", "--head", "HEAD"], cwd=root, capture_output=True,
                              encoding="utf-8", errors="strict",
                              env={key: value for key, value in os.environ.items()
                                   if key not in ("GITHUB_ACTIONS", "GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY")})

    def test_a_fragment_that_matches_no_heading_fails_the_check(self):
        base = {"README.md": "Readme\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"README.md": "Readme [ok](docs/guide.md#setup) [bad](docs/guide.md#removed-section)\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("doc-anchor", result.stdout + result.stderr)
        self.assertIn("docs/guide.md#removed-section", result.stdout + result.stderr)
        self.assertNotIn("docs/guide.md#setup", result.stdout + result.stderr)

    def test_fragments_that_match_headings_pass(self):
        base = {"README.md": "Readme\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"README.md": "Readme [ok](docs/guide.md#setup) [top](docs/guide.md#guide) [here](#readme)\n\n## Readme\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_reference_definition_to_an_existing_heading_passes(self):
        base = {"README.md": "Readme\n", "docs/guide.md": "# Guide\n\n## Linux\n"}
        head = {"README.md": "[Build][build]\n\n[build]: docs/guide.md#linux\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_deleted_heading_linked_by_an_unchanged_reference_definition_fails(self):
        base = {"README.md": "[Build][build]\n\n[build]: docs/guide.md#linux\n",
                "docs/guide.md": "# Guide\n\n## Linux\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/guide.md#linux", result.stdout + result.stderr)

    def test_deleted_file_linked_by_a_reference_definition_is_reported_once(self):
        base = {"README.md": "[Build][build]\n\n[build]: docs/guide.md\n", "docs/guide.md": "# Guide\n"}
        head = {"README.md": "[Build][build]\n\n[build]: docs/guide.md\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        output = result.stdout + result.stderr
        self.assertEqual(result.returncode, 1, output)
        self.assertEqual(sum("[doc-link]" in line for line in output.splitlines()), 1, output)

    def test_reference_definition_inside_fence_is_ignored(self):
        base = {"README.md": "Readme\n", "docs/guide.md": "# Guide\n\n## Linux\n"}
        head = {"README.md": "```markdown\n[build]: docs/guide.md#missing\n```\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_fragments_remain_unique_when_a_heading_already_has_a_number(self):
        base = {"README.md": "Readme\n",
                "docs/guide.md": "# Guide\n\n## Linux\n\n## Linux\n\n## Linux-1\n"
                                 "\n## Windows-1\n\n## Windows\n\n## Windows\n"}
        head = {"README.md": "[Linux release](docs/guide.md#linux-1-1) [Windows setup](docs/guide.md#windows-2)\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_removed_heading_that_an_unchanged_document_links_to_fails_the_check(self):
        base = {"README.md": "Readme [setup](docs/guide.md#setup)\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("doc-anchor", result.stdout + result.stderr)
        self.assertIn("docs/guide.md#setup", result.stdout + result.stderr)

    def test_a_removed_heading_that_nothing_links_to_passes(self):
        base = {"README.md": "Readme\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_link_to_a_tamil_heading_of_the_same_document_passes(self):
        heading = "\u0b85\u0bb1\u0bbf\u0bae\u0bc1\u0b95\u0bae\u0bcd"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, {"README.md": "Readme\n"}, {"README.md": f"[top](#{heading})\n\n# {heading}\n"})
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_renamed_heading_with_an_updated_link_passes(self):
        base = {"README.md": "Readme [setup](docs/guide.md#setup)\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"README.md": "Readme [install](docs/guide.md#installation)\n", "docs/guide.md": "# Guide\n\n## Installation\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_removed_heading_linked_only_inside_a_code_block_passes(self):
        base = {"README.md": "```\n[setup](docs/guide.md#setup)\n```\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_removed_heading_linked_inside_a_longer_code_fence_passes(self):
        base = {"README.md": "````markdown\n```\n[setup](docs/guide.md#setup)\n```\n````\n",
                "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_setext_heading_rewritten_as_atx_keeps_its_fragment(self):
        base = {"README.md": "Readme [ok](docs/guide.md#setup)\n", "docs/guide.md": "# Guide\n\nSetup\n-----\n"}
        head = {"docs/guide.md": "# Guide\n\n## Setup\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_removed_heading_linked_inside_an_indented_code_block_passes(self):
        base = {"README.md": "Intro\n\n    [setup](docs/guide.md#setup)\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_removed_heading_linked_in_prose_still_fails(self):
        base = {"README.md": "Intro\n\n[setup](docs/guide.md#setup)\n", "docs/guide.md": "# Guide\n\n## Setup\n"}
        head = {"docs/guide.md": "# Guide\n"}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            repository(root, base, head)
            result = self.run_checker(root)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/guide.md#setup", result.stdout + result.stderr)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_check_conventions_doc_anchors.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = doc_anchors_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
