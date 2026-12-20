import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_timing_report


def frame(at_ms, metrics):
    fields = ' '.join(f'{name}={value}' for name, value in metrics)
    return f'[FrameTiming] frame=1 submissions=1:2 flip_complete_at_ms={at_ms:.3f} metrics=inclusive(count,sum_ms,max_ms[,bytes]) {fields}\n'


LOG = [
    'unrelated line\n',
    frame(1000.0, [('Driver.Draw.total', '(10,5.000,1.000)'), ('Async.Graphics.Draw.total', '(20,8.000,0.900)')]),
    frame(1016.0, [('Driver.Draw.total', '(10,7.000,2.000)'), ('Async.Graphics.Draw.total', '(20,12.000,1.500)'), ('Driver.Packet.dispatch', '(4,1.000,0.500,4096)')]),
    frame(3000.0, [('Driver.Draw.total', '(10,100.000,50.000)')]),
]


class FrameTimingReportTest(unittest.TestCase):
    def test_sums_per_frame_in_window(self):
        frames, rows = frame_timing_report.summarize(LOG, 0.0, 1.0)
        self.assertEqual(frames, 2)
        by_name = {row['stage']: row for row in rows}
        self.assertEqual([row['stage'] for row in rows], ['Async.Graphics.Draw.total', 'Driver.Draw.total', 'Driver.Packet.dispatch'])
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['ms_per_frame'], 10.0)
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['calls_per_frame'], 20.0)
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['us_per_call'], 500.0)
        self.assertAlmostEqual(by_name['Driver.Draw.total']['max_ms'], 2.0)
        self.assertEqual(by_name['Driver.Packet.dispatch']['bytes'], 4096)

    def test_window_start_skips_early_frames(self):
        frames, rows = frame_timing_report.summarize(LOG, 1.5, None)
        self.assertEqual(frames, 1)
        self.assertEqual(rows[0]['stage'], 'Driver.Draw.total')
        self.assertAlmostEqual(rows[0]['ms_per_frame'], 100.0)

    def test_empty_window(self):
        frames, rows = frame_timing_report.summarize(LOG, 10.0, 20.0)
        self.assertEqual(frames, 0)
        self.assertEqual(rows, [])

    def test_closed_output_preserves_frame_status(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG), encoding='utf-8')
            for options in ([], ['--json']):
                for window, expected in (([], 0), (['--from', '10'], 1)):
                    with self.subTest(options=options, window=window):
                        reader, writer = os.pipe()
                        os.close(reader)
                        try:
                            result = subprocess.run(
                                [sys.executable, frame_timing_report.__file__, str(path), *options, *window],
                                stdout=writer, stderr=subprocess.PIPE, timeout=10)
                        finally:
                            os.close(writer)
                        self.assertEqual(result.returncode, expected, result.stderr)
                        self.assertEqual(result.stderr, b'')

    def test_failed_pipe_redirect_falls_back_to_a_discarding_sink(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG), encoding='utf-8')

            class BrokenPipe:
                def write(self, text):
                    raise BrokenPipeError(32, 'broken pipe')

                def flush(self):
                    raise BrokenPipeError(32, 'broken pipe')

                def fileno(self):
                    return 1

            for operation in ('open', 'dup2'):
                with self.subTest(operation=operation):
                    broken = BrokenPipe()
                    original = sys.stdout
                    sys.stdout = broken
                    try:
                        with contextlib.redirect_stderr(io.StringIO()):
                            if operation == 'open':
                                with patch.object(frame_timing_report.os, 'open', side_effect=OSError(24, 'too many open files')):
                                    status = frame_timing_report.main([str(path), '--json'])
                            else:
                                devnull = os.open(os.devnull, os.O_WRONLY)
                                with patch.object(frame_timing_report.os, 'open', return_value=devnull), \
                                        patch.object(frame_timing_report.os, 'dup2', side_effect=OSError(22, 'invalid argument')):
                                    status = frame_timing_report.main([str(path), '--json'])
                        self.assertEqual(status, 0)
                        self.assertIsNot(sys.stdout, broken)
                        sys.stdout.write('')
                        sys.stdout.flush()
                    finally:
                        sys.stdout = original

    def test_cli_window_boundaries(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG))
            for start, end, expected_frames in (
                ('0.015', '0.016', 1),
                ('0.016', '0.016', 1),
                ('0.016000000000000001', '1', 0),
                ('0.015', '0.015999999999999999', 0),
            ):
                with self.subTest(start=start, end=end):
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        status = frame_timing_report.main([str(path), '--from', start, '--to', end, '--json'])
                    self.assertEqual(json.loads(output.getvalue())['frames'], expected_frames)
                    self.assertEqual(status, 0 if expected_frames else 1)

    def test_cli_reports_unreadable_and_malformed_logs(self):
        with tempfile.TemporaryDirectory() as directory:
            missing = Path(directory) / 'missing.log'
            invalid = Path(directory) / 'invalid.log'
            invalid.write_text('[FrameTiming] flip_complete_at_ms=1..2\n', encoding='utf-8')
            for path in (missing, invalid):
                with self.subTest(path=path):
                    with contextlib.redirect_stderr(io.StringIO()) as error, \
                            contextlib.redirect_stdout(io.StringIO()) as output, self.assertRaises(SystemExit) as status:
                        frame_timing_report.main([str(path), '--json'])
                    self.assertEqual(status.exception.code, 2)
                    self.assertIn(str(path), error.getvalue())
                    self.assertEqual(output.getvalue(), '')

    def test_cli_rejects_invalid_filters(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG), encoding='utf-8')
            for options, message in (
                (['--top', '-1'], '--top must be non-negative'),
                (['--from', '1', '--to', '0'], '--to must be greater than or equal to --from'),
            ):
                with self.subTest(options=options):
                    with contextlib.redirect_stderr(io.StringIO()) as error, \
                            contextlib.redirect_stdout(io.StringIO()) as output, self.assertRaises(SystemExit) as status:
                        frame_timing_report.main([str(path), '--json', *options])
                    self.assertEqual(status.exception.code, 2)
                    self.assertIn(message, error.getvalue())
                    self.assertEqual(output.getvalue(), '')

    def test_cli_zero_top_keeps_frame_count(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG), encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main([str(path), '--top', '0', '--json'])
            self.assertEqual(status, 0)
            self.assertEqual(json.loads(output.getvalue()), {'frames': 3, 'stages': []})

    def test_cli_json_and_match(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG))
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                status = frame_timing_report.main([str(path), '--to', '1', '--match', 'Async.', '--json'])
            self.assertEqual(status, 0)
            report = json.loads(output.getvalue())
            self.assertEqual(report['frames'], 2)
            self.assertEqual([row['stage'] for row in report['stages']], ['Async.Graphics.Draw.total'])
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                status = frame_timing_report.main([str(path), '--from', '10'])
            self.assertEqual(status, 1)
            self.assertIn('0 frames', output.getvalue())

    def test_cli_rejects_malformed_terminated_metric(self):
        broken = frame(1016.0, [('Driver.Draw.total', '(10,7.000,2.000)'),
                                ('Async.Graphics.Draw.total', '(20,12.')])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG[:2]) + broken, encoding='utf-8')
            with contextlib.redirect_stderr(io.StringIO()) as error, \
                    contextlib.redirect_stdout(io.StringIO()) as output, self.assertRaises(SystemExit) as status:
                frame_timing_report.main([str(path), '--json'])
            self.assertEqual(status.exception.code, 2)
            self.assertIn('line 3: malformed frame timing metric', error.getvalue())
            self.assertEqual(output.getvalue(), '')

    def test_cli_skips_unterminated_last_record(self):
        complete = frame(1016.0, [('Driver.Draw.total', '(10,7.000,2.000)')])
        tails = (
            complete.rstrip('\n'),
            frame(1016.0, [('Driver.Draw.total', '(10,7.')]).rstrip('\n'),
            '[FrameTiming] frame=2 submissions=3:',
            '[FrameTiming] flip_complete_at_ms=1016.',
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG[:2]), encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                frame_timing_report.main([str(path), '--json'])
            expected = json.loads(output.getvalue())
            for tail in tails:
                with self.subTest(tail=tail):
                    path.write_text(''.join(LOG[:2]) + tail, encoding='utf-8')
                    with contextlib.redirect_stderr(io.StringIO()) as error, \
                            contextlib.redirect_stdout(io.StringIO()) as output:
                        status = frame_timing_report.main([str(path), '--json'])
                    self.assertEqual(status, 0)
                    self.assertEqual(json.loads(output.getvalue()), expected)
                    self.assertEqual(error.getvalue(),
                                     'warning: line 3: skipped unterminated frame timing record\n')


if __name__ == '__main__':
    unittest.main()
