import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run_report_summary
from run_report_summary import render


ROOT = Path(__file__).resolve().parents[2]


class RunReportSummaryTests(unittest.TestCase):
    def report(self, name):
        return json.loads((ROOT / "docs/run-report-fixtures" / name).read_text(encoding="utf-8"))

    def test_input_audit_cli_rejects_ambiguous_or_deep_json(self):
        report = json.dumps(self.report("stop-none.json"))
        cases = (report[:-1] + ', "version": 1}',
                 "[" * 20000 + "0" + "]" * 20000)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            for index, text in enumerate(cases):
                with self.subTest(index=index):
                    path.write_text(text, encoding="utf-8")
                    result = subprocess.run([sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                                            capture_output=True, text=True, timeout=15)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn("run_report_summary:", result.stderr)
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertEqual(result.stdout, "")

    def test_cli_prints_unicode_even_with_ascii_default_encoding(self):
        report = self.report("stop-none.json")
        report["game"]["name"] = "Café Game"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            path.write_text(json.dumps(report), encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                env={**os.environ, "PYTHONIOENCODING": "ascii"},
                capture_output=True,
                timeout=15,
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Café Game", result.stdout.decode("utf-8"))

    def test_cli_accepts_a_utf8_bom(self):
        report = self.report("stop-none.json")
        report["game"]["name"] = "Café Game"
        text = json.dumps(report, ensure_ascii=False)
        outputs = []
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            for encoding in ("utf-8", "utf-8-sig"):
                path.write_text(text, encoding=encoding)
                result = subprocess.run(
                    [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                    capture_output=True, timeout=15,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                outputs.append(result.stdout.decode("utf-8"))
        self.assertEqual(outputs[0], outputs[1])
        self.assertIn("Game: Café Game", outputs[0])

    def test_summary_includes_run_context_and_missing_import(self):
        summary = render(self.report("stop-missing-function.json"))
        self.assertIn("Game: Example Game (PPSA12345)", summary)
        self.assertIn("Result: abort (exit code 134)", summary)
        self.assertIn("Progress: first-draw at 21.7 seconds; total runtime 48.9 seconds", summary)
        self.assertIn("libSceNpTrophy::sceNpTrophyCreateContext (1 call)", summary)
        self.assertIn("This summary uses only the fields present in the local run report; it does not upload data.", summary)

    def test_summary_names_each_host_os(self):
        for name, fixture, expected in (("linux", "stop-none.json", "System: Linux, Arch Linux"),
                                        ("windows", "stop-crash.json", "System: Windows, Windows 11"),
                                        ("macos", "stop-assert.json", "System: macOS, macOS 14.5")):
            with self.subTest(os=name):
                report = self.report(fixture)
                self.assertEqual(report["system"]["os"], name)
                self.assertIn(expected, render(report))

    def test_counts_entries_beyond_the_summary_preview(self):
        report = self.report("stop-none.json")
        report["coverage"]["missing"] = True
        report["coverage"]["unsupported"] = True
        report["missing"]["functions"] = [
            {"library": "fixture", "name": f"function_{i}", "calls": 1} for i in range(7)
        ]
        report["shaders"]["unsupported"] = [
            {"encoding": "fixture", "opcode": f"instruction_{i}", "count": 1} for i in range(6)
        ]
        report["truncated"]["functions"] = 3
        summary = render(report)
        self.assertIn("2 more functions in the full report", summary)
        self.assertIn("1 more instruction in the full report", summary)
        self.assertIn("3 additional functions omitted", summary)
        self.assertNotIn("fixture::function_5", summary)
        self.assertNotIn("fixture: instruction_5", summary)

    def test_exact_diagnostic_totals_for_whole_float_counts(self):
        report = self.report("stop-none.json")
        maximum = 2 ** 53 - 1
        for counts in ((float(maximum), 2), (maximum, 2.0)):
            with self.subTest(counts=counts):
                report["missing"]["functions"] = [{"name": f"f{i}", "calls": n} for i, n in enumerate(counts)]
                report["shaders"]["unsupported"] = [{"opcode": f"op{i}", "count": n} for i, n in enumerate(counts)]
                summary = render(report)
                self.assertIn(f"Missing functions: {maximum + 2} calls across 2 functions", summary)
                self.assertIn(f"Unsupported shader instructions: {maximum + 2} occurrences across 2 instructions", summary)
                self.assertIn(f"f0 ({maximum} calls)", summary)
                self.assertIn("op1 (2 occurrences)", summary)

    def test_summary_lists_graphics_warnings(self):
        report = self.report("stop-none.json")
        summary = render(report)
        self.assertIn("Graphics warnings: 2 kinds", summary)
        self.assertIn("  - image-results-dropped (214 times, first after 31.2 seconds)", summary)
        self.assertIn("  - snapshot-changed (1 time, first after 44.75 seconds)", summary)
        report["graphics"]["warnings"] = []
        self.assertIn("Graphics warnings: none", render(report))
        del report["graphics"]
        self.assertNotIn("Graphics warnings", render(report))
        for malformed in ([], {}, {"warnings": 3}, {"warnings": ["image-results-dropped"]}):
            report["graphics"] = malformed
            with self.assertRaises(ValueError):
                render(report)

    def test_graphics_warning_kinds_count_distinct_ids(self):
        report = self.report("stop-none.json")
        report["graphics"]["warnings"] = [
            {"id": "draw-skipped", "count": 3, "firstSeconds": 0.5},
            {"id": "draw-skipped", "count": 1, "firstSeconds": 2},
        ]
        lines = render(report).splitlines()
        self.assertIn("Graphics warnings: 1 kind", lines)
        self.assertIn("  - draw-skipped (3 times, first after 0.5 seconds)", lines)
        self.assertIn("  - draw-skipped (1 time, first after 2 seconds)", lines)

    def test_graphics_warning_counts_and_times(self):
        report = self.report("stop-none.json")
        for first in (1, 1.0):
            with self.subTest(first=first):
                report["graphics"]["warnings"] = [{"id": "draw-skipped", "count": 1.0, "firstSeconds": first}]
                self.assertIn("  - draw-skipped (1 time, first after 1 second)", render(report))
        for first in (-0.25, True, None):
            with self.subTest(first=first):
                report["graphics"]["warnings"] = [{"id": "draw-skipped", "firstSeconds": first}]
                self.assertIn("  - draw-skipped (unknown times, first after unknown seconds)", render(report))

    def test_unknown_graphics_counts(self):
        report = self.report("stop-none.json")
        report["graphics"]["warnings"] = [{"id": "draw-skipped", "count": 0, "firstSeconds": 0}, {}]
        summary = render(report)
        self.assertIn("Graphics warnings: unknown kinds", summary)
        self.assertIn("  - draw-skipped (unknown times, first after 0 seconds)", summary)

    def test_summary_marks_uncollected_sections(self):
        report = self.report("stop-missing-function.json")
        report["coverage"]["milestones"] = False
        report["coverage"]["missing"] = False
        report["coverage"]["shaders"] = False
        report["coverage"]["unsupported"] = False
        summary = render(report)
        self.assertIn("Rendering: milestone data was not collected", summary)
        self.assertIn("Missing functions: not collected", summary)
        self.assertIn("Shaders: compilation data was not collected", summary)
        self.assertIn("Unsupported shader instructions: not collected", summary)

    def test_negative_average_fps_is_reported_as_unavailable(self):
        report = self.report("stop-none.json")
        report["run"]["averageFps"] = -1.5
        summary = render(report)
        self.assertIn("Rendering: 12580 frames, average FPS unavailable", summary)
        self.assertNotIn("-1.50 average FPS", summary)

    def test_negative_frame_count_is_not_rendered_as_a_measurement(self):
        report = self.report("stop-none.json")
        report["run"]["framesPresented"] = -5
        report["run"]["averageFps"] = 60
        summary = render(report)
        self.assertIn("Rendering: unknown frame count", summary)
        self.assertNotIn("60.00 average FPS", summary)

    def test_fps_is_not_reported_with_fewer_than_two_frames(self):
        report = self.report("stop-none.json")
        report["run"]["framesPresented"] = 1
        report["run"]["averageFps"] = 60
        summary = render(report)
        self.assertIn("Rendering: 1 frame", summary)
        self.assertNotIn("average FPS", summary)

    def test_whole_frame_counts_preserve_rendering_statistics(self):
        report = self.report("stop-none.json")
        expected = render(report)
        report["run"]["framesPresented"] = 12580.0
        self.assertEqual(render(report), expected)

    def test_frame_times_require_two_presented_frames(self):
        report = self.report("stop-none.json")
        report["run"].update(frameMs={"p50": 10, "p90": 15, "p99": 20}, longestFrameMs=30)
        for frames in (0, 1, 1.0, None, -1, 2.5, True):
            with self.subTest(frames=frames):
                report["run"]["framesPresented"] = frames
                summary = render(report)
                self.assertNotIn("Frame times:", summary)
                self.assertNotIn("average FPS", summary)

    def test_cli_rejects_malformed_collected_diagnostic_lists(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            for section, key in (("missing", "functions"), ("shaders", "unsupported")):
                for value in ("abc", {}, None, [{}] * 5 + [None]):
                    with self.subTest(field=f"{section}.{key}", value=value):
                        report = self.report("stop-none.json")
                        report[section][key] = value
                        path.write_text(json.dumps(report), encoding="utf-8")
                        result = subprocess.run(
                            [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                            capture_output=True, text=True, timeout=15,
                        )
                        self.assertEqual(result.returncode, 2)
                        self.assertEqual(result.stdout, "")
                        self.assertIn(f"{section}.{key}", result.stderr)

    def test_summary_reports_recovery_incomplete_data_and_truncation(self):
        report = self.report("killed-recovered.json")
        report["truncated"]["functions"] = 2
        summary = render(report)
        self.assertIn("Warning: recovered report", summary)
        self.assertIn("Warning: one or more observations were dropped", summary)
        self.assertIn("Warning: one or more diagnostic lists were truncated", summary)

    def test_truncation_warnings_accept_whole_counts(self):
        for key in ("functions", "unsupported", "imageFormats", "descriptors"):
            with self.subTest(key=key):
                report = self.report("stop-none.json")
                report["truncated"][key] = 1.0
                summary = render(report)
                self.assertIn("Warning: one or more diagnostic lists were truncated", summary)
                report["truncated"][key] = 1
                self.assertEqual(render(report), summary)

    def test_truncation_warnings_ignore_invalid_counts(self):
        report = self.report("stop-none.json")
        for value in (0.0, -1, True, 0.5, "1", float("inf")):
            with self.subTest(value=value):
                report["truncated"]["imageFormats"] = value
                self.assertNotIn("Warning: one or more diagnostic lists were truncated", render(report))

    def test_truncated_diagnostics_do_not_claim_complete_totals(self):
        report = self.report("stop-none.json")
        report["truncated"].update(functions=2, unsupported=1)
        summary = render(report)
        self.assertIn("Missing functions: no entries retained", summary)
        self.assertIn("  - 2 additional functions omitted", summary)
        self.assertIn("Unsupported shader instructions: no entries retained", summary)
        self.assertIn("  - 1 additional instruction omitted", summary)
        report["missing"]["functions"] = [{"calls": 3}]
        report["shaders"]["unsupported"] = [{"count": 3}, {"count": 1}]
        summary = render(report)
        self.assertIn("Missing functions: 3 calls across 1 retained function", summary)
        self.assertIn("Unsupported shader instructions: 4 occurrences across 2 retained instructions", summary)

    def test_rejects_non_boolean_run_lifecycle_flags(self):
        for flag in ("recovered", "incomplete"):
            for value in ("false", "true", 0, 1, None, [], {}):
                with self.subTest(flag=flag, value=value):
                    report = self.report("stop-none.json")
                    report["run"][flag] = value
                    with self.assertRaisesRegex(ValueError, f"run\\.{flag}"):
                        render(report)
            with self.subTest(flag=flag, value="absent"):
                report = self.report("stop-none.json")
                del report["run"][flag]
                with self.assertRaisesRegex(ValueError, f"run\\.{flag}"):
                    render(report)

    def test_rejects_contradictory_clean_exit_and_stop_kind(self):
        for fixture, exit_kind, stop_kind in (("stop-none.json", "crash", "none"),
                                              ("stop-crash.json", "clean", "crash"),
                                              ("zero-present.json", "abort", "none")):
            with self.subTest(fixture=fixture, exit=exit_kind, stop=stop_kind):
                report = self.report(fixture)
                report["run"]["exit"] = exit_kind
                report["stop"]["kind"] = stop_kind
                with self.assertRaisesRegex(ValueError, "contradictory run outcome"):
                    run_report_summary.triage_record(report)

    def test_clean_exit_with_no_stop_is_still_accepted(self):
        report = self.report("stop-none.json")
        self.assertEqual(report["run"]["exit"], "clean")
        self.assertEqual(run_report_summary.triage_record(report)[2][0][0], "clean")
    def test_unsupported_preview_distinguishes_variants_with_equal_names(self):
        report = self.report("stop-unsupported-shader.json")
        report["shaders"]["unsupported"] = [
            {"encoding": "VOP3", "opcode": "V_CVT_PK_U8_F32", "opcodeValue": 494, "modifiers": ["clamp", "omod-2"], "count": 2},
            {"encoding": "VOP3", "opcode": "V_CVT_PK_U8_F32", "opcodeValue": 495, "modifiers": None, "count": 2},
            {"encoding": "SOPP", "opcode": "s_nop", "opcodeValue": 0, "modifiers": [], "count": 1},
            {"encoding": "SOPP", "opcode": None, "opcodeValue": 7, "modifiers": None, "count": 1},
        ]
        text = render(report)
        self.assertIn("  - VOP3: V_CVT_PK_U8_F32 (opcode 494) with clamp, omod-2 (2 occurrences)", text)
        self.assertIn("  - VOP3: V_CVT_PK_U8_F32 (opcode 495) (2 occurrences)", text)
        self.assertIn("  - SOPP: s_nop (opcode 0) (1 occurrence)", text)
        self.assertIn("  - SOPP: 7 (1 occurrence)", text)
        self.assertIn("Unsupported shader instructions: 6 occurrences across 4 instructions", text)

    def test_unsupported_preview_rejects_malformed_modifiers(self):
        for modifiers in ("clamp", ["Clamp"], ["clamp"] * 17, [""], [3]):
            with self.subTest(modifiers=modifiers):
                report = self.report("stop-unsupported-shader.json")
                report["shaders"]["unsupported"][0]["modifiers"] = modifiers
                with self.assertRaisesRegex(ValueError, "shaders.unsupported.modifiers"):
                    render(report)
    def test_progress_separates_milestone_time_from_total_runtime(self):
        report = self.report("stop-none.json")
        self.assertIn("Progress: presents at 9.3 seconds; total runtime 312.4 seconds", render(report))
        report["coverage"]["milestones"] = False
        self.assertIn("Progress: presents; total runtime 312.4 seconds", render(report))
        report["coverage"]["milestones"] = True
        report["run"]["milestones"]["firstPresent"] = -1
        self.assertIn("Progress: presents; total runtime 312.4 seconds", render(report))

    def test_rejects_another_report_format_or_version(self):
        for change in ({"format": "other"}, {"version": 2}, {"version": True}):
            with self.subTest(change=change):
                report = self.report("stop-none.json")
                report.update(change)
                with self.assertRaisesRegex(ValueError, "expected an AnyPS5 run report, version 1"):
                    render(report)

    def test_rejects_a_diagnostic_list_holding_a_non_object(self):
        for section, key in (("missing", "functions"), ("shaders", "unsupported")):
            for value in ("text", [1], {"function": 1}):
                with self.subTest(section=section, key=key, value=value):
                    report = self.report("stop-none.json")
                    report[section][key] = value
                    with self.assertRaisesRegex(ValueError, f"report field '{section}\\.{key}' must be an array of objects"):
                        render(report)

    def test_cli_rejects_non_boolean_run_lifecycle_flags(self):
        with tempfile.TemporaryDirectory() as directory:
            for flag in ("recovered", "incomplete"):
                report = self.report("stop-none.json")
                report["run"][flag] = "false"
                path = Path(directory) / f"{flag}.json"
                path.write_text(json.dumps(report), encoding="utf-8")
                result = subprocess.run(
                    [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                    capture_output=True, text=True, encoding="utf-8", timeout=10,
                )
                with self.subTest(flag=flag):
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(f"run.{flag}", result.stderr)

    def test_unknown_text_does_not_emit_terminal_control_characters(self):
        report = self.report("stop-none.json")
        report["game"]["name"] = "Example\x1b[31mGame"
        summary = render(report)
        self.assertNotIn("\x1b", summary)

    def test_malformed_numbers_do_not_emit_terminal_control_characters(self):
        report = self.report("stop-none.json")
        report["run"]["exitCode"] = "\x1b[2J"
        report["run"]["seconds"] = "\nInjected line"
        report["system"]["ramGiB"] = True
        report["shaders"]["compiled"] = "\x1b[2J"
        summary = render(report)
        self.assertNotIn("\x1b", summary)
        self.assertNotIn("Injected line", summary)
        self.assertIn("exit code unknown", summary)
        self.assertIn("total runtime unknown", summary)
        self.assertIn("unknown GiB RAM", summary)
        self.assertIn("Shaders: unknown compiled", summary)

    def test_malformed_totals_are_unknown(self):
        report = self.report("stop-none.json")
        report["coverage"].update(missing=True, unsupported=True)
        report["missing"]["functions"] = [{"calls": 2}, {"calls": "\x1b[2J"}]
        report["shaders"]["unsupported"] = [{"count": 3}, {"count": []}]
        summary = render(report)
        self.assertIn("Missing functions: unknown calls across 2 functions", summary)
        self.assertIn("Unsupported shader instructions: unknown occurrences across 2 instructions", summary)
        self.assertNotIn("\x1b", summary)

    def test_unavailable_diagnostic_counts_are_not_zero(self):
        report = self.report("stop-none.json")
        for count in (None, 0, -1, True, 1.5):
            with self.subTest(count=count):
                function = {"library": "fixture", "name": "f"}
                instruction = {"encoding": "fixture", "opcode": "op"}
                if count is not None:
                    function["calls"] = instruction["count"] = count
                report["missing"]["functions"] = [{"calls": 2}, function]
                report["shaders"]["unsupported"] = [{"count": 2}, instruction]
                summary = render(report)
                self.assertIn("Missing functions: unknown calls across 2 functions", summary)
                self.assertIn("fixture::f (unknown calls)", summary)
                self.assertIn("Unsupported shader instructions: unknown occurrences across 2 instructions", summary)
                self.assertIn("fixture: op (unknown occurrences)", summary)

    def test_missing_lists_do_not_report_zero_observations(self):
        report = self.report("stop-none.json")
        del report["missing"]["functions"], report["shaders"]["unsupported"]
        summary = render(report)
        self.assertIn("Missing functions: unavailable", summary)
        self.assertIn("Unsupported shader instructions: unavailable", summary)
        report["missing"]["functions"] = []
        report["shaders"]["unsupported"] = []
        summary = render(report)
        self.assertIn("Missing functions: 0 calls across 0 functions", summary)
        self.assertIn("Unsupported shader instructions: 0 occurrences across 0 instructions", summary)

    def test_shader_counts_distinguish_missing_from_zero(self):
        report = self.report("stop-none.json")
        del report["shaders"]["compiled"], report["shaders"]["failed"]
        self.assertIn("Shaders: unknown compiled, unknown failures", render(report))
        report["shaders"].update(compiled=0.0, failed=0.0)
        self.assertIn("Shaders: 0 compiled, 0 failures", render(report))

    def test_rejects_non_boolean_coverage_flags(self):
        for flag in ("milestones", "missing", "shaders", "unsupported"):
            for value in ("false", "true", 0, 1, None, []):
                with self.subTest(flag=flag, value=value):
                    report = self.report("stop-none.json")
                    report["coverage"][flag] = value
                    with self.assertRaisesRegex(ValueError, f"coverage\\.{flag}"):
                        render(report)

    def test_rejects_other_report_formats(self):
        with self.assertRaisesRegex(ValueError, "AnyPS5 run report"):
            render({"format": "other", "version": 1})

    def test_cli_writes_utf8_to_redirected_stdout(self):
        report = self.report("stop-missing-function.json")
        title = "\u65e5\u672c\u8a9e"
        report["game"]["name"] = title
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "anyps5-report.json"
            path.write_text(json.dumps(report, ensure_ascii=False), encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                env=dict(os.environ, PYTHONIOENCODING="cp1251"), capture_output=True, timeout=10,
            )
        self.assertEqual(result.returncode, 0, result.stderr.decode("ascii", errors="backslashreplace"))
        self.assertIn(f"Game: {title} (PPSA12345)", result.stdout.decode("utf-8").splitlines())

    def test_summary_includes_build_stop_source_and_frame_times(self):
        report = self.report("stop-missing-function.json")
        report["anyps5"] = {"release": "v0.2.0", "commit": "0123456789abcdef0123456789abcdef01234567", "modified": False}
        report["stop"]["source"] = "core/libs/prx/libSceNpTrophy/Export.cpp:42"
        report["run"].update(stage="presents", framesPresented=301, averageFps=60, fpsWindowSeconds=5)
        report["run"]["milestones"]["firstPresent"] = 22
        report["run"]["frameMs"] = {"p50": 16.5, "p90": 18.25, "p99": 24}
        report["run"]["longestFrameMs"] = 41.2
        report["run"]["redZone"] = {"leaves": 760, "unframed": 6, "imagesWithoutBounds": 1}
        summary = render(report)
        self.assertIn("Build: v0.2.0, commit 0123456789ab, clean", summary)
        self.assertIn("Frame times: p50 16.50 ms, p90 18.25 ms, p99 24.00 ms; longest 41.20 ms", summary)
        self.assertIn("Red-zone: 6/760 unframed, 1 image without bounds", summary)
        self.assertIn("Stop: missing-function (runtime-stop) at core/libs/prx/libSceNpTrophy/Export.cpp:42:", summary)

    def test_summary_handles_older_report_without_optional_fields(self):
        report = self.report("stop-none.json")
        report.pop("anyps5", None)
        report["run"].pop("frameMs", None)
        report["run"].pop("longestFrameMs", None)
        report["stop"].pop("source", None)
        summary = render(report)
        self.assertNotIn("Build:", summary)
        self.assertNotIn("Frame times:", summary)
        self.assertIn("Stop: none (guest-exit):", summary)

    def test_recipe_identifies_truncated_input_recording(self):
        report = self.report("stop-none.json")
        setup = {
            "recording": "anyps5-pad.txt", "recordingTruncated": False,
            "script": None, "scriptLoopMs": None, "replay": None, "record": None,
            "live": False, "keyboardIgnored": False,
        }
        recipe = {"format": "anyps5-recipe", "version": 1, "run": {"id": report["run"]["id"]}, "input": setup}
        complete = render(report, recipe)
        self.assertIn("  - input: recording=anyps5-pad.txt", complete.splitlines())
        self.assertNotIn("Warning:", complete)

        setup["recordingTruncated"] = True
        truncated = render(report, recipe)
        self.assertIn("  - input: recording=anyps5-pad.txt", truncated.splitlines())
        self.assertEqual([line for line in truncated.splitlines() if line.startswith("Warning:")],
                         ["Warning: input recording was truncated. Replay holds the last recorded state."])

        setup.update(recording="pad\nfile.txt", recordingTruncated="false", replay="route.txt")
        replay = render(report, recipe)
        self.assertIn("  - input: replay=route.txt, recording=pad file.txt", replay.splitlines())
        self.assertNotIn("Warning:", replay)
        recipe["input"] = {"record": "manual.txt"}
        self.assertIn("  - input: record=manual.txt", render(report, recipe).splitlines())

    def test_recipe_reports_pad_script_loop_interval(self):
        report = self.report("stop-none.json")
        setup = {"script": "route.txt", "scriptLoopMs": 500, "live": True}
        recipe = {"format": "anyps5-recipe", "version": 1, "run": {"id": report["run"]["id"]}, "input": setup}
        self.assertIn("  - input: script=route.txt, scriptLoopMs=500, live=true", render(report, recipe).splitlines())
        for value in (None, False, True, 0, -1, 1.5, "500"):
            with self.subTest(value=value):
                setup["scriptLoopMs"] = value
                self.assertIn("  - input: script=route.txt, live=true", render(report, recipe).splitlines())

    def test_cli_recipe_displays_sorted_settings_and_checks_run_id(self):
        report = self.report("stop-missing-function.json")
        matching_recipe = {
            "format": "anyps5-recipe",
            "version": 1,
            "run": {"id": report["run"]["id"]},
            "environment": {"ANYPS5_PRESENT_MODE": "immediate", "ANYPS5_GPU": "Radeon"},
            "configFiles": ["anyps5-input.ini"],
            "input": {"replay": "anyps5-pad.txt", "keyboardIgnored": True},
        }
        mismatched_recipe = dict(matching_recipe, run={"id": "ffffffffffffffffffffffffffffffff"})
        with tempfile.TemporaryDirectory() as directory:
            report_path = Path(directory) / "anyps5-report.json"
            recipe_path = Path(directory) / "anyps5-recipe.json"
            mismatch_path = Path(directory) / "mismatch-recipe.json"
            bad_path = Path(directory) / "bad-recipe.json"
            report_path.write_text(json.dumps(report), encoding="utf-8")
            recipe_path.write_text(json.dumps(matching_recipe), encoding="utf-8")
            mismatch_path.write_text(json.dumps(mismatched_recipe), encoding="utf-8")
            bad_path.write_text('{"format":"anyps5-recipe","version":1,"version":1}', encoding="utf-8")

            matched = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), "--recipe", str(recipe_path), str(report_path)],
                capture_output=True, text=True, encoding="utf-8", timeout=15,
            )
            self.assertEqual(matched.returncode, 0, matched.stderr)
            self.assertIn("Recipe settings:\n  - ANYPS5_GPU=Radeon\n  - ANYPS5_PRESENT_MODE=immediate", matched.stdout)
            self.assertIn("  - config files: anyps5-input.ini", matched.stdout)
            self.assertIn("  - input: replay=anyps5-pad.txt, keyboardIgnored=true", matched.stdout)
            self.assertNotIn("recipe run ID does not match", matched.stdout)

            mismatched = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), "--recipe", str(mismatch_path), str(report_path)],
                capture_output=True, text=True, encoding="utf-8", timeout=15,
            )
            self.assertEqual(mismatched.returncode, 0, mismatched.stderr)
            self.assertIn("Warning: recipe run ID does not match report run ID", mismatched.stdout)
            self.assertIn("Stop: missing-function", mismatched.stdout)

            invalid = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), "--recipe", str(bad_path), str(report_path)],
                capture_output=True, text=True, encoding="utf-8", timeout=15,
            )
            self.assertEqual(invalid.returncode, 2)
            self.assertEqual(invalid.stdout, "")

            conflict = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), "--triage", "--recipe", str(recipe_path), str(report_path)],
                capture_output=True, text=True, encoding="utf-8", timeout=15,
            )
            self.assertEqual(conflict.returncode, 2)
            self.assertIn("--recipe cannot be combined with --triage", conflict.stderr)

    def test_unnamed_instruction_with_opcode_zero_shows_its_number(self):
        report = self.report("stop-none.json")
        report["coverage"]["unsupported"] = True
        report["shaders"]["unsupported"] = [
            {"encoding": "SOPP", "opcode": None, "opcodeValue": 0, "modifiers": None, "count": 2},
            {"encoding": "VOP2", "opcode": None, "opcodeValue": None, "modifiers": None, "count": 1},
        ]
        summary = render(report)
        self.assertIn("  - SOPP: 0 (2 occurrences)", summary)
        self.assertIn("  - VOP2: unknown instruction (1 occurrence)", summary)

    def test_non_finite_metrics_and_counts_are_not_rendered_as_measurements(self):
        for non_finite in (float("nan"), float("inf"), float("-inf")):
            with self.subTest(value=repr(non_finite)):
                report = self.report("stop-none.json")
                report["run"]["exitCode"] = non_finite
                report["run"]["seconds"] = non_finite
                report["run"]["averageFps"] = non_finite
                report["system"]["ramGiB"] = non_finite
                report["missing"]["functions"] = [
                    {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext", "calls": non_finite}
                ]
                report["truncated"]["functions"] = non_finite
                report["shaders"]["compiled"] = non_finite
                report["shaders"]["failed"] = non_finite
                report["shaders"]["unsupported"] = [
                    {"encoding": "SOPP", "opcode": "s_nop", "opcodeValue": 0, "modifiers": None, "count": non_finite}
                ]
                report["truncated"]["unsupported"] = non_finite
                summary = render(report)
                self.assertIn("Result: clean (exit code unknown)", summary)
                self.assertIn("Progress: presents at 9.3 seconds; total runtime unknown", summary)
                self.assertIn("Rendering: 12580 frames, average FPS unavailable", summary)
                self.assertIn("unknown GiB RAM", summary)
                self.assertIn("Missing functions: unknown calls across 1 function", summary)
                self.assertIn("  - libSceNpTrophy::sceNpTrophyCreateContext (unknown calls)", summary)
                self.assertIn("  - unknown additional functions omitted", summary)
                self.assertIn("Shaders: unknown compiled, unknown failures", summary)
                self.assertIn("Unsupported shader instructions: unknown occurrences across 1 instruction", summary)
                self.assertIn("  - SOPP: s_nop (opcode 0) (unknown occurrences)", summary)
                self.assertIn("  - unknown additional instructions omitted", summary)

    def test_overflowing_finite_totals_and_cli_non_finite_metrics_are_unknown(self):
        for sign in (1.0, -1.0):
            with self.subTest(sign=sign):
                report = self.report("stop-none.json")
                value = sign * 1e308
                report["missing"]["functions"] = [
                    {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext", "calls": value},
                    {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateHandle", "calls": value},
                ]
                report["shaders"]["unsupported"] = [
                    {"encoding": "SOPP", "opcode": "s_nop", "opcodeValue": 0, "modifiers": None, "count": value},
                    {"encoding": "SOPP", "opcode": "s_endpgm", "opcodeValue": 1, "modifiers": None, "count": value},
                ]
                summary = render(report)
                self.assertIn("Missing functions: unknown calls across 2 functions", summary)
                self.assertIn("Unsupported shader instructions: unknown occurrences across 2 instructions", summary)

        cli_report = self.report("stop-none.json")
        cli_report["run"]["exitCode"] = float("nan")
        cli_report["run"]["seconds"] = float("inf")
        cli_report["run"]["averageFps"] = float("-inf")
        cli_report["system"]["ramGiB"] = float("nan")
        cli_report["missing"]["functions"] = [
            {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext", "calls": 1e308},
            {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateHandle", "calls": 1e308},
        ]
        cli_report["shaders"]["compiled"] = float("inf")
        cli_report["shaders"]["failed"] = float("nan")
        cli_report["shaders"]["unsupported"] = [
            {"encoding": "SOPP", "opcode": "s_nop", "opcodeValue": 0, "modifiers": None, "count": 1e308},
            {"encoding": "SOPP", "opcode": "s_endpgm", "opcodeValue": 1, "modifiers": None, "count": 1e308},
        ]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "anyps5-report.json"
            path.write_text(json.dumps(cli_report), encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                timeout=10,
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Result: clean (exit code unknown)", result.stdout)
        self.assertIn("Progress: presents at 9.3 seconds; total runtime unknown", result.stdout)
        self.assertIn("Rendering: 12580 frames, average FPS unavailable", result.stdout)
        self.assertIn("unknown GiB RAM", result.stdout)
        self.assertIn("Missing functions: unknown calls across 2 functions", result.stdout)
        self.assertIn("Shaders: unknown compiled, unknown failures", result.stdout)
        self.assertIn("Unsupported shader instructions: unknown occurrences across 2 instructions", result.stdout)

    def test_large_finite_integers_render_without_float_overflow(self):
        huge = 10 ** 400
        report = self.report("stop-none.json")
        report["run"]["exitCode"] = huge
        report["run"]["seconds"] = huge
        report["run"]["framesPresented"] = huge
        report["run"]["averageFps"] = huge
        report["system"]["ramGiB"] = huge
        report["missing"]["functions"] = [
            {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext", "calls": huge},
            {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateHandle", "calls": huge},
        ]
        report["shaders"]["compiled"] = huge
        report["shaders"]["failed"] = huge
        report["shaders"]["unsupported"] = [
            {"encoding": "SOPP", "opcode": "s_nop", "opcodeValue": 0, "modifiers": None, "count": huge}
        ]
        summary = render(report)
        self.assertIn(f"Result: clean (exit code {huge})", summary)
        self.assertIn(f"Progress: presents at 9.3 seconds; total runtime {huge} seconds", summary)
        self.assertIn(f"Rendering: {huge} frames, {huge}.00 average FPS", summary)
        self.assertIn(f"{huge} GiB RAM", summary)
        self.assertIn(f"Missing functions: {huge * 2} calls across 2 functions", summary)
        self.assertIn(f"Shaders: {huge} compiled, {huge} failures", summary)
        self.assertIn(f"Unsupported shader instructions: {huge} occurrences across 1 instruction", summary)

    def test_mixed_float_and_large_integer_totals_are_unknown(self):
        for values in ((10 ** 400, 1.0), (1.0, 10 ** 400)):
            with self.subTest(values=values):
                report = self.report("stop-none.json")
                report["missing"]["functions"] = [{"calls": value} for value in values]
                report["shaders"]["unsupported"] = [{"count": value} for value in values]
                summary = render(report)
                self.assertIn("Missing functions: unknown calls across 2 functions", summary)
                self.assertIn("Unsupported shader instructions: unknown occurrences across 2 instructions", summary)

    def test_rejects_report_missing_a_required_section(self):
        for key in ("game", "stop"):
            with self.subTest(key=key):
                report = self.report("stop-none.json")
                report[key] = []
                with self.assertRaisesRegex(ValueError, f"report field '{key}' must be an object"):
                    render(report)

    def test_lists_are_limited_to_five_entries(self):
        report = self.report("stop-none.json")
        report["coverage"].update(missing=True, unsupported=True)
        report["missing"]["functions"] = [{"library": "libX", "name": f"fn{i}", "calls": 1} for i in range(7)]
        report["shaders"]["unsupported"] = [{"encoding": "SOPP", "opcode": f"op{i}", "count": 1} for i in range(7)]
        summary = render(report)
        self.assertIn("Missing functions: 7 calls across 7 functions", summary)
        self.assertIn("libX::fn4", summary)
        self.assertNotIn("libX::fn5", summary)
        self.assertIn("SOPP: op4", summary)
        self.assertNotIn("SOPP: op5", summary)

    def test_stop_summary_includes_reason_and_message(self):
        report = self.report("stop-none.json")
        report["stop"].update(kind="crash", reason="SIGSEGV", message="bad access")
        self.assertIn("Stop: crash (SIGSEGV): bad access", render(report))

    def test_average_fps_is_formatted_with_two_decimals(self):
        report = self.report("stop-none.json")
        report["run"]["averageFps"] = 59.9
        self.assertIn("average FPS", render(report))
        self.assertIn(", 59.90 average FPS", render(report))

    def test_cli_reports_unreadable_and_invalid_input(self):
        with tempfile.TemporaryDirectory() as directory:
            missing = Path(directory) / "missing.json"
            invalid = Path(directory) / "invalid.json"
            invalid.write_text("{not json", encoding="utf-8")
            wrong = Path(directory) / "wrong.json"
            wrong.write_text("[]", encoding="utf-8")
            for path in (missing, invalid, wrong):
                with self.subTest(path=path.name):
                    result = subprocess.run(
                        [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                        capture_output=True, text=True, timeout=15,
                    )
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("run_report_summary:", result.stderr)


class TextHelperTests(unittest.TestCase):
    def test_text_replaces_control_characters_and_names_missing_values(self):
        self.assertEqual(run_report_summary.text("a\tb\x01"), "a b ")
        self.assertEqual(run_report_summary.text(""), "unknown")
        self.assertEqual(run_report_summary.text(None), "unknown")

    def test_number_text_prints_finite_numbers_and_names_the_rest(self):
        self.assertEqual(run_report_summary.number_text(3), "3")
        self.assertEqual(run_report_summary.number_text(2.5), "2.5")
        self.assertEqual(run_report_summary.number_text(float("nan")), "unknown")
        self.assertEqual(run_report_summary.number_text(True), "unknown")

    def test_count_text_pluralises_by_value(self):
        self.assertEqual(run_report_summary.count_text(1, "file"), "1 file")
        self.assertEqual(run_report_summary.count_text(2, "file"), "2 files")
        self.assertEqual(run_report_summary.count_text(0, "file"), "0 files")
        self.assertEqual(run_report_summary.count_text("x", "file"), "unknown files")

    def test_total_count_sums_dict_items_and_skips_others(self):
        self.assertEqual(run_report_summary.total_count([{"a": 1}, {"a": 2}, {}, 5], "a"), 3)

    def test_total_count_refuses_non_finite_totals_and_counts(self):
        self.assertIsNone(run_report_summary.total_count([{"a": float("inf")}], "a"))
        self.assertIsNone(run_report_summary.total_count([{"a": 1e308}, {"a": 1e308}], "a"))
        self.assertIsNone(run_report_summary.total_count([{"a": "2"}], "a"))


class RunReportTriageTests(unittest.TestCase):
    fixtures = ROOT / "docs/run-report-fixtures"

    def triage(self, *reports):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools/run_report_summary.py"), "--triage", *map(str, reports)],
            capture_output=True, text=True, encoding="utf-8", timeout=15,
        )

    def write_report(self, directory, filename, **changes):
        report = json.loads((self.fixtures / "stop-missing-function.json").read_text(encoding="utf-8"))
        for section, values in changes.items():
            report[section].update(values)
        path = Path(directory) / filename
        path.write_text(json.dumps(report), encoding="utf-8")
        return path

    def test_triage_groups_runs_without_counting_copies_or_exposing_ids(self):
        missing = self.fixtures / "stop-missing-function.json"
        with tempfile.TemporaryDirectory() as directory:
            copied = self.write_report(directory, "copied.json")
            another_run = self.write_report(directory, "repeat.json", run={"id": "1" * 32})
            other_content = self.write_report(directory, "other-content.json",
                                              game={"contentVersion": "01.003.000"}, run={"id": "2" * 32})
            modified = self.fixtures / "stop-crash.json"
            unknown = self.fixtures / "missing-metadata-gpu.json"
            result = self.triage(missing, copied, another_run, other_content, modified, unknown)
            reversed_result = self.triage(unknown, modified, other_content, another_run, copied, missing)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(reversed_result.returncode, 0, reversed_result.stderr)
        self.assertEqual(result.stdout, reversed_result.stdout)
        data = json.loads(result.stdout)
        self.assertEqual((data["input_reports"], data["unique_runs"], data["duplicate_reports"]), (6, 5, 1))
        self.assertEqual(len(data["groups"]), 4)
        first = next(group for group in data["groups"] if group["runs"] == 2)
        self.assertEqual(first["outcomes"],
                         [{"exit": "abort", "stage": "first-draw", "stop_kind": "missing-function",
                           "stop_reason": "runtime-stop", "runs": 2}])
        self.assertEqual(first["missing_functions"],
                         [{"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext",
                           "observed_calls": 2, "runs": 2}])
        self.assertEqual(first["content_version"], "01.002.000")
        self.assertIs(first["build_modified"], False)
        self.assertTrue(any(group["build_modified"] is True for group in data["groups"]))
        self.assertTrue(any(group["title_id"] is None and group["build_commit"] is None for group in data["groups"]))
        for hidden in ("a7c41e9b05d2438f8e1b6a90c3d5f712", "copied.json", "Example Game", "General.cpp"):
            self.assertNotIn(hidden, result.stdout)

    def test_triage_records_red_zone_gaps_only_when_present(self):
        with tempfile.TemporaryDirectory() as directory:
            clean = self.write_report(directory, "clean.json", run={"id": "4" * 32, "redZone": {"leaves": 612, "unframed": 0, "imagesWithoutBounds": 0}})
            gap = self.write_report(directory, "gap.json", run={"id": "5" * 32, "redZone": {"leaves": 760, "unframed": 2, "imagesWithoutBounds": 1}})
            gap_b = self.write_report(directory, "gap-b.json", run={"id": "6" * 32, "redZone": {"leaves": 760, "unframed": 0, "imagesWithoutBounds": 1}})
            clean_only = self.triage(clean)
            self.assertEqual(clean_only.returncode, 0, clean_only.stderr)
            self.assertNotIn("red_zone_gaps", json.loads(clean_only.stdout))
            with_gap = self.triage(clean, gap, gap_b)
            self.assertEqual(with_gap.returncode, 0, with_gap.stderr)
            self.assertEqual(
                json.loads(with_gap.stdout)["red_zone_gaps"],
                [
                    {
                        "title_id": "PPSA12345",
                        "content_version": "01.002.000",
                        "build_commit": "40f2a9c3d1b7e5864a0c9d2e7f13b5a8c6d49e01",
                        "build_release": "v0.1.3",
                        "build_modified": False,
                        "leaves": 760,
                        "unframed": 0,
                        "images_without_bounds": 1,
                        "runs": 1,
                    },
                    {
                        "title_id": "PPSA12345",
                        "content_version": "01.002.000",
                        "build_commit": "40f2a9c3d1b7e5864a0c9d2e7f13b5a8c6d49e01",
                        "build_release": "v0.1.3",
                        "build_modified": False,
                        "leaves": 760,
                        "unframed": 2,
                        "images_without_bounds": 1,
                        "runs": 1,
                    },
                ],
            )

    def test_red_zone_accepts_whole_valued_floats_and_rejects_invalid_values(self):
        report = json.loads((ROOT / "docs/run-report-fixtures/stop-none.json").read_text(encoding="utf-8"))
        report["run"]["redZone"] = {"leaves": 760.0, "unframed": 2.0, "imagesWithoutBounds": 1.0}
        self.assertIn("Red-zone: 2/760 unframed, 1 image without bounds", render(report))
        with tempfile.TemporaryDirectory() as directory:
            int_run = self.write_report(directory, "int.json", run={"id": "7" * 32, "redZone": {"leaves": 760, "unframed": 2, "imagesWithoutBounds": 0}})
            float_run = self.write_report(directory, "float.json", run={"id": "8" * 32, "redZone": {"leaves": 760.0, "unframed": 2.0, "imagesWithoutBounds": 0.0}})
            triaged = self.triage(int_run, float_run)
            self.assertEqual(triaged.returncode, 0, triaged.stderr)
            self.assertEqual(json.loads(triaged.stdout)["red_zone_gaps"][0]["runs"], 2)
            for bad in (1.5, -1.0, True, "1"):
                with self.subTest(bad=bad):
                    bad_path = self.write_report(directory, "bad.json", run={"id": "9" * 32, "redZone": {"leaves": bad, "unframed": 0, "imagesWithoutBounds": 0}})
                    res = self.triage(bad_path)
                    self.assertEqual(res.returncode, 2)
                    self.assertIn("run.redZone.leaves", res.stderr)

    def test_triage_marks_missing_function_evidence_by_coverage(self):
        clean = self.fixtures / "stop-none.json"
        recovered = self.fixtures / "killed-recovered.json"
        with tempfile.TemporaryDirectory() as directory:
            uncollected = self.write_report(directory, "uncollected.json", coverage={"missing": False},
                                             missing={"functions": []}, run={"id": "3" * 32})
            truncated = self.write_report(directory, "truncated.json", truncated={"functions": 4})
            result = self.triage(clean, recovered, uncollected, truncated)
        self.assertEqual(result.returncode, 0, result.stderr)
        group, = json.loads(result.stdout)["groups"]
        self.assertEqual(group["missing_function_coverage"],
                         {"complete": 1, "complete_without_observations": 1, "partial": 2, "not_collected": 1})
        self.assertEqual((group["recovered_runs"], group["incomplete_runs"]), (1, 1))
        self.assertEqual(group["missing_functions"][0]["observed_calls"], 1)

    def test_triage_rejects_invalid_or_conflicting_inputs_without_partial_output(self):
        missing = self.fixtures / "stop-missing-function.json"
        with tempfile.TemporaryDirectory() as directory:
            cases = (
                (self.write_report(directory, "id.json", run={"id": "invalid"}), "run.id"),
                (self.write_report(directory, "calls.json",
                                   missing={"functions": [{"library": None, "name": "sample", "calls": -1}]}), "calls"),
                (self.write_report(directory, "conflicting.json", stop={"kind": "other"}), "conflicting"),
                (Path(directory) / "absent.json", "read"),
            )
            for other, diagnostic in cases:
                with self.subTest(input=other.name):
                    result = self.triage(missing, other)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("report 2", result.stderr)
                    self.assertIn(diagnostic, result.stderr)
                    self.assertNotIn(str(directory), result.stderr)

    def test_multiple_reports_without_triage_are_a_usage_error(self):
        report = self.fixtures / "stop-none.json"
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools/run_report_summary.py"), str(report), str(report)],
            capture_output=True, text=True, encoding="utf-8", timeout=15,
        )
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("error: multiple report paths require --triage", result.stderr)

    def test_triage_rejects_reports_that_contradict_their_coverage(self):
        valid = self.fixtures / "stop-none.json"
        with tempfile.TemporaryDirectory() as directory:
            stage = self.write_report(directory, "stage.json", coverage={"milestones": False})
            functions = self.write_report(directory, "functions.json", coverage={"missing": False})
            for other, diagnostic in (
                (stage, "report 2: report contains a recorded stage with coverage.milestones off"),
                (functions, "report 2: report contains missing function data with coverage.missing off"),
            ):
                with self.subTest(input=other.name):
                    result = self.triage(valid, other)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(diagnostic, result.stderr)

    def test_triage_requires_missing_functions_and_a_valid_build_record(self):
        valid = self.fixtures / "stop-none.json"
        base = json.loads((self.fixtures / "stop-missing-function.json").read_text(encoding="utf-8"))
        without_functions = json.loads(json.dumps(base))
        del without_functions["missing"]["functions"]
        build_not_object = json.loads(json.dumps(base))
        build_not_object["anyps5"] = "v1.0"
        modified_not_boolean = json.loads(json.dumps(base))
        modified_not_boolean["anyps5"]["modified"] = "yes"
        with tempfile.TemporaryDirectory() as directory:
            for name, report, diagnostic in (
                ("functions.json", without_functions, "report 2: report field 'missing.functions' is required"),
                ("build.json", build_not_object, "report 2: report field 'anyps5' must be an object"),
                ("modified.json", modified_not_boolean, "report 2: invalid report field 'anyps5.modified'"),
            ):
                with self.subTest(input=name):
                    path = Path(directory) / name
                    path.write_text(json.dumps(report), encoding="utf-8")
                    result = self.triage(valid, path)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(diagnostic, result.stderr)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        report = ROOT / "docs/run-report-fixtures" / "stop-none.json"
        for options in ([], ["--triage"]):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable, str(ROOT / "tools/run_report_summary.py"), *options, str(report)],
                                            stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = run_report_summary.sys.stdout
        try:
            run_report_summary.sys.stdout = None
            run_report_summary.write_stdout("output")
        finally:
            run_report_summary.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = run_report_summary.sys.stdout
        try:
            broken = BrokenPipe()
            run_report_summary.sys.stdout = broken
            with patch.object(run_report_summary.os, "open", side_effect=OSError(24, "too many open files")):
                run_report_summary.write_stdout("output")
            self.assertIsNot(run_report_summary.sys.stdout, broken)
            run_report_summary.sys.stdout.flush()
        finally:
            run_report_summary.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = run_report_summary.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            run_report_summary.sys.stdout = broken
            with patch.object(run_report_summary.os, "open", return_value=devnull), \
                    patch.object(run_report_summary.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                run_report_summary.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(run_report_summary.sys.stdout, broken)
            run_report_summary.sys.stdout.flush()
        finally:
            run_report_summary.sys.stdout = original


class InputErrorPathTests(unittest.TestCase):
    def test_report_read_errors_name_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bad_json = root / "bad-report.json"
            bad_json.write_bytes(b"{not json")
            bad_utf8 = root / "utf16-report.json"
            bad_utf8.write_bytes(b"\xff\xfe not utf8")
            for path, expected in ((bad_json, "Expecting property name"), (bad_utf8, "utf-8")):
                with self.subTest(path=path.name):
                    result = subprocess.run([sys.executable, str(ROOT / "tools/run_report_summary.py"), str(path)],
                                            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn(str(path), result.stderr)
                    self.assertIn(expected, result.stderr)
                    self.assertNotIn("Traceback", result.stderr)

    def test_recipe_read_errors_name_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            report = root / "report.json"
            report.write_bytes(b"{not json")
            bad_json = root / "bad-recipe.json"
            bad_json.write_bytes(b"{not json")
            bad_utf8 = root / "utf16-recipe.json"
            bad_utf8.write_bytes(b"\xff\xfe not utf8")
            for path, expected in ((bad_json, "Expecting property name"), (bad_utf8, "utf-8")):
                with self.subTest(path=path.name):
                    result = subprocess.run([sys.executable, str(ROOT / "tools/run_report_summary.py"), "--recipe", str(path), str(report)],
                                            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn(str(path), result.stderr)
                    self.assertIn(expected, result.stderr)
                    self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
