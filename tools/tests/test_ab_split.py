import argparse
import csv
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ab_split


def present(busy, gaps, presents=40, dropped=0):
    return (f"[present] {presents} presents over 10 s ({dropped} dropped: no free swapchain image; 1 may trail on the GPU); "
            f"inflight_wait p50 0.00 ms, p90 0.18 ms, max 0.37 ms over {presents}; per frame, presented or dropped: "
            f"GPU busy {busy:.1f} ms, idle gaps {gaps:.1f} ms (0 batches without a completion record); per flip: 3.0 batches "
            "recorded (0.0 unsignaled at the flip); per present: 1.0 batches ahead of the blit, 0.0 after it; after the flip "
            "packet: last submit 0.1 ms, blit submit 0.2 ms; in-place reads overwritten before execution: 0 of 0 checked")


def gputime(total, program, staging, presents=40):
    return (f"[gputime] {total:.0f} ms of GPU time in 90 batches over 10 s (batch 900 ms first to last command; classes 300 ms, "
            f"all ranges 800 ms, untimed 100 ms outside every range; {presents} presents; 0 ranges dropped at the 512 cap); "
            f"by program: 0x1000 x10 {program:.0f}ms 0x2000 x4 5ms; by class: staging-in x80 {staging:.1f}ms 2.0MiB "
            "(per present x2.0 9.99ms 0.05MiB) present-blit x40 4.0ms 0.0MiB (per present x1.0 0.10ms 0.00MiB)")


def draw(per_commit, room, drain, commits=1000, enqueued=1000):
    return (f"[draw] pipelined (10 s, depth 64): {commits} commits at {per_commit:.1f} us each on the committer, 0 failed; "
            f"{enqueued} enqueued behind 2.00 on average, waiting {room:.1f} us per draw for room; 0 read ranges, 0 stores held; "
            f"drains: packet 10 ({drain:.1f} ms) submission 2 (1.0 ms); packet drains by opcode: 0x49 x3 0 read ranges, 0 stores held")


def syncwait(first, second):
    return ("[syncwait] unlocked hook waits by read site (10 s; count/GPU wait, avg batches up to the target, avg of them "
            "unsignaled at the start, target was the newest submission, avg target submit-to-signal ms):"
            f" copy 3/{first:.0f}ms 1.0 0.0 100% 2.0 fill 1/{second:.0f}ms 1.0 0.0 0% 1.0; batches ahead by queue: 0x0 4")


def reports(busy, total, program, staging, per_commit, wait):
    return [present(busy, 50.0), gputime(total, program, staging), draw(per_commit, 2.0, 5.0), syncwait(wait, 10.0)]


def phase_lines(kind, index, begin, seconds, busy, total, program, staging, per_commit, wait, presents=40):
    lines = [f"[ab] phase {kind} {index} begins at present {begin} (t {seconds:.3f} s): APS5_NO_BARRIER_BATCH {'set' if kind == 'A' else 'unset'}"]
    lines += reports(999.0, 999.0, 999.0, 999.0, 999.0, 999.0)
    lines.append(f"[ab] phase {kind} {index} settled at present {begin + 2} (t {seconds + 2:.3f} s)")
    lines += reports(888.0, 888.0, 888.0, 888.0, 888.0, 888.0)
    lines += reports(busy, total, program, staging, per_commit, wait)
    lines += reports(busy, total, program, staging, per_commit, wait)
    return lines


def log():
    lines = ["[gpu] startup", "[ab] in-run A/B: phases of 30.0 s from present 100, settle 2.0 s; A: APS5_NO_BARRIER_BATCH set; B: APS5_NO_BARRIER_BATCH unset"]
    lines += reports(777.0, 777.0, 777.0, 777.0, 777.0, 777.0)
    lines += phase_lines("A", 0, 100, 10.0, 100.0, 400.0, 40.0, 8.0, 200.0, 30.0)
    lines += phase_lines("B", 1, 140, 40.0, 130.0, 480.0, 60.0, 9.0, 180.0, 50.0)
    lines += phase_lines("A", 2, 180, 70.0, 110.0, 420.0, 44.0, 8.0, 200.0, 34.0)
    lines.append("[ab] phase B 3 begins at present 220 (t 100.000 s): APS5_NO_BARRIER_BATCH unset")
    return [line + "\n" for line in lines]


def replayed(passes):
    lines = ["[ab] in-run A/B: phases of 30.0 s from present 1, settle 2.0 s; A: APS5_NO_BARRIER_BATCH set; B: APS5_NO_BARRIER_BATCH unset"]
    lines += [line for part in passes for line in part]
    return [line + "\n" for line in lines]


def begins(kind, index, at, seconds):
    return f"[ab] phase {kind} {index} begins at present {at} (t {seconds:.3f} s): APS5_NO_BARRIER_BATCH {'set' if kind == 'A' else 'unset'}"


def settled(kind, index, at, seconds):
    return f"[ab] phase {kind} {index} settled at present {at} (t {seconds:.3f} s)"


class AbSplitTests(unittest.TestCase):
    def test_the_break_between_two_replay_passes_is_no_frame_time(self):
        lines = replayed([
            [begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0), present(3000.0, 500.0, 4), present(3000.0, 700.0, 4), "[frame-replay] pass 1 ran from 1000.000 to 1041.000"],
            [present(3200.0, 5000.0, 4), present(3200.0, 900.0, 4), begins("B", 1, 12, 64.0), settled("B", 1, 13, 68.0), present(2800.0, 500.0, 4),
             present(2800.0, 600.0, 4), "[frame-replay] pass 2 ran from 1061.000 to 1101.000"],
            [begins("A", 2, 23, 128.0), settled("A", 2, 24, 132.0), "[frame-replay] pass 3 ran from 1125.500 to 1165.000"]])
        result = ab_split.split(lines)
        first, second, _ = result["phases"]
        self.assertAlmostEqual(first["metrics"]["frame ms"], (64.0 - 4.0 - 20.0) / 10 * 1000)
        self.assertAlmostEqual(second["metrics"]["frame ms"], (128.0 - 68.0 - 24.5) / 10 * 1000)
        self.assertAlmostEqual(first["metrics"]["presents/10s"], 2.5)
        self.assertAlmostEqual(first["metrics"]["GPU busy ms/frame"], (3000.0 + 3200.0 + 3200.0) / 3)
        self.assertAlmostEqual(first["metrics"]["GPU idle gaps ms/frame"], (700.0 + 900.0) / 2)

    def test_a_break_while_a_phase_settles_changes_nothing(self):
        lines = replayed([
            [begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0), begins("B", 1, 12, 44.0), "[frame-replay] pass 1 ran from 1000.000 to 1045.000"],
            [settled("B", 1, 13, 70.0), begins("A", 2, 22, 106.0), "[frame-replay] pass 2 ran from 1065.000 to 1110.000"]])
        first, second, _ = ab_split.split(lines)["phases"]
        self.assertAlmostEqual(first["metrics"]["frame ms"], 4000.0)
        self.assertAlmostEqual(second["metrics"]["frame ms"], 4000.0)

    def test_a_break_of_unknown_length_leaves_the_frame_time_out(self):
        lines = replayed([
            [begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0), present(3000.0, 500.0, 4), present(3000.0, 500.0, 4), "[frame-replay] pass 1 ran from 1000.000 to 1041.000"],
            [begins("B", 1, 12, 64.0)]])
        first, _ = ab_split.split(lines)["phases"]
        self.assertNotIn("frame ms", first["metrics"])
        self.assertNotIn("presents/10s", first["metrics"])
        self.assertAlmostEqual(first["metrics"]["GPU busy ms/frame"], 3000.0)

    def test_replay_passes_out_of_order_are_refused(self):
        start = [begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0), "[frame-replay] pass 1 ran from 1000.000 to 1041.000"]
        for line, reason in (("[frame-replay] pass 3 ran from 1061.000 to 1101.000", "replay pass 3 does not follow pass 1"),
                             ("[frame-replay] pass 2 ran from 1040.000 to 1101.000", "replay pass 2 does not follow pass 1")):
            with self.subTest(line=line), self.assertRaisesRegex(ValueError, reason):
                ab_split.split(replayed([start, [line]]))
        with self.assertRaisesRegex(ValueError, "longer than phase A 0"):
            ab_split.split(replayed([start, [begins("B", 1, 12, 64.0), "[frame-replay] pass 2 ran from 1141.000 to 1181.000"]]))

    def test_invalid_replay_pass_times(self):
        for timing in ("1042.000 to 1041.000", "1000.000 to 1041.0oops", "1000.000 to"):
            lines = replayed([[begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0),
                               f"[frame-replay] pass 1 ran from {timing}", begins("B", 1, 12, 64.0),
                               "[frame-replay] pass 2 ran from 1061.000 to 1101.000"]])
            with self.subTest(timing=timing), self.assertRaisesRegex(ValueError, "line 4: .*replay pass"):
                ab_split.split(lines)

    def test_replay_pass_precision(self):
        lines = replayed([[begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0),
                           "[frame-replay] pass 1 ran from 996.000 to 1000.000", begins("B", 1, 3, 32.002),
                           "[frame-replay] pass 2 ran from 1028.001 to 1030.000"]])
        metrics = ab_split.split(lines)["phases"][0]["metrics"]
        self.assertEqual(metrics["frame ms"], 1.0)
        self.assertEqual(metrics["presents/10s"], 10000.0)

    def test_replay_break_consuming_the_phase(self):
        lines = replayed([[begins("A", 0, 1, 0.0), settled("A", 0, 2, 4.0),
                           "[frame-replay] pass 1 ran from 996.000 to 1000.000", begins("B", 1, 3, 32.001),
                           "[frame-replay] pass 2 ran from 1028.001 to 1030.000"]])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "replay.log"
            path.write_text("".join(lines), encoding="utf-8")
            for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                with self.subTest(script=script, flags=flags):
                    run = subprocess.run([sys.executable, Path(ab_split.__file__).with_name(script), path, *flags],
                                         capture_output=True, text=True, timeout=5)
                    self.assertEqual(run.returncode, 2, run.stderr)
                    self.assertEqual(run.stdout, "")
                    self.assertIn("phase A 0", run.stderr)
                    self.assertIn(str(path), run.stderr)

    def test_csv_rendering_preserves_plain_and_spreadsheet_safe_cells(self):
        import ab_split_csv

        result = ab_split.split(log())
        result["config"] = "=1+1"
        result["metrics"][0]["metric"] = "\tmetric"
        result["metrics"][1]["metric"] = "ordinary"

        plain = list(csv.DictReader(io.StringIO(ab_split_csv.render(result))))
        safe = list(csv.DictReader(io.StringIO(ab_split_csv.render(result, spreadsheet_safe=True))))
        self.assertEqual(plain[0]["config"], "=1+1")
        self.assertEqual(plain[0]["metric"], "\tmetric")
        self.assertEqual(plain[1]["metric"], "ordinary")
        self.assertEqual(safe[0]["config"], "\t=1+1")
        self.assertEqual(safe[0]["metric"], "\t\tmetric")
        self.assertEqual(safe[1]["metric"], "ordinary")

    def test_cli_rejects_unmatched_settlement_at_end_of_log(self):
        lines = log() + ["[ab] phase A 3 settled at present 222 (t 102.000 s)\n"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "mismatched-final.log"
            path.write_text("".join(lines), encoding="utf-8")
            for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                with self.subTest(script=script, flags=flags):
                    run = subprocess.run([sys.executable, str(Path(ab_split.__file__).with_name(script)), str(path), *flags],
                                         capture_output=True, text=True, encoding="utf-8", timeout=5)
                    self.assertEqual(run.returncode, 2)
                    self.assertEqual(run.stdout, "")
                    self.assertIn("phase A 3 settled does not match active phase B 3", run.stderr)
                    self.assertNotIn("Traceback", run.stderr)

    def test_cli_rejects_a_report_when_the_native_profile_writer_dropped_chunks(self):
        notice = "[profile-output] dropped 1 chunks because the diagnostic writer fell behind\n"
        partial, separator, _ = gputime(400.0, 40.0, 8.0).partition("by program:")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "profile-loss.log"
            for prefix in ("", partial + separator):
                path.write_text("".join(log()) + prefix + notice, encoding="utf-8")
                for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                    with self.subTest(appended=bool(prefix), script=script, flags=flags):
                        run = subprocess.run([sys.executable, str(Path(ab_split.__file__).with_name(script)), str(path), *flags],
                                             capture_output=True, text=True, encoding="utf-8", timeout=5)
                        self.assertEqual(run.returncode, 2)
                        self.assertEqual(run.stdout, "")
                        self.assertIn("profiling output dropped chunks", run.stderr)

    def test_missing_begin_before_a_future_settlement_is_rejected(self):
        original = log()
        missing = next(index for index, line in enumerate(original) if line.startswith("[ab] phase B 1 begins"))
        settlement = next(index for index, line in enumerate(original) if line.startswith("[ab] phase B 1 settled"))
        for end in (settlement + 1, len(original)):
            lines = original[:missing] + original[missing + 1:end]
            with self.subTest(end=end):
                with self.assertRaisesRegex(ValueError, "phase B 1 settled does not match active phase A 0"):
                    ab_split.split(lines)
                with tempfile.TemporaryDirectory() as directory:
                    path = Path(directory) / "missing-begin.log"
                    path.write_text("".join(lines), encoding="utf-8")
                    for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                        with self.subTest(script=script, flags=flags):
                            run = subprocess.run([sys.executable, str(Path(ab_split.__file__).with_name(script)), str(path), *flags],
                                                 capture_output=True, text=True, encoding="utf-8", timeout=5)
                            self.assertEqual(run.returncode, 2)
                            self.assertEqual(run.stdout, "")
                            self.assertIn("phase B 1 settled does not match active phase A 0", run.stderr)
                            self.assertNotIn("Traceback", run.stderr)

    def test_a_late_settlement_from_an_earlier_phase_is_ignored(self):
        original = log()
        current = next(index for index, line in enumerate(original) if line.startswith("[ab] phase A 2 settled"))
        for marker in ("[ab] phase B 1 settled at present 142 (t 42.000 s)\n",
                       "[ab] phase B 2 settled at present 182 (t 72.000 s)\n"):
            with self.subTest(marker=marker):
                lines = original[:current + 1] + [marker] + original[current + 1:]
                self.assertEqual(ab_split.split(lines), ab_split.split(original))

    def test_noise_uses_only_consecutive_phase_indices(self):
        for indices, expected in (((0, 1, 2), 30.0), ((0, 3, 4), 20.0),
                                  ((0, 1, 4), 40.0), ((0, 3, 6), None),
                                  ((10, 11, 12), 30.0)):
            with self.subTest(indices=indices):
                phases = [{"kind": kind, "index": index}
                          for kind, index in zip(("A", "B", "A"), indices)]
                result = ab_split.noise([100.0, 140.0, 120.0], phases)
                if expected is None:
                    self.assertIsNone(result)
                else:
                    self.assertEqual(result, {"mean": expected, "se": None, "sd": None, "n": 1})

    def test_gaps_leave_phase_means_available_without_a_noise_estimate(self):
        lines = [line.replace("phase B 1 ", "phase B 3 ")
                 .replace("phase A 2 ", "phase A 6 ")
                 .replace("phase B 3 begins at present 220", "phase B 7 begins at present 220")
                 for line in log()]
        result = ab_split.split(lines)
        busy = next(row for row in result["metrics"] if row["metric"] == "GPU busy ms/frame")
        self.assertEqual((busy["a"], busy["b"], busy["change"]), (105.0, 130.0, 25.0))
        self.assertIsNone(busy["noise"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "gaps.log"
            path.write_text("".join(lines), encoding="utf-8")
            for flags in ([], ["--json"]):
                with self.subTest(flags=flags):
                    run = subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), *flags],
                                         capture_output=True, text=True, encoding="utf-8", timeout=5)
                    self.assertEqual(run.returncode, 0, run.stderr)
                    if flags:
                        rows = json.loads(run.stdout)["metrics"]
                        self.assertEqual(rows, result["metrics"])
                        self.assertTrue(all(row["noise"] is None for row in rows))
                    else:
                        self.assertRegex(run.stdout, r"GPU busy ms/frame +105\.00 +130\.00 +\+25\.00 +\+23\.8% +-")
                        self.assertNotIn("(n 1)", run.stdout)

    def test_missing_phase_boundary_omits_unverified_present_rate(self):
        lines = log()
        missing_begin = next(i for i, line in enumerate(lines) if line.startswith("[ab] phase B 1 begins"))
        next_begin = next(i for i, line in enumerate(lines) if line.startswith("[ab] phase A 2 begins"))
        complete = ab_split.split(lines)["phases"]
        incomplete = ab_split.split(lines[:missing_begin] + lines[next_begin:])["phases"]

        self.assertEqual(complete[0]["end_present"], 140)
        self.assertIsNone(incomplete[0]["end_present"])
        self.assertNotIn("presents/10s", incomplete[0]["metrics"])
        self.assertNotIn("frame ms", incomplete[0]["metrics"])
        self.assertEqual(incomplete[0]["metrics"]["GPU busy ms/frame"], complete[0]["metrics"]["GPU busy ms/frame"])
        self.assertEqual(incomplete[1], complete[2])

    def test_concatenated_runs_cannot_mix_phase_statistics(self):
        lines = log() + log()
        with self.assertRaisesRegex(ValueError, "multiple A/B runs"):
            ab_split.split(lines)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "mixed.log"
            path.write_text("".join(lines), encoding="utf-8")
            result = subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), "--json"],
                                    capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("multiple A/B runs", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_concatenated_runs_without_a_second_header_are_refused(self):
        lines = log() + [line for line in log() if not line.startswith("[ab] in-run A/B:")]
        with self.assertRaisesRegex(ValueError, "phase index restarts"):
            ab_split.split(lines)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "headerless.log"
            path.write_text("".join(lines), encoding="utf-8")
            result = subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), "--json"],
                                    capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("phase index restarts", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_partial_capture_starting_at_a_later_phase_is_accepted(self):
        lines = [line for line in log() if not line.startswith("[ab] in-run A/B:")]
        start = next(i for i, line in enumerate(lines) if line.startswith("[ab] phase B 1 begins"))
        result = ab_split.split(lines[start:])
        self.assertEqual([phase["index"] for phase in result["phases"]], [1, 2, 3])

    def test_corrupt_phase_markers_cannot_disappear_from_the_report(self):
        invalid = (
            ("A 0 begins", "C-x 0 begins"),
            ("A 0 begins", "A -1 begins"),
            ("A 0 begins at present 100", "A 0 begins at present -100"),
            ("t 10.000 s)", "t -10.000 s)"),
            ("t 12.000 s)", "t 12.000)"),
            ("t 12.000 s)", "t 12.000 s"),
            ("t 12.000 s)", "t 12.000 s) corrupt"),
            ("A 0 settled at present", "A 0 settling at present"),
            ("B 1 begins at present", "B 1 begins present"),
        )
        original = log()
        for before, after in invalid:
            index = next(i for i, line in enumerate(original) if before in line)
            with self.subTest(after=after):
                lines = original[:]
                lines[index] = lines[index].replace(before, after, 1)
                with self.assertRaisesRegex(ValueError, rf"line {index + 1}: invalid A/B phase marker"):
                    ab_split.split(lines)

    def test_settled_phase_requires_matching_kind_and_index(self):
        lines = [
            "[ab] phase A 0 begins at present 100 (t 10.000 s)\n",
            "[ab] phase B 0 settled at present 102 (t 12.000 s)\n",
        ]

        with self.assertRaisesRegex(ValueError, "phase B 0 settled does not match active phase A 0"):
            ab_split.read_log(lines)

        lines.append(
            "[ab] phase A 0 settled at present 103 (t 13.000 s)\n"
        )

        _, phases = ab_split.read_log(lines)
        self.assertEqual(len(phases), 1)
        self.assertEqual(phases[0]["kind"], "A")
        self.assertEqual(phases[0]["settled"], (103, 13.0))

    def test_notices_after_a_settled_line_do_not_start_a_report_window(self):
        notices = ["[present] the overlay plane is not composited over an HDR10 presentation", "[present] flip 3",
                   "[gputime] disabled", "[draw] pipelined depth 64", "[syncwait] disabled"]
        lines = log()
        settled = next(index for index, line in enumerate(lines) if " settled at " in line)
        noticed = lines[:settled + 1] + [notice + "\n" for notice in notices] + lines[settled + 1:]
        self.assertEqual(ab_split.split(noticed, ["0x1000"], ["staging-in"]), ab_split.split(lines, ["0x1000"], ["staging-in"]))

    def test_phases_count_only_reports_inside_a_settled_phase(self):
        result = ab_split.split(log(), ["0x1000"], ["staging-in"])
        self.assertTrue(result["config"].startswith("[ab] in-run A/B: phases of 30.0 s"))
        self.assertEqual([(phase["kind"], phase["index"], phase["begin_present"], phase["settled_present"], phase["end_present"])
                          for phase in result["phases"]],
                         [("A", 0, 100, 102, 140), ("B", 1, 140, 142, 180), ("A", 2, 180, 182, 220), ("B", 3, 220, None, None)])
        self.assertEqual(result["phases"][0]["clean_reports"], {"present": 2, "gputime": 2, "draw": 2, "syncwait": 2})
        self.assertEqual(result["phases"][3]["clean_reports"], {"present": 0, "gputime": 0, "draw": 0, "syncwait": 0})
        first = result["phases"][0]["metrics"]
        self.assertAlmostEqual(first["presents/10s"], 38 / 28 * 10)
        self.assertAlmostEqual(first["frame ms"], 28 / 38 * 1000)
        self.assertAlmostEqual(first["GPU busy ms/frame"], 100.0)
        self.assertAlmostEqual(first["GPU idle gaps ms/frame"], 50.0)
        self.assertAlmostEqual(first["gputime ms/present"], 10.0)
        self.assertAlmostEqual(first["0x1000 ms/present"], 1.0)
        self.assertAlmostEqual(first["staging-in ms/present"], 0.2)
        self.assertAlmostEqual(first["committer us/commit"], 200.0)
        self.assertAlmostEqual(first["room wait us/draw"], 2.0)
        self.assertAlmostEqual(first["drain ms/report"], 6.0)
        self.assertAlmostEqual(first["syncwait GPU ms/report"], 40.0)

    def test_b_is_compared_with_its_neighbouring_a_phases(self):
        rows = {row["metric"]: row for row in ab_split.split(log())["metrics"]}
        busy = rows["GPU busy ms/frame"]
        self.assertAlmostEqual(busy["a"], 105.0)
        self.assertAlmostEqual(busy["b"], 130.0)
        self.assertAlmostEqual(busy["change"], 25.0)
        self.assertAlmostEqual(busy["change_pct"], 25 / 105 * 100)
        self.assertEqual(busy["noise"], {"mean": 25.0, "se": None, "sd": None, "n": 1})
        self.assertAlmostEqual(rows["syncwait GPU ms/report"]["noise"]["mean"], 60.0 - 42.0)

    def test_classes_are_read_without_their_per_present_figures(self):
        row = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0))
        self.assertEqual(row["classes"], {"staging-in": 8.0, "present-blit": 4.0})
        self.assertEqual(row["programs"], {"0x1000": 40.0, "0x2000": 5.0})

    def test_sampled_line_counts_only_its_sampled_presents(self):
        text = gputime(400.0, 40.0, 8.0, presents=3).replace(
            "outside every range;", "outside every range; sampled 1 present in 16, unsampled batch 1800 ms in 37 presents;")
        row = ab_split.parse_report("gputime", text)
        self.assertEqual((row["total"], row["presents"]), (400.0, 3))
        self.assertEqual(row["classes"], {"staging-in": 8.0, "present-blit": 4.0})

    def test_draw_variants_are_not_summed_into_program_keys(self):
        row = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0).replace("0x2000 x4 5ms", "0x2000 x4 5ms draw 0x3000 x3 30ms"))
        self.assertEqual(row["programs"], {"0x1000": 40.0, "0x2000": 5.0})
        row = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0).replace("0x2000 x4 5ms", "draw 0x2000 x3 30ms 0x2000 x4 5ms"))
        self.assertEqual(row["programs"], {"0x1000": 40.0, "0x2000": 5.0})

    def test_drawset_ids_are_not_program_keys(self):
        text = gputime(400.0, 40.0, 8.0).replace(
            "0x2000 x4 5ms", "drawset 0x1000 x3 30ms drawset 0x3000 x4 5ms 0x2000 x4 5ms")
        row = ab_split.parse_report("gputime", text)
        self.assertEqual(row["programs"], {"0x1000": 40.0, "0x2000": 5.0})
        self.assertEqual(row["total"], 400.0)
        self.assertEqual(row["classes"], {"staging-in": 8.0, "present-blit": 4.0})

    def test_program_metrics_leave_out_drawset_time(self):
        lines = [line.replace("0x2000 x4 5ms", "0x2000 x4 5ms drawset 0x1000 x9 90ms") for line in log()]
        result = ab_split.split(lines, ["0x1000"])
        self.assertAlmostEqual(result["phases"][0]["metrics"]["0x1000 ms/present"], 1.0)

    def test_drawsets_occupy_top_twelve_slots(self):
        for count in (1, 6, 12):
            with self.subTest(drawsets=count):
                entries = [f"drawset 0x{index:x} x1 1ms" for index in range(1, count + 1)]
                entries += [f"0x{index:x} x1 1ms" for index in range(count + 1, 13)]
                text = gputime(400.0, 40.0, 8.0)
                text = text.split("by program:")[0] + "by program: " + " ".join(entries) + "; by class:"
                row = ab_split.parse_report("gputime", text)
                self.assertTrue(row["programs_truncated"])
                self.assertEqual(set(row["programs"]), {f"0x{index:x}" for index in range(count + 1, 13)})
                phase = {"settled": None, "end": None, "reports": {name: [] for name, _ in ab_split.KINDS}}
                phase["reports"]["gputime"] = [row]
                self.assertNotIn("0xff ms/present", ab_split.metrics(phase, ["0xff"], []))

    def test_program_metrics_leave_out_draw_variant_time(self):
        lines = [line.replace("0x2000 x4 5ms", "0x2000 x4 5ms draw 0x1000 x9 90ms") for line in log()]
        result = ab_split.split(lines, ["0x1000"])
        self.assertAlmostEqual(result["phases"][0]["metrics"]["0x1000 ms/present"], 1.0)

    def test_dropped_presents_count_as_frames(self):
        row = ab_split.parse_report("present", present(90.0, 10.0, presents=30, dropped=10))
        self.assertEqual(row, {"frames": 40, "busy": 90.0, "gaps": 10.0})

    def test_missing_completion_records_only_refuse_counted_present_reports(self):
        lines = log()
        early = next(i for i, line in enumerate(lines) if line.startswith("[present]"))
        lines[early] = lines[early].replace("0 batches without", "2 batches without")
        self.assertTrue(ab_split.split(lines)["metrics"])
        settled = next(i for i, line in enumerate(lines) if line.startswith("[ab] phase B 1 settled"))
        counted = [i for i in range(settled, len(lines)) if lines[i].startswith("[present]")][1]
        lines[counted] = lines[counted].replace("0 batches without", "2 batches without")
        with self.assertRaisesRegex(ValueError, "completion records"):
            ab_split.split(lines)

    def test_dropped_gpu_ranges_in_a_counted_report_refuse_the_comparison(self):
        lines = log()
        index = next(i for i, line in enumerate(lines) if line.startswith("[ab] phase B 1 settled"))
        index = next(i for i in range(index, len(lines)) if lines[i].startswith("[gputime]"))
        index = next(i for i in range(index + 1, len(lines)) if lines[i].startswith("[gputime]"))
        lines[index] = lines[index].replace("0 ranges dropped", "3 ranges dropped")
        with self.assertRaisesRegex(ValueError, "GPU timing ranges were dropped"):
            ab_split.split(lines, ["0x1000"], ["staging-in"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "dropped.log"
            path.write_text("".join(lines), encoding="utf-8")
            for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                with self.subTest(script=script, flags=flags):
                    run = subprocess.run([sys.executable, str(Path(ab_split.__file__).with_name(script)), str(path), *flags],
                                         capture_output=True, text=True, encoding="utf-8", timeout=5)
                    self.assertNotEqual(run.returncode, 0)
                    self.assertEqual(run.stdout, "")
                    self.assertIn("GPU timing ranges were dropped", run.stderr)
                    self.assertNotIn("Traceback", run.stderr)

    def test_dropped_gpu_ranges_outside_counted_reports_are_ignored(self):
        lines = log()
        index = next(i for i, line in enumerate(lines) if line.startswith("[gputime]"))
        lines[index] = lines[index].replace("0 ranges dropped", "3 ranges dropped")
        self.assertTrue(ab_split.split(lines)["metrics"])

    def test_unrecognised_reports_are_skipped(self):
        self.assertIsNone(ab_split.parse_report("gputime", "[gputime] disabled"))
        self.assertIsNone(ab_split.parse_report("draw", "[draw] pipelined depth 64"))
        self.assertIsNone(ab_split.parse_report("present", "[present] flip 3"))

    def test_missing_program_in_a_full_top_twelve_is_not_treated_as_zero(self):
        full = " ".join(f"0x{index:x} x1 1ms" for index in range(1, 13))
        line = gputime(400.0, 40.0, 8.0)
        line = line.split("by program:")[0] + "by program: " + full + "; by class:"
        truncated = ab_split.parse_report("gputime", line)
        short = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0))
        phase = {"settled": None, "end": None, "reports": {name: [] for name, _ in ab_split.KINDS}}
        phase["reports"]["gputime"] = [short, truncated]
        metrics = ab_split.metrics(phase, ["0x1000", "0x1", "0xff"], [])
        self.assertNotIn("0x1000 ms/present", metrics)
        self.assertNotIn("0xff ms/present", metrics)
        self.assertAlmostEqual(metrics["0x1 ms/present"], 1.0 / 80)
        phase["reports"]["gputime"] = [short]
        self.assertEqual(ab_split.metrics(phase, ["0xff"], [])["0xff ms/present"], 0)

    def test_draw_entries_occupy_top_twelve_slots(self):
        short = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0))
        for draws in (1, 6, 12):
            entries = [f"draw 0x{index:x} x1 1ms" for index in range(1, draws + 1)]
            entries += [f"0x{index:x} x1 1ms" for index in range(draws + 1, 13)]
            line = gputime(400.0, 40.0, 8.0)
            line = line.split("by program:")[0] + "by program: " + " ".join(entries) + "; by class:" + line.split("; by class:")[1]
            report = ab_split.parse_report("gputime", line)
            self.assertTrue(report["programs_truncated"])
            phase = {"settled": None, "end": None, "reports": {name: [] for name, _ in ab_split.KINDS}}
            phase["reports"]["gputime"] = [short, report]
            self.assertNotIn("0xff ms/present", ab_split.metrics(phase, ["0xff"], []))

    def test_weighted_mean_uses_row_weights_and_is_none_without_weight(self):
        rows = [{"value": 2.0, "weight": 1.0}, {"value": 8.0, "weight": 3.0}]
        self.assertAlmostEqual(ab_split.weighted(rows, "value", "weight"), 6.5)
        self.assertIsNone(ab_split.weighted([{"value": 5.0, "weight": 0.0}], "value", "weight"))
        self.assertIsNone(ab_split.weighted([], "value", "weight"))

    def test_a_log_without_phases_is_refused(self):
        with self.assertRaisesRegex(ValueError, "no \\[ab\\] phase lines"):
            ab_split.split([present(1.0, 1.0) + "\n"])

    def test_command_line_accepts_utf8_bom(self):
        lines = log()[1:]
        first_phase = next(index for index, line in enumerate(lines) if line.startswith("[ab] phase"))
        with tempfile.TemporaryDirectory() as directory:
            plain = Path(directory) / "plain.log"
            bom = Path(directory) / "bom.log"
            for source in (lines, lines[first_phase:]):
                plain.write_text("".join(source), encoding="utf-8")
                bom.write_text("".join(source), encoding="utf-8-sig")
                for flags in ([], ["--json"]):
                    with self.subTest(configuration=source is lines, flags=flags):
                        runs = [subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), *flags],
                                               capture_output=True, text=True, encoding="utf-8", timeout=10)
                                for path in (plain, bom)]
                        for run in runs:
                            self.assertEqual(run.returncode, 0, run.stderr)
                        self.assertEqual(runs[1].stdout, runs[0].stdout)

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "run.err.log"
            path.write_text("".join(log()), encoding="utf-8")
            run = lambda *args: subprocess.run([sys.executable, str(Path(ab_split.__file__)), *args], capture_output=True, text=True,
                                               encoding="utf-8", timeout=10, env=dict(os.environ, PYTHONIOENCODING="ascii"))
            text = run(str(path), "--program", "0x01000")
            self.assertEqual(text.returncode, 0, text.stderr)
            self.assertIn("0x1000 ms/present", text.stdout)
            self.assertRegex(text.stdout, r"GPU busy ms/frame +105\.00 +130\.00 +\+25\.00 +\+23\.8% +\+25\.00 \(n 1\)")
            self.assertIn("unfinished", text.stdout)
            data = json.loads(run(str(path), "--json").stdout)
            self.assertEqual(len(data["phases"]), 4)
            diagnostic = json.loads(run(str(path), "--program", "0x01000", "--program-diagnostics", "--json").stdout)
            self.assertEqual(diagnostic["program_diagnostics"][0]["program"], "0x1000")
            self.assertEqual(run(str(path), "--program-diagnostics").returncode, 2)
            self.assertEqual(run(str(path), "--program", "1000").returncode, 2)
            empty = Path(directory) / "empty.log"
            empty.write_text("[gpu] nothing\n", encoding="utf-8")
            failed = run(str(empty))
            self.assertEqual(failed.returncode, 2)
            self.assertIn("FAIL: no [ab] phase lines", failed.stderr)


    def test_nonfinite_inputs_and_overflowing_statistics_fail_without_json(self):
        huge = "9" * 400
        for kind, line in (("present", f"[present] 1 presents ({huge} dropped GPU busy 1 ms idle gaps 1 ms"),
                           ("gputime", f"[gputime] 1 ms of GPU time; 1 presents; by program: 0x1 x1 {huge}ms; by class:"),
                           ("gputime", f"[gputime] 1 ms of GPU time; 1 presents; by program: 0x1 x1 1ms; by class: color x1 {huge}ms 1MiB (per present"),
                           ("draw", f"[draw] pipelined: 1 commits at 1 us each; 1 enqueued behind waiting 1 us per draw for room; drains: a 1 ({huge} ms)"),
                           ("syncwait", f"[syncwait] (x): a 1/{huge}ms")):
            with self.subTest(kind=kind), self.assertRaisesRegex(ValueError, "non-finite"):
                ab_split.parse_report(kind, line)
        phase = lambda k, i: f"[ab] phase {k} {i} settled at present {i * 10 + 1} (t {i * 10 + 1} s)"
        lines = []
        for k, i, busy in (("A", 0, "1"), ("B", 1, "9" * 308), ("A", 2, "1"), ("B", 3, "1")):
            lines += [f"[ab] phase {k} {i} begins at present {i * 10} (t {i * 10} s)", phase(k, i),
                      "[present] 1 presents (0 dropped GPU busy 1 ms idle gaps 1 ms", f"[present] 1 presents (0 dropped GPU busy {busy} ms idle gaps 1 ms"]
        with self.assertRaises(ValueError):
            ab_split.split(lines)
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "invalid.log"
            log.write_text("\n".join(lines), encoding="utf-8")
            result = subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(log), "--json"], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertNotIn("Traceback", result.stderr)


    def test_finite_input_weights_cannot_overflow_into_a_zero_metric(self):
        for value in (1.0, 1e-300):
            rows = [{"weight": 9e307, "value": value}] * 3
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, "non-finite"):
                ab_split.weighted(rows, "value", "weight")

    def test_overflowing_change_percentage_fails(self):
        lines = []
        for k, i, busy in (("A", 0, "0." + "0" * 300 + "1"), ("B", 1, "1" + "0" * 300)):
            lines += [f"[ab] phase {k} {i} begins at present {i * 10} (t {i * 10} s)", f"[ab] phase {k} {i} settled at present {i * 10 + 1} (t {i * 10 + 1} s)",
                      "[present] 1 presents (0 dropped GPU busy 1 ms idle gaps 1 ms", f"[present] 1 presents (0 dropped GPU busy {busy} ms idle gaps 1 ms"]
        with self.assertRaisesRegex(ValueError, "non-finite"):
            ab_split.split(lines)

    def test_invalid_phase_chronology_is_rejected(self):
        begin = "[ab] phase A 0 begins at present 100 (t 10 s)"
        settle = "[ab] phase A 0 settled at present 110 (t 12 s)"
        for next_marker in ("[ab] phase B 1 begins at present 105 (t 40 s)",
                            "[ab] phase B 1 begins at present 120 (t 11 s)",
                            "[ab] phase A 0 settled at present 120 (t 20 s)"):
            with self.subTest(marker=next_marker), self.assertRaises(ValueError):
                ab_split.read_log([begin, settle, next_marker])
        with self.assertRaises(ValueError):
            ab_split.read_log([begin, "[ab] phase B 1 begins at present 90 (t 20 s)"])
        cases = (
            [
                "[ab] phase A 0 begins at present 100 (t 10.000 s)",
                "[ab] phase A 0 settled at present 90 (t 11.000 s)",
            ],
            [
                "[ab] phase A 0 begins at present 100 (t 10.000 s)",
                "[ab] phase A 0 settled at present 110 (t 9.000 s)",
            ],
        )

        for lines in cases:
            with self.subTest(lines=lines), self.assertRaises(ValueError):
                ab_split.read_log(lines)

    def test_mismatched_settlement_cannot_silently_change_phase_means(self):
        for replacement in ("phase B 0 settled", "phase A 7 settled"):
            with self.subTest(replacement=replacement):
                lines = [line.replace("phase A 0 settled", replacement) for line in log()]
                with self.assertRaisesRegex(ValueError, "settled does not match active phase"):
                    ab_split.split(lines)
                with tempfile.TemporaryDirectory() as directory:
                    path = Path(directory) / "mismatched.log"
                    path.write_text("".join(lines), encoding="utf-8")
                    for script, flags in (("ab_split.py", []), ("ab_split.py", ["--json"]), ("ab_split_csv.py", [])):
                        run = subprocess.run([sys.executable, str(Path(ab_split.__file__).with_name(script)), str(path), *flags],
                                             capture_output=True, text=True, encoding="utf-8", timeout=5)
                        self.assertEqual(run.returncode, 2)
                        self.assertEqual(run.stdout, "")
                        self.assertIn("settled does not match active phase", run.stderr)
                        self.assertNotIn("Traceback", run.stderr)

    def test_program_diagnostics_distinguish_truncated_and_complete_rankings(self):
        full = " ".join(f"0x{index:x} x1 1ms" for index in range(1, 13))
        line = gputime(400.0, 40.0, 8.0)
        truncated = ab_split.parse_report("gputime", line.split("by program:")[0] + "by program: " + full + "; by class:")
        short = ab_split.parse_report("gputime", gputime(400.0, 40.0, 8.0))
        phase = {"index": 7, "reports": {name: [] for name, _ in ab_split.KINDS}}
        phase["reports"]["gputime"] = [truncated]
        missing = ab_split.program_diagnostic(phase, "0x000ff")
        self.assertEqual(missing, {"phase_index": 7, "program": "0xff", "value": None,
                                   "truncated": True, "status": "truncated_ranking"})
        phase["reports"]["gputime"] = [short]
        absent = ab_split.program_diagnostic(phase, "0x000ff")
        self.assertEqual(absent, {"phase_index": 7, "program": "0xff", "value": 0.0,
                                  "truncated": False, "status": "absent_from_complete_ranking"})

    def test_program_diagnostics_identify_no_reports_and_zero_present_samples(self):
        phase = {"index": 3, "reports": {name: [] for name, _ in ab_split.KINDS}}
        self.assertEqual(ab_split.program_diagnostic(phase, "0x1")["status"], "no_clean_reports")
        phase["reports"]["gputime"] = [ab_split.parse_report("gputime", gputime(0.0, 0.0, 0.0, presents=0))]
        self.assertEqual(ab_split.program_diagnostic(phase, "0x1")["status"], "zero_sampled_presents")

    def test_program_diagnostics_are_opt_in_for_json_and_text(self):
        plain = ab_split.split(log(), ["0x1000"])
        self.assertNotIn("program_diagnostics", plain)
        result = ab_split.split(log(), ["0x01000"], include_program_diagnostics=True)
        self.assertEqual(result["program_diagnostics"][0]["program"], "0x1000")
        self.assertIn("Requested GPU program measurements:", ab_split.text_report(result))

class FiniteHelperTests(unittest.TestCase):
    def test_finite_returns_finite_values_unchanged(self):
        self.assertEqual(ab_split.finite({"a": [1.5, 2.0], "b": (3,)}), {"a": [1.5, 2.0], "b": (3,)})

    def test_finite_refuses_non_finite_values_inside_containers(self):
        with self.assertRaisesRegex(ValueError, "non-finite"):
            ab_split.finite({"a": [1.0, float("inf")]})
        with self.assertRaisesRegex(ValueError, "non-finite"):
            ab_split.finite((float("nan"),))

    def test_finite_sum_adds_finite_values_and_refuses_an_overflowing_total(self):
        self.assertEqual(ab_split.finite_sum([1.5, 2.5]), 4.0)
        with self.assertRaisesRegex(ValueError, "non-finite"):
            ab_split.finite_sum([1e308, 1e308])

    def test_number_returns_the_first_captured_float(self):
        self.assertEqual(ab_split.number(r"busy ([\d.]+) ms", "busy 12.5 ms, busy 3 ms"), 12.5)

    def test_number_returns_none_when_the_pattern_is_absent(self):
        self.assertIsNone(ab_split.number(r"busy ([\d.]+) ms", "idle only"))


class ProgramKeyTests(unittest.TestCase):
    def test_program_key_lowercases_and_strips_leading_zeros(self):
        self.assertEqual(ab_split.program_key("0x1000"), "0x1000")
        self.assertEqual(ab_split.program_key("0xABC"), "0xabc")
        self.assertEqual(ab_split.program_key("0X00ABC"), "0xabc")
        self.assertEqual(ab_split.program_key("0x0000"), "0x0")

    def test_program_key_refuses_a_value_without_the_hex_prefix(self):
        with self.assertRaises(argparse.ArgumentTypeError):
            ab_split.program_key("1000")
class TextReportTests(unittest.TestCase):
    def result(self, config="[ab] cfg", rate=5.0, rows=None):
        phase = {"kind": "A", "index": 1, "begin_present": 10, "settled_present": None, "end_present": 20,
                 "clean_reports": {"present": 1, "gputime": 2, "draw": 3, "syncwait": 4},
                 "metrics": {"presents/10s": rate}}
        return {"config": config, "phases": [phase], "metrics": rows or []}

    def test_text_report_prints_the_phase_row_with_counts_and_rate(self):
        lines = ab_split.text_report(self.result()).split("\n")
        phase_line = next(line for line in lines if line.startswith("A 1"))
        self.assertIn("10 /       - /      20", phase_line)
        self.assertIn("1/2/3/4", phase_line)
        self.assertTrue(phase_line.endswith("5.00"))

    def test_text_report_formats_a_metric_row_without_noise(self):
        lines = ab_split.text_report(self.result(rows=[{"metric": "m", "a": 1.0, "b": 2.0, "change": 1.0,
                                                        "change_pct": 100.0, "noise": None}])).split("\n")
        metric_line = next(line for line in lines if line.startswith("m "))
        self.assertIn("+1.00", metric_line)
        self.assertIn("+100.0%", metric_line)
        self.assertTrue(metric_line.endswith("-"))

    def test_text_report_names_a_missing_configuration_and_unfinished_phases(self):
        text = ab_split.text_report(self.result(config=None, rate=None))
        self.assertTrue(text.startswith("[ab] configuration line missing"))
        self.assertIn("unfinished", text)
class ReadLogRefusalTests(unittest.TestCase):
    def test_encoding_check_and_log_read_use_the_same_open_stream(self):
        first = io.BufferedReader(io.BytesIO(b"\xef\xbb\xbf[ab] original\n"))
        with patch.object(Path, "open", side_effect=[first, io.StringIO("[ab] replacement\n")]) as opened:
            with ab_split.open_log("run.log") as stream:
                self.assertEqual(stream.read(), "[ab] original\n")
        opened.assert_called_once_with("rb")
        self.assertTrue(first.closed)

    def test_read_log_refuses_two_runs_in_one_log(self):
        with self.assertRaisesRegex(ValueError, 'multiple A/B runs in one log'):
            ab_split.read_log(['[ab] in-run A/B: first', '[ab] in-run A/B: second'])



DRIFT = 2.0


def plan_log(names, rotate, cycles, effects):
    count = len(names)
    header = "[ab] in-run A/B: phases of 30.0 s from present 100, settle 2.0 s"
    if rotate:
        header += f", the arm order rotates by one at every cycle of {count} phases"
    header += "".join(f"; {name}: APS5_NO_BARRIER_BATCH {'set' if name == 'A' else 'unset'}" for name in names)
    lines = ["[gpu] startup", header]
    for index in range(count * cycles):
        arm = names[(index + (index // count if rotate else 0)) % count]
        busy = 100.0 + DRIFT * index + effects.get(arm, 0.0)
        lines += phase_lines(arm, index, 100 + 40 * index, 10.0 + 30 * index, busy, 400.0, 40.0, 8.0, 200.0, 30.0)
    return [line + "\n" for line in lines]


def busy_rows(names, rotate, cycles, effects):
    result = ab_split.split(plan_log(names, rotate, cycles, effects))
    return result, {row["metric"]: row for row in result["metrics"] if row["metric"].startswith("GPU busy ms/frame")}


class AbRotationTests(unittest.TestCase):
    def test_header_gives_the_cycle_length(self):
        self.assertIsNone(ab_split.cycle_length(None))
        self.assertIsNone(ab_split.cycle_length(plan_log(["A", "B"], False, 1, {})[1]))
        self.assertEqual(ab_split.cycle_length(plan_log(["A", "B"], True, 1, {})[1]), 2)
        self.assertEqual(ab_split.cycle_length(plan_log(["A", "X", "Y"], False, 1, {})[1]), 3)
        self.assertEqual(ab_split.cycle_length(plan_log(["A", "X", "Y"], True, 1, {})[1]), 3)
        self.assertEqual(ab_split.cycle_length(plan_log(["A", "X", "A", "Y", "X"], False, 1, {})[1]), 5)

    def test_arm_names_the_driver_prints_are_readable_and_others_are_refused(self):
        names = ["A", "APS5_NO_GUARD_SPANS+APS5_NO_OWNED_DRAW_INPUTS", "X_1"]
        self.assertEqual(ab_split.cycle_length(plan_log(names, False, 1, {})[1]), 3)
        result = ab_split.split(plan_log(names, False, 2, {}))
        self.assertEqual([phase["kind"] for phase in result["phases"]][:3], names)
        lines = [line.replace("phase B ", "phase X-Y ") for line in plan_log(["A", "B"], False, 1, {})]
        with self.assertRaisesRegex(ValueError, "invalid A/B phase marker"):
            ab_split.read_log(lines)

    def test_two_arms_without_rotation_pair_each_b_with_both_neighbours(self):
        result, rows = busy_rows(["A", "B"], False, 3, {"B": 10.0})
        self.assertEqual([phase["kind"] for phase in result["phases"]], ["A", "B", "A", "B", "A", "B"])
        busy = rows["GPU busy ms/frame"]
        self.assertAlmostEqual(busy["change"], 10.0 + DRIFT)
        self.assertAlmostEqual(busy["noise"]["mean"], 10.0 + DRIFT / 3)
        self.assertEqual(busy["noise"]["n"], 3)
        self.assertNotIn("arm", busy)

    def test_two_arms_with_rotation_pair_each_cycle_and_cancel_the_drift(self):
        result, rows = busy_rows(["A", "B"], True, 4, {"B": 10.0})
        self.assertEqual([phase["kind"] for phase in result["phases"]], ["A", "B", "B", "A", "A", "B", "B", "A"])
        busy = rows["GPU busy ms/frame"]
        self.assertAlmostEqual(busy["change"], 10.0)
        self.assertAlmostEqual(busy["noise"]["mean"], 10.0)
        self.assertEqual(busy["noise"]["n"], 4)
        self.assertNotIn("arm", busy)

    def test_unmarked_log_diagnostic_names_the_run(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "cold run-\u00e9.log"
            path.write_text("[present] ordinary run", encoding="utf-8")
            for flags in ([], ["--json"]):
                result = subprocess.run([sys.executable, ab_split.__file__, path, *flags],
                                        env={**os.environ, "PYTHONIOENCODING": "utf-8"},
                                        capture_output=True, encoding="utf-8", timeout=10)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn("FAIL: no [ab] phase lines", result.stderr)
                self.assertIn(path.name, result.stderr)
                self.assertNotIn("Traceback", result.stderr)


    def test_cli_names_the_only_non_default_arm(self):
        rotated = plan_log(["A", "X"], True, 2, {"X": 10.0})
        partial = plan_log(["A", "B", "X"], False, 1, {"B": 10.0})
        partial = partial[:next(index for index, line in enumerate(partial)
                                if line.startswith("[ab] phase X "))]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "run.log"
            for lines, arm in ((rotated, "X"), (partial, "B")):
                with self.subTest(arm=arm):
                    path.write_text("".join(lines), encoding="utf-8")
                    command = [sys.executable, ab_split.__file__, str(path)]
                    completed = subprocess.run([*command, "--json"], capture_output=True, text=True, check=True)
                    rows = json.loads(completed.stdout)["metrics"]
                    busy, = (row for row in rows if row["metric"].startswith("GPU busy ms/frame"))
                    self.assertEqual(busy["metric"], f"GPU busy ms/frame [{arm}]")
                    self.assertEqual(busy["arm"], arm)
                    rendered = subprocess.run(command, capture_output=True, text=True, check=True)
                    self.assertIn(f"GPU busy ms/frame [{arm}]", rendered.stdout)
                    csv_tool = Path(ab_split.__file__).with_name("ab_split_csv.py")
                    csv_result = subprocess.run([sys.executable, csv_tool, path], capture_output=True, text=True, check=True)
                    self.assertIn(f"GPU busy ms/frame [{arm}]", csv_result.stdout)

    def test_two_arms_with_rotation_pair_b_only_with_the_a_of_its_cycle(self):
        phases = [{"kind": kind, "index": index} for index, kind in enumerate("ABBAABBA")]
        values = [0.0, 11.0, 20.0, 3.0, 4.0, 15.0, 24.0, 7.0]
        result = ab_split.noise(values, phases, "B", 2)
        self.assertEqual(result["n"], 4)
        self.assertAlmostEqual(result["mean"], ((11.0 - 0.0) + (20.0 - 3.0) + (15.0 - 4.0) + (24.0 - 7.0)) / 4)

    def test_three_arms_without_rotation_keep_the_drift_in_the_pairing(self):
        result, rows = busy_rows(["A", "X", "Y"], False, 3, {"X": 10.0, "Y": -5.0})
        self.assertEqual([phase["kind"] for phase in result["phases"]], list("AXYAXYAXY"))
        self.assertEqual(sorted(rows), ["GPU busy ms/frame [X]", "GPU busy ms/frame [Y]"])
        self.assertEqual({row["arm"] for row in rows.values()}, {"X", "Y"})
        self.assertAlmostEqual(rows["GPU busy ms/frame [X]"]["noise"]["mean"], 10.0 + DRIFT)
        self.assertAlmostEqual(rows["GPU busy ms/frame [Y]"]["noise"]["mean"], -5.0 + 2 * DRIFT)
        self.assertEqual(rows["GPU busy ms/frame [X]"]["noise"]["n"], 3)

    def test_three_arms_with_rotation_cancel_the_drift(self):
        result, rows = busy_rows(["A", "X", "Y"], True, 3, {"X": 10.0, "Y": -5.0})
        self.assertEqual([phase["kind"] for phase in result["phases"]], list("AXYXYAYAX"))
        x, y = rows["GPU busy ms/frame [X]"], rows["GPU busy ms/frame [Y]"]
        self.assertAlmostEqual(x["noise"]["mean"], 10.0)
        self.assertAlmostEqual(y["noise"]["mean"], -5.0)
        self.assertAlmostEqual(x["change"], 10.0)
        self.assertAlmostEqual(y["change"], -5.0)
        self.assertEqual((x["noise"]["n"], y["noise"]["n"]), (3, 3))

    def test_each_cycle_begins_with_the_arm_of_its_number(self):
        result, _ = busy_rows(["A", "X", "Y"], True, 6, {})
        first = [phase["kind"] for phase in result["phases"][::3]]
        self.assertEqual(first, ["A", "X", "Y", "A", "X", "Y"])

    def test_a_repeated_arm_in_a_cycle_is_averaged(self):
        result, rows = busy_rows(["A", "X", "A", "Y", "X"], False, 2, {"X": 10.0, "Y": 7.0})
        self.assertEqual(len(result["phases"]), 10)
        x = rows["GPU busy ms/frame [X]"]
        self.assertEqual(x["noise"]["n"], 4)
        self.assertAlmostEqual(x["noise"]["mean"], 10.0 + 1.5 * DRIFT)
        y = rows["GPU busy ms/frame [Y]"]
        self.assertEqual(y["noise"]["n"], 2)
        self.assertAlmostEqual(y["noise"]["mean"], 7.0 + 2.0 * DRIFT)

    def test_text_names_the_arm_and_the_pairing(self):
        result, _ = busy_rows(["A", "X", "Y"], True, 3, {"X": 10.0})
        text = ab_split.text_report(result)
        self.assertIn("the arm order rotates by one at every cycle of 3 phases", text)
        self.assertIn("candidate-A", text)
        self.assertIn("candidate/A-1", text)
        self.assertIn("arm vs A of its cycle", text)
        self.assertIn("GPU busy ms/frame [X]", text)
        two, _ = busy_rows(["A", "B"], False, 2, {})
        two_text = ab_split.text_report(two)
        self.assertIn("B-A", two_text)
        self.assertIn("B vs neighbouring A", two_text)
        multi, _ = busy_rows(["A", "X", "Y"], False, 3, {"X": 10.0})
        multi_text = ab_split.text_report(multi)
        self.assertIn("candidate-A", multi_text)
        self.assertIn("arm vs A of its cycle", multi_text)

    def test_log_without_a_header_pairs_the_neighbours(self):
        lines = [line for line in plan_log(["A", "B"], True, 2, {"B": 10.0}) if not line.startswith("[ab] in-run A/B:")]
        rows = {row["metric"]: row for row in ab_split.split(lines)["metrics"]}
        self.assertEqual(rows["GPU busy ms/frame"]["noise"]["n"], 2)

class SampleCountTests(unittest.TestCase):
    def test_metric_counts_use_independent_means_and_paired_noise_samples(self):
        lines = log()
        lines = [line.replace("[ab] phase A 2 begins", "[ab] phase A 4 begins") for line in lines]
        lines = [line.replace("[ab] phase A 2 settled", "[ab] phase A 4 settled") for line in lines]
        lines = [line.replace("[ab] phase B 3 begins", "[ab] phase B 5 begins") for line in lines]
        result = ab_split.split(lines, ["0x1000"], include_sample_counts=True)
        row = next(row for row in result["metrics"] if row["metric"] == "0x1000 ms/present")
        self.assertEqual(row["sample_counts"], {"baseline": 2, "candidate": 1, "paired_differences": 1})
        self.assertIn("n A/B/paired", ab_split.text_report(result))

        removed = []
        in_a4 = False
        for line in lines:
            if line.startswith("[ab] phase A 4 begins"):
                in_a4 = True
            elif line.startswith("[ab] phase B 5 begins"):
                in_a4 = False
            removed.append(gputime(0.0, 0.0, 0.0, presents=0) + "\n" if in_a4 and line.startswith("[gputime]") else line)
        result = ab_split.split(removed, ["0x1000"], include_sample_counts=True)
        row = next(row for row in result["metrics"] if row["metric"] == "0x1000 ms/present")
        self.assertEqual(row["sample_counts"]["baseline"], 1)

    def test_sample_counts_are_opt_in_on_cli_json_and_text(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "run.log"
            path.write_text("".join(log()), encoding="utf-8")
            run = lambda *args: subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), *args],
                                               capture_output=True, text=True, encoding="utf-8", timeout=10)
            default = json.loads(run("--program", "0x1000", "--json").stdout)
            self.assertNotIn("sample_counts", default["metrics"][0])
            data = json.loads(run("--program", "0x1000", "--sample-counts", "--json").stdout)
            self.assertEqual(data["metrics"][0]["sample_counts"]["paired_differences"], 1)
            text = run("--sample-counts")
            self.assertEqual(text.returncode, 0, text.stderr)
            self.assertIn("n A/B/paired", text.stdout)


class ClosedOutputPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "capture.txt"
            path.write_text("".join(log()), encoding="utf-8")
            for flags in ([], ["--json"]):
                with self.subTest(flags=flags):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        completed = subprocess.run([sys.executable, str(Path(ab_split.__file__)), str(path), *flags],
                                                   stdout=write_fd, stderr=subprocess.PIPE)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(completed.returncode, 0, completed.stderr)
                    self.assertEqual(completed.stderr, b"")


if __name__ == "__main__":
    unittest.main()
