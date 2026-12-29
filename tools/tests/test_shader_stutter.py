import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import shader_stutter as subject


from trace_digest import Trace


class StutterTests(unittest.TestCase):
    def trace(self):
        return Trace([dict(ph="i", name="present", ts=t, args=dict(present=i))
                      for i, t in enumerate([0, 20000, 40000])] + [
                          dict(ph="X", tid=1, ts=15000, dur=10000, name="Shader.PrepareArtifact"),
                          dict(ph="X", tid=2, ts=16000, dur=2000, name="Vulkan.GraphicsPipeline.create")])

    def test_inputs(self):
        import gzip
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json.gz"
            jobs = Path(directory) / "jobs.json"
            encoded = gzip.compress(b"[]")
            corrupt = encoded[:10] + b"\x07" + encoded[11:]
            for data, records, code in ((encoded, "[]", 0), (encoded, "{}", 2),
                                        (encoded[:-8], "[]", 2), (corrupt, "[]", 2)):
                trace.write_bytes(data)
                jobs.write_text(records, encoding="utf-8")
                run = subprocess.run([sys.executable, subject.__file__, trace, "--jobs", jobs],
                                     capture_output=True, text=True)
                self.assertEqual(run.returncode, code, run.stderr)
                self.assertNotIn("Traceback", run.stderr)
                if data == corrupt:
                    self.assertIn(f"{trace}: invalid gzip data", run.stderr)

    def test_comparison_refuses_a_side_without_a_complete_frame(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "empty").write_text("[]", encoding="utf-8")
            events = [dict(ph="i", name="present", ts=t, args=dict(present=i)) for i, t in enumerate((0, 20000))]
            (root / "full").write_text(json.dumps(events), encoding="utf-8")
            for first, second, side, path in ((root / "empty", root / "full", "first", root / "empty"),
                                              (root / "full", root / "empty", "second", root / "empty")):
                with self.subTest(side=side):
                    run = subprocess.run([sys.executable, subject.__file__, str(first), "--compare", str(second),
                                          "--budget-ms", "16"], capture_output=True, text=True, timeout=10)
                    self.assertEqual(run.returncode, 2)
                    self.assertEqual(run.stdout, "")
                    self.assertIn(f"{path} ({side} trace) has no complete frames", run.stderr)
                    self.assertNotIn("Traceback", run.stderr)
            run = subprocess.run([sys.executable, subject.__file__, str(root / "empty")],
                                 capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(json.loads(run.stdout)["first"]["frames"], 0)

    def test_comparison_names_the_incomplete_sidecar(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            for option in ("--compare-report", "--compare-jobs"):
                path = Path(directory) / (option[2:] + ".json")
                path.write_text("[", encoding="utf-8")
                run = subprocess.run([sys.executable, subject.__file__, trace, "--compare", trace, option, path],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2)
                self.assertIn(path.name, run.stderr)
                self.assertIn("line 1", run.stderr)
                self.assertNotIn("Traceback", run.stderr)


    def test_phase_classification(self):
        self.assertEqual(subject.category("Driver.shader_compile"), "compile")
        self.assertEqual(subject.category("Driver.shader_compile_and_link"), "compile")
        self.assertEqual(subject.category("Vulkan.GraphicsPipeline.create"), "create")
        self.assertEqual(subject.category("Vulkan.ComputePipeline.pipeline_create"), "create")
        self.assertEqual(subject.category("Shader.PrepareArtifact"), "prepare")
        self.assertEqual(subject.category("Vulkan.ShaderWait"), "wait")
        self.assertEqual(subject.category("Vulkan.PipelineBarrierWait"), "wait")

    def test_graphics_module_preparation_across_presents(self):
        presents = [dict(ph="i", name="present", ts=t, args=dict(present=i))
                    for i, t in enumerate([0, 20000, 40000])]
        preparation = dict(ph="X", tid=1, ts=12000, dur=9000, name="Vulkan.GraphicsPipeline.modules_and_state")
        trace = Trace(presents + [
            dict(ph="X", tid=1, ts=12000, dur=11000, name="Vulkan.GraphicsPipeline"),
            preparation,
            dict(ph="X", tid=1, ts=21000, dur=2000, name="Vulkan.GraphicsPipeline.create"),
            dict(ph="X", tid=2, ts=0, dur=1000, name="unrelated.modules_and_state")])
        result = subject.analyze_stutter(trace, 16)
        self.assertEqual(result["frames_with_activity"], 2)
        self.assertEqual([row["by_phase_ms"] for row in result["slow"]],
                         [{"prepare": 8}, {"prepare": 1, "create": 2}])
        self.assertEqual(result["slow_overlap_ms"], 11)

        prebuild = dict(ph="X", tid=1, ts=11000, dur=12000, name="Vulkan.GraphicsPipelinePrebuild")
        nested = subject.analyze_stutter(Trace(presents + [prebuild, preparation]), 16)
        self.assertEqual(nested["slow_overlap_ms"], 12)
        self.assertEqual([row["by_phase_ms"] for row in nested["slow"]], [{"prepare": 9}, {"prepare": 3}])

    def test_union_of_intervals(self):
        self.assertEqual(subject.union_ms([(0, 1000), (500, 2000), (3000, 4000)]), 3.0)
        self.assertEqual(subject.union_ms([(5000, 6000), (0, 1000)]), 2.0)
        self.assertEqual(subject.union_ms([]), 0)

    def test_invalid_job_records_are_refused(self):
        job = dict(shader="a", queued_us=0, start_us=1000, end_us=2000, cache="miss")
        invalid = (
            dict(job, shader=""), dict(job, shader=5), dict(job, cache="unknown"),
            dict(job, queued_us=True), dict(job, start_us=-1), dict(job, end_us=float("nan")),
            dict(job, start_us=500, queued_us=1000),
        )
        for record in invalid:
            with self.subTest(record=record), self.assertRaises(ValueError):
                subject.analyze_stutter(self.trace(), 16, [record])

    def test_pipeline_events(self):
        self.assertEqual(subject.category("Vulkan.ComputePipeline.pipeline_create"), "create")
        self.assertIsNone(subject.category("unrelated.create"))

    def test_exact_budget_excludes_shader_work_at_fractional_timestamps(self):
        trace = Trace([dict(ph="i", name="present", ts=t, args=dict(present=i))
                       for i, t in enumerate([16101.014, 32768.014, 49435.015])] + [
                           dict(ph="X", tid=1, ts=20000, dur=500, name="Shader.PrepareArtifact")])
        result = subject.analyze_stutter(trace, 16.667)
        self.assertEqual([row["present"] for row in result["slow"]], [1])
        self.assertEqual(result["slow_overlap_ms"], 0)

    def test_graphics_libraries_and_links_share_wall_time_with_parent_scopes(self):
        events = [dict(ph="i", name="present", ts=t, args=dict(present=i))
                  for i, t in enumerate([0, 20000, 40000, 47000])]
        for tid, start, duration, name in [
            (1, 12000, 7000, "Vulkan.GraphicsPipelineLibrary"),
            (2, 17000, 8000, "Vulkan.GraphicsPipelineLink"),
            (1, 19000, 3000, "Vulkan.GraphicsPipeline.shader_compile_and_link"),
            (1, 41000, 1000, "Vulkan.GraphicsPipelineLibrary"),
        ]:
            events.append(dict(ph="X", tid=tid, ts=start, dur=duration, name=name))
        result = subject.analyze_stutter(Trace(events), 16)
        self.assertEqual(result["frames_with_activity"], 3)
        self.assertEqual(result["slow_overlap_ms"], 13)
        first, second = result["slow"]
        self.assertEqual(first["by_phase_ms"], {"create": 8, "compile": 1})
        self.assertEqual(second["by_phase_ms"], {"create": 5, "compile": 2})
        self.assertEqual([first["overlap_ms"], second["overlap_ms"]], [8, 5])

    def test_pipeline_lookup_and_gpu_names_are_excluded(self):
        trace = Trace([
            dict(ph="M", name="thread_name", tid=3, args=dict(name="gpu")),
            dict(ph="i", name="present", ts=0, args=dict(present=0)),
            dict(ph="X", tid=1, ts=0, dur=10000, name="Vulkan.GraphicsPipeline"),
            dict(ph="X", tid=2, ts=0, dur=10000, name="Vulkan.GraphicsPipelineBeforeLock"),
            dict(ph="X", tid=3, ts=0, dur=10000, name="Vulkan.GraphicsPipelineLink"),
            dict(ph="i", name="present", ts=20000, args=dict(present=1)),
        ])
        result = subject.analyze_stutter(trace, 16)
        self.assertEqual(result["frames_with_activity"], 0)
        self.assertEqual(result["slow"][0]["by_phase_ms"], {})

    def test_clipping(self):
        result = subject.analyze_stutter(self.trace(), 16)
        self.assertEqual(result["slow_overlap_ms"], 10)
        self.assertEqual(result["slow"][0]["by_phase_ms"]["create"], 2)
        self.assertFalse(subject.analyze_stutter(self.trace(), 20)["slow"])

    def test_shader_miss_spanning_two_presents(self):
        miss = dict(shader="vs", queued_us=10000, start_us=18000, end_us=27000, cache="miss")
        hit = dict(miss, start_us=11000, end_us=12000, cache="hit")
        result = subject.analyze_stutter(self.trace(), 16, [miss, hit])
        first, second = result["slow"]
        self.assertEqual([row["by_phase_ms"]["job"] for row in (first, second)], [2, 7])
        self.assertEqual([row["shader_misses"] for row in (first, second)], [{"vs": 1}, {"vs": 1}])
        self.assertEqual([first["overlap_ms"], second["overlap_ms"]], [5, 7])
        self.assertEqual(result["slow_overlap_ms"], 12)

    def test_cli_comparison_keeps_job_inputs_and_delta_direction(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, end, cache in (("cold", 20000, "miss"), ("warm", 16000, "hit")):
                events = [dict(ph="i", name="present", ts=t, args=dict(present=i))
                          for i, t in enumerate((0, end))]
                job = dict(shader="vs", queued_us=0, start_us=1000, end_us=4000, cache=cache)
                (root / name).write_text(json.dumps(events), encoding="utf-8")
                (root / (name + ".jobs")).write_text(json.dumps([job]), encoding="utf-8")
            run = subprocess.run([sys.executable, subject.__file__, root / "cold", "--compare", root / "warm",
                                  "--jobs", root / "cold.jobs", "--compare-jobs", root / "warm.jobs",
                                  "--budget-ms", "16"], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stderr)
            result = json.loads(run.stdout)
            self.assertEqual(result["first"]["hit_rate"], 0)
            self.assertEqual(result["second"]["hit_rate"], 1)
            self.assertEqual(result["slow_count_delta"], -1)
            self.assertEqual(result["overlap_delta_ms"], -3)


    def test_queue(self):
        job = dict(shader="a", queued_us=0, start_us=1000, end_us=2000, cache="miss")
        result = subject.analyze_stutter(self.trace(), 16, [job, job, dict(job, cache="hit")])
        self.assertEqual(result["peak_queued"], 2)
        self.assertEqual(result["hit_rate"], 1 / 3)
        self.assertEqual(result["repeated_misses"], {"a": 2})
        with self.assertRaises(ValueError):
            subject.analyze_stutter(self.trace(), 16, [dict(job, end_us=50)])

    def test_miss_crosses_from_on_budget_to_slow_frame(self):
        trace = Trace([dict(ph="i", name="present", ts=t, args=dict(present=i))
                       for i, t in enumerate([0, 16000, 34000])])
        job = dict(shader="vs", queued_us=9000, start_us=12000, end_us=19000, cache="miss")
        result = subject.analyze_stutter(trace, 16, [job])
        self.assertEqual(result["frames_with_activity"], 2)
        self.assertEqual(len(result["slow"]), 1)
        slow = result["slow"][0]
        self.assertEqual(slow["frame_ms"], 18)
        self.assertEqual(slow["shader_misses"], {"vs": 1})
        self.assertEqual(slow["by_phase_ms"], {"job": 3})
        self.assertEqual(result["slow_overlap_ms"], 3)


    def test_incomplete_comparison_job_names_the_file_and_position(self):
        import subprocess
        import tempfile

        job = dict(shader="vs", queued_us=0, start_us=1, end_us=2, cache="hit")
        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            jobs = Path(directory) / "warm.json"
            for broken, detail in ((None, "expected an object"), (dict(shader="vs"), "missing queued_us"),
                                   (dict(job, cache="?"), "invalid shader job")):
                jobs.write_text(json.dumps([job, broken]), encoding="utf-8")
                run = subprocess.run([sys.executable, subject.__file__, trace, "--compare", trace,
                                      "--compare-jobs", jobs], capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2)
                self.assertIn("warm.json: job 2: " + detail, run.stderr)
                self.assertEqual(run.stdout, "")

    def test_unknown(self):
        self.assertIsNone(subject.category("DrawPipeline.Drain.packet"))
        with self.assertRaises(ValueError):
            subject.analyze_stutter(self.trace(), float("nan"))


class ClosedPipeTests(unittest.TestCase):
    def test_write_stdout_ignores_absent_stdout(self):
        original = subject.sys.stdout
        try:
            subject.sys.stdout = None
            subject.write_stdout("output")
        finally:
            subject.sys.stdout = original

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        import gzip
        import os
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json.gz"
            jobs = Path(directory) / "jobs.json"
            trace.write_bytes(gzip.compress(b"[]"))
            jobs.write_text("[]", encoding="utf-8")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, subject.__file__, str(trace), "--jobs", str(jobs)],
                                        stdout=write_fd, stderr=subprocess.PIPE)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        from unittest.mock import patch

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = subject.sys.stdout
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", side_effect=OSError(24, "too many open files")):
                subject.write_stdout("output")
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        import os
        from unittest.mock import patch

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = subject.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", return_value=devnull), \
                    patch.object(subject.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                subject.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
