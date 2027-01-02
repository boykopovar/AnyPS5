import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import prepare_release_notes

LIMIT = prepare_release_notes.BODY_LIMIT


class ReleaseNotesCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.source, self.body, self.full = (self.root / name for name in ("notes.json", "body.md", "full.md"))

    def write_source(self, data):
        self.source.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))


class PrepareInputTests(ReleaseNotesCase):
    def assertRejectedWithoutOutputs(self, message):
        with self.assertRaisesRegex(ValueError, message):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertFalse(self.body.exists())
        self.assertFalse(self.full.exists())

    def test_invalid_json_and_invalid_utf8_are_rejected_without_outputs(self):
        for data in (b"{", b'{"body": "\xff"}'):
            with self.subTest(data=data):
                self.write_source(data)
                with self.assertRaises(ValueError):
                    prepare_release_notes.prepare_notes(self.source, self.body, self.full)
                self.assertFalse(self.body.exists())
                self.assertFalse(self.full.exists())

    def test_duplicate_json_keys_are_rejected_without_outputs(self):
        for payload, key in (('{"body":"first","body":"second"}', "body"),
                             ('{"body":"notes","extra":{"item":1,"item":2}}', "item")):
            with self.subTest(key=key):
                self.write_source(payload)
                self.assertRejectedWithoutOutputs(f"duplicate JSON key.*{key}")

    def test_nonstandard_json_numeric_constants_are_rejected_before_output_changes(self):
        self.body.write_bytes(b"previous body")
        self.full.write_bytes(b"previous full")
        for constant in ("NaN", "Infinity", "-Infinity"):
            for check in (False, True):
                with self.subTest(constant=constant, check=check):
                    self.write_source(f'{{"body":"notes","nested":{{"value":{constant}}}}}')
                    with self.assertRaisesRegex(ValueError, f"invalid JSON constant {constant}"):
                        prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=check)
                    self.assertEqual(self.body.read_bytes(), b"previous body")
                    self.assertEqual(self.full.read_bytes(), b"previous full")

    def test_numeric_constant_spellings_in_text_and_finite_numbers_remain_valid(self):
        self.write_source('{"body":"NaN Infinity -Infinity","nested":{"value":1.25}}')
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.body.read_text(encoding="utf-8"), "NaN Infinity -Infinity")
        self.assertEqual(self.full.read_text(encoding="utf-8"), "NaN Infinity -Infinity")

    def test_payload_must_be_an_object_with_a_body_field(self):
        for payload in ("[1]", '"notes"', '{"notes": "text"}'):
            with self.subTest(payload=payload):
                self.write_source(payload)
                self.assertRejectedWithoutOutputs("must be a JSON object with a body field")

    def test_body_must_be_a_string(self):
        for payload in ('{"body": null}', '{"body": 1}', '{"body": ["x"]}'):
            with self.subTest(payload=payload):
                self.write_source(payload)
                self.assertRejectedWithoutOutputs("Generated release notes body must be a string")

    def test_deeply_nested_payload_is_reported_as_value_error(self):
        text = "[" * 100000 + "]" * 100000
        self.write_source(text)
        try:
            json.loads(text)
        except RecursionError:
            expected = "too deeply nested"
        else:
            expected = "must be a JSON object with a body field"
        self.assertRejectedWithoutOutputs(expected)

    def test_utf8_byte_order_mark_is_accepted(self):
        self.write_source(b'\xef\xbb\xbf' + json.dumps({"body": "hi"}).encode("utf-8"))
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.body.read_bytes(), b"hi")
        self.assertEqual(self.full.read_bytes(), b"hi")

    def test_directory_input_is_rejected_before_reading(self):
        self.source.mkdir()
        with patch.object(Path, "open", side_effect=AssertionError("attempted to open the directory")):
            self.assertRejectedWithoutOutputs("release note input must be a regular file")


class PrepareBodyLimitTests(ReleaseNotesCase):
    def test_body_still_over_limit_after_stripping_is_rejected_and_outputs_kept(self):
        self.write_source(json.dumps({"body": "## New Contributors\n" + "x" * LIMIT}))
        self.body.write_bytes(b"previous body")
        self.full.write_bytes(b"previous full")
        with self.assertRaisesRegex(ValueError, "exceeds 125000 characters after removing What's Changed"):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.body.read_bytes(), b"previous body")
        self.assertEqual(self.full.read_bytes(), b"previous full")

    def test_removing_what_changed_brings_an_oversized_body_under_the_limit(self):
        notes = "## What's Changed\n* " + "x" * LIMIT + "\n## New Contributors\n* newcomer\n"
        self.write_source(json.dumps({"body": notes}))
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.body.read_bytes(), b"## New Contributors\n* newcomer\n")
        self.assertEqual(self.full.read_bytes(), notes.encode("utf-8"))

    def test_fenced_headings_and_changelog_are_literal_in_oversized_notes(self):
        for marker in ("````", "~~~~"):
            with self.subTest(marker=marker):
                prefix = f"  {marker}markdown\r\n## What's Changed\r\n  {marker}\r\n"
                retained = "**Full Changelog**: link\r\n"
                section = (f"## What's Changed\r\n{marker}\r\n{marker[:3]}\r\n"
                           f"## Example\r\n**Full Changelog**: example\r\n{marker}{marker[0]}\r\n"
                           + "x" * LIMIT + "\r\n")
                notes = prefix + section + retained
                self.write_source(json.dumps({"body": notes}))
                prepare_release_notes.prepare_notes(self.source, self.body, self.full)
                self.assertEqual(self.body.read_bytes(), (prefix + retained).encode())
                self.assertEqual(self.full.read_bytes(), notes.encode())

    def test_marker_is_counted_before_shortening_the_body(self):
        marker = "<!-- anyps5-release-workflow:" + "a" * 40 + " -->"
        prefix = "## What's Changed\n* "
        retained = "## New Contributors\n* newcomer\n"
        notes = prefix + "x" * (LIMIT - len(prefix) - 1 - len(retained)) + "\n" + retained
        self.write_source(json.dumps({"body": notes}))

        prepare_release_notes.prepare_notes(self.source, self.body, self.full, marker=marker)

        self.assertEqual(self.body.read_bytes(), f"{retained}\n{marker}\n".encode("utf-8"))
        self.assertEqual(self.full.read_bytes(), notes.encode("utf-8"))
        self.assertTrue(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True, marker=marker))

    def test_limit_counts_characters_not_utf8_bytes(self):
        prefix = "## New Contributors\n"
        at_limit = prefix + "é" * (LIMIT - len(prefix))
        self.write_source(json.dumps({"body": at_limit}))
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.body.read_bytes(), at_limit.encode("utf-8"))
        self.assertGreater(len(self.body.read_bytes()), LIMIT)

        over = at_limit + "é"
        self.write_source(json.dumps({"body": over}))
        with self.assertRaisesRegex(ValueError, "exceeds 125000 characters"):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)

    def test_trimming_summary_counts_unicode_section_and_marker_without_note_text(self):
        exact = "x" * LIMIT
        self.write_source(json.dumps({"body": exact}))
        summary = {}
        prepare_release_notes.prepare_notes(self.source, self.body, self.full, trimming_summary=summary)
        self.assertEqual(len(self.body.read_text(encoding="utf-8")), LIMIT)
        self.assertEqual(summary, {})

        marker = "<!-- workflow marker -->"
        notes = "## What's Changed\n" + "x" * (LIMIT - len("## What's Changed\n"))
        self.write_source(json.dumps({"body": notes}))
        summary.clear()
        prepare_release_notes.prepare_notes(self.source, self.body, self.full, marker=marker,
                                            trimming_summary=summary)
        marker_cost = len(f"\n{marker}\n")
        self.assertEqual(summary, {"original_length": LIMIT, "final_length": marker_cost,
                                   "removed_section_length": LIMIT, "marker_cost": marker_cost})

        prefix = "Intro é\n"
        retained = "## New Contributors\n* newcomer\n"
        notes = (prefix + "## What's Changed\n````md\n## Hidden heading\n" + "x" * LIMIT +
                 "\n````\n" + retained)
        self.write_source(json.dumps({"body": notes}))
        summary.clear()
        prepare_release_notes.prepare_notes(self.source, self.body, self.full, marker=marker,
                                            trimming_summary=summary)
        self.assertEqual(self.body.read_text(encoding="utf-8"), prefix + retained + f"\n{marker}\n")
        self.assertEqual(summary, {"original_length": len(notes),
                                   "final_length": len(prefix + retained) + marker_cost,
                                   "removed_section_length": len(notes) - len(prefix + retained),
                                   "marker_cost": marker_cost})
        self.assertNotIn("Hidden heading", repr(summary))


class PrepareWriteTests(ReleaseNotesCase):
    def test_write_mode_creates_parents_and_writes_stripped_body_and_full_notes(self):
        notes = "Intro é\n## What's Changed\n* " + "x" * LIMIT + "\n## New Contributors\n* newcomer\n"
        body = self.root / "out" / "body" / "body.md"
        full = self.root / "out" / "full" / "full.md"
        self.write_source(json.dumps({"body": notes}))
        self.assertIsNone(prepare_release_notes.prepare_notes(self.source, body, full))
        self.assertEqual(body.read_bytes(), "Intro é\n## New Contributors\n* newcomer\n".encode("utf-8"))
        self.assertEqual(full.read_bytes(), notes.encode("utf-8"))

    def test_successful_write_leaves_no_temporary_files(self):
        out = self.root / "out"
        out.mkdir()
        body, full = out / "body.md", out / "full.md"
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        prepare_release_notes.prepare_notes(self.source, body, full)
        self.assertEqual(sorted(path.name for path in out.iterdir()), ["body.md", "full.md"])

    @unittest.skipIf(os.name == "nt", "POSIX permission bits")
    def test_replacing_an_existing_output_keeps_its_permission_bits(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        self.body.write_bytes(b"previous body")
        self.full.write_bytes(b"previous full")
        os.chmod(self.full, 0o640)
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertEqual(self.full.read_bytes(), b"## New Contributors\n* a\n")
        self.assertEqual(os.stat(self.full).st_mode & 0o777, 0o640)


class PrepareCheckTests(ReleaseNotesCase):
    def test_check_detects_oversized_output_without_opening_it(self):
        self.write_source('{"body":"notes"}')
        self.body.write_bytes(b"notes")
        self.full.write_bytes(b"notes with stale trailing content")
        open_file = Path.open

        def open_checked(path, *args, **kwargs):
            self.assertNotEqual(path, self.full)
            return open_file(path, *args, **kwargs)

        with patch.object(Path, "open", open_checked):
            self.assertFalse(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True))
        self.assertEqual(self.full.read_bytes(), b"notes with stale trailing content")

    def test_check_rejects_a_nonregular_output_before_opening_it(self):
        self.write_source('{"body":"notes"}')
        self.body.write_bytes(b"notes")
        self.full.mkdir()
        with self.assertRaisesRegex(ValueError, "release note output must be a regular file"):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True)

    def test_check_is_true_only_when_both_outputs_match_the_stripped_and_full_text(self):
        notes = "## What's Changed\n* " + "x" * LIMIT + "\n## New Contributors\n* n\n"
        stripped = "## New Contributors\n* n\n"
        self.write_source(json.dumps({"body": notes}))
        prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertTrue(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True))
        self.assertEqual(self.body.read_bytes(), stripped.encode("utf-8"))

        self.body.write_bytes(notes.encode("utf-8"))
        self.assertFalse(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True))
        self.body.write_bytes(stripped.encode("utf-8"))
        self.full.write_bytes(stripped.encode("utf-8"))
        self.assertFalse(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True))

    def test_check_reports_missing_outputs_without_creating_anything(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        body, full = self.root / "missing" / "body.md", self.root / "missing" / "full.md"
        before = sorted(path.name for path in self.root.iterdir())
        self.assertFalse(prepare_release_notes.prepare_notes(self.source, body, full, check=True))
        self.assertFalse(prepare_release_notes.prepare_notes(self.source, self.body, self.full, check=True))
        self.assertEqual(sorted(path.name for path in self.root.iterdir()), before)
        self.assertFalse((self.root / "missing").exists())

    def test_check_diagnostics_identify_each_missing_size_and_content_mismatch(self):
        self.write_source(json.dumps({"body": "notes"}))
        self.body.write_bytes(b"other")
        diagnostics = []
        self.assertFalse(prepare_release_notes.prepare_notes(
            self.source, self.body, self.full, check=True, diagnostics=diagnostics))
        self.assertEqual(diagnostics, [(self.body, "content differs"), (self.full, "missing")])

        self.body.write_bytes(b"n")
        self.full.write_bytes(b"notes")
        diagnostics.clear()
        self.assertFalse(prepare_release_notes.prepare_notes(
            self.source, self.body, self.full, check=True, diagnostics=diagnostics))
        self.assertEqual(diagnostics, [(self.body, "size differs")])


class PrepareDistinctPathTests(ReleaseNotesCase):
    def test_input_and_outputs_must_be_distinct_files_in_both_modes(self):
        case = 0
        for pair in ((0, 1), (0, 2), (1, 2)):
            for alias in ("same", "symlink", "hardlink"):
                for check in (False, True):
                    case += 1
                    with self.subTest(pair=pair, alias=alias, check=check):
                        directory = self.root / f"case-{case}"
                        directory.mkdir()
                        paths = [directory / name for name in ("notes.json", "body.md", "full.md")]
                        paths[0].write_text(json.dumps({"body": "release notes"}), encoding="utf-8")
                        paths[1].write_bytes(b"previous body")
                        paths[2].write_bytes(b"previous full")
                        first, second = pair
                        if alias == "same":
                            paths[second] = paths[first]
                        else:
                            paths[second].unlink()
                            try:
                                if alias == "symlink":
                                    paths[second].symlink_to(paths[first])
                                else:
                                    os.link(paths[first], paths[second])
                            except (OSError, NotImplementedError) as error:
                                self.skipTest(f"cannot create {alias}: {error}")
                        before = [path.read_bytes() for path in paths]
                        with self.assertRaisesRegex(ValueError, "distinct files"):
                            prepare_release_notes.prepare_notes(*paths, check=check)
                        self.assertEqual([path.read_bytes() for path in paths], before)


class PrepareDestinationTests(ReleaseNotesCase):
    @unittest.skipUnless(hasattr(os, "mkfifo"), "requires POSIX named pipes")
    def test_write_preserves_a_named_pipe_destination(self):
        self.write_source('{"body":"notes"}')
        os.mkfifo(self.full)
        with self.assertRaisesRegex(ValueError, "release note output must be a regular file"):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertFalse(self.body.exists())
        self.assertTrue(self.full.is_fifo())

    def link(self, name, target):
        path = self.root / name
        try:
            path.symlink_to(target)
        except (OSError, NotImplementedError) as error:
            self.skipTest(f"cannot create symbolic link: {error}")
        return path

    def test_directory_destination_is_rejected_before_the_other_output_is_written(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        for blocked in ("body", "full"):
            with self.subTest(blocked=blocked):
                directory = self.root / f"{blocked}-case"
                directory.mkdir()
                body, full = directory / "body.md", directory / "full.md"
                destination = body if blocked == "body" else full
                destination.mkdir()
                with self.assertRaises(IsADirectoryError):
                    prepare_release_notes.prepare_notes(self.source, body, full)
                self.assertEqual([path.name for path in directory.iterdir()], [destination.name])

    def test_symbolic_link_loop_destination_is_a_value_error_and_nothing_is_written(self):
        loop = self.link("loop", "loop2")
        self.link("loop2", "loop")
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        with self.assertRaisesRegex(ValueError, "symbolic link loop"):
            prepare_release_notes.resolve_output_path(loop)
        with self.assertRaisesRegex(ValueError, "symbolic link loop"):
            prepare_release_notes.prepare_notes(self.source, loop, self.full)
        self.assertFalse(self.full.exists())
        self.assertEqual(sorted(path.name for path in self.root.iterdir()), ["loop", "loop2", "notes.json"])

    def test_dangling_symbolic_link_destination_is_written_through_to_its_target(self):
        link = self.link("body-link", "missing.md")
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        resolved = prepare_release_notes.resolve_output_path(link)
        self.assertEqual(resolved.name, "missing.md")
        self.assertTrue(os.path.samefile(resolved.parent, self.root))
        prepare_release_notes.prepare_notes(self.source, link, self.full)
        self.assertTrue(link.is_symlink())
        self.assertEqual((self.root / "missing.md").read_bytes(), b"## New Contributors\n* a\n")


class PrepareFailureCleanupTests(ReleaseNotesCase):
    def setUp(self):
        super().setUp()
        self.out = self.root / "out"
        self.out.mkdir()
        self.body = self.out / "body.md"
        self.full = self.out / "full.md"
        self.body.write_bytes(b"previous body")
        self.full.write_bytes(b"previous full")

    def assertOutputsKept(self):
        self.assertEqual(self.body.read_bytes(), b"previous body")
        self.assertEqual(self.full.read_bytes(), b"previous full")
        self.assertEqual(sorted(path.name for path in self.out.iterdir()), ["body.md", "full.md"])

    def test_encoding_failure_while_staging_keeps_outputs_and_removes_temporaries(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* \ud800\n"}))
        with self.assertRaises(ValueError):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertOutputsKept()

    def test_invalid_unicode_leaves_missing_output_directories_uncreated(self):
        self.write_source('{"body":"\\ud800"}')
        missing = self.root / "new"
        with self.assertRaises(UnicodeEncodeError):
            prepare_release_notes.prepare_notes(self.source, missing / "body.md", missing / "full.md")
        self.assertFalse(missing.exists())

    def test_failed_replace_keeps_outputs_and_removes_temporaries(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        with patch.object(prepare_release_notes.os, "replace", side_effect=OSError("replace refused")), \
                self.assertRaisesRegex(OSError, "replace refused"):
            prepare_release_notes.prepare_notes(self.source, self.body, self.full)
        self.assertOutputsKept()


class ReleaseBodyTests(unittest.TestCase):
    def test_notes_at_or_below_limit_are_returned_unchanged(self):
        short = "## What's Changed\n- entry\n"
        at_limit = "## What's Changed\n- " + "x" * (LIMIT - len("## What's Changed\n- "))
        self.assertEqual(len(at_limit), LIMIT)
        self.assertEqual(prepare_release_notes.release_body(short), short)
        self.assertEqual(prepare_release_notes.release_body(at_limit), at_limit)

    def test_over_limit_removes_only_the_first_whats_changed_section(self):
        filler = "x" * LIMIT
        notes = (
            "Intro\n"
            "## What's Changed  \r\n"
            "* one\n"
            "### Breaking\n"
            "* two\n"
            "* " + filler + "\n"
            "## New Contributors\n"
            "* newcomer\n"
            "## What's Changed\n"
            "* later\n"
            "**Full Changelog**: https://example.invalid/compare\n"
        )
        expected = (
            "Intro\n"
            "## New Contributors\n"
            "* newcomer\n"
            "## What's Changed\n"
            "* later\n"
            "**Full Changelog**: https://example.invalid/compare\n"
        )
        self.assertGreater(len(notes), LIMIT)
        self.assertEqual(prepare_release_notes.release_body(notes), expected)

    def test_over_limit_section_ends_at_single_hash_heading_or_end_of_text(self):
        prefix = "x" * LIMIT + "\n"
        self.assertEqual(prepare_release_notes.release_body(prefix + "## What's Changed\n* a\n# Top\nkeep"),
                         prefix + "# Top\nkeep")
        self.assertEqual(prepare_release_notes.release_body(prefix + "## What's Changed\n* a\n"), prefix)

    def test_over_limit_preserves_indented_and_tab_separated_heading(self):
        changes = "## What's Changed\n* " + "x" * LIMIT + "\n"
        suffix = "   ##\tNew Contributors ##\r\n* newcomer\n"
        self.assertEqual(prepare_release_notes.release_body(changes + suffix), suffix)

    def test_decorated_changes_heading_keeps_following_notes(self):
        changes = "  ##\tWhat's Changed  ##\n* " + "x" * LIMIT + "\n"
        suffix = "## Upgrade Notes\n* preserved\n"
        self.assertEqual(prepare_release_notes.release_body(changes + suffix), suffix)


class MainTests(ReleaseNotesCase):
    def run_main(self, argv):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            try:
                code = prepare_release_notes.main(argv)
            except SystemExit as error:
                code = error.code
        return code, stdout.getvalue(), stderr.getvalue()

    def arguments(self, *extra):
        return ["--input", str(self.source), "--body", str(self.body), "--full", str(self.full), *extra]

    def test_write_mode_returns_zero_and_writes_outputs_quietly(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        code, stdout, stderr = self.run_main(self.arguments())
        self.assertEqual((code, stdout, stderr), (0, "", ""))
        self.assertEqual(self.body.read_bytes(), b"## New Contributors\n* a\n")
        self.assertEqual(self.full.read_bytes(), b"## New Contributors\n* a\n")

    def test_report_trimming_prints_counts_without_release_text(self):
        notes = "## What's Changed\nSECRET-CHANGE\n" + "x" * LIMIT + "\n## New Contributors\n* newcomer\n"
        self.write_source(json.dumps({"body": notes}))
        code, stdout, stderr = self.run_main(self.arguments("--report-trimming"))
        self.assertEqual((code, stderr), (0, ""))
        self.assertIn("original", stdout)
        self.assertIn("removed section", stdout)
        self.assertIn("marker cost 0 characters", stdout)
        self.assertNotIn("SECRET-CHANGE", stdout)

    def test_check_mode_reports_stale_outputs_with_status_one_and_no_writes(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        self.body.write_bytes(b"stale body")
        code, stdout, stderr = self.run_main(self.arguments("--check"))
        self.assertEqual(code, 1)
        self.assertEqual(stdout, "")
        self.assertIn("Release note outputs are missing or stale", stderr)
        self.assertEqual(self.body.read_bytes(), b"stale body")
        self.assertFalse(self.full.exists())

    def test_check_mode_returns_zero_for_matching_outputs(self):
        self.write_source(json.dumps({"body": "## New Contributors\n* a\n"}))
        self.assertEqual(self.run_main(self.arguments())[0], 0)
        self.assertEqual(self.run_main(self.arguments("--check")), (0, "", ""))

    def test_check_details_name_stale_outputs_without_showing_note_text(self):
        self.write_source(json.dumps({"body": "secret release notes"}))
        self.body.write_bytes(b"secret release texts")
        code, stdout, stderr = self.run_main(self.arguments("--check", "--check-details"))
        self.assertEqual((code, stdout), (1, ""))
        self.assertIn(f"{self.body}: content differs", stderr)
        self.assertIn(f"{self.full}: missing", stderr)
        self.assertNotIn("secret release", stderr)
        self.assertEqual(self.body.read_bytes(), b"secret release texts")
        self.assertFalse(self.full.exists())

    def test_check_details_requires_check_mode(self):
        code, stdout, stderr = self.run_main(self.arguments("--check-details"))
        self.assertEqual((code, stdout), (2, ""))
        self.assertIn("--check-details requires --check", stderr)

    def test_input_and_output_errors_exit_two_with_a_message_and_no_traceback(self):
        self.write_source("{")
        code, stdout, stderr = self.run_main(self.arguments("--check"))
        self.assertEqual((code, stdout), (2, ""))
        self.assertIn("Expecting", stderr)
        self.assertNotIn("Traceback", stderr)

        self.write_source(json.dumps({"body": "notes"}))
        code, stdout, stderr = self.run_main(["--input", str(self.source), "--body", str(self.body),
                                              "--full", str(self.body)])
        self.assertEqual((code, stdout), (2, ""))
        self.assertIn("distinct files", stderr)
        self.assertNotIn("Traceback", stderr)
        self.assertFalse(self.body.exists())

    def test_nonstandard_json_numbers_exit_two_and_keep_existing_outputs(self):
        self.body.write_bytes(b"previous body")
        self.full.write_bytes(b"previous full")
        self.write_source('{"body":"notes","metadata":{"count":NaN}}')
        code, stdout, stderr = self.run_main(self.arguments("--check"))
        self.assertEqual((code, stdout), (2, ""))
        self.assertIn("invalid JSON constant NaN", stderr)
        self.assertEqual(self.body.read_bytes(), b"previous body")
        self.assertEqual(self.full.read_bytes(), b"previous full")

    def test_missing_required_option_is_a_usage_error(self):
        code, _, stderr = self.run_main(["--input", str(self.source)])
        self.assertEqual(code, 2)
        self.assertIn("--body", stderr)


class PrepareOutputPathTests(unittest.TestCase):
    def test_resolve_output_path_returns_a_regular_file_resolved(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'notes.md'
            path.write_text('x', encoding='utf-8')
            self.assertEqual(prepare_release_notes.resolve_output_path(path), path.resolve())

    @unittest.skipIf(os.name == 'nt', 'symbolic link loops need POSIX symlinks here')
    def test_resolve_output_path_refuses_a_symbolic_link_loop(self):
        with tempfile.TemporaryDirectory() as directory:
            loop = Path(directory) / 'notes.md'
            os.symlink(loop, loop)
            with self.assertRaisesRegex(ValueError, 'symbolic link loop'):
                prepare_release_notes.resolve_output_path(loop)


if __name__ == "__main__":
    unittest.main()
