import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_timing_report


def frame(at_ms, metrics, *, number=1, output=None, interval=None):
    fields = ' '.join(f'{name}={value}' for name, value in metrics)
    output_field = '' if output is None else f' output={output}'
    interval_field = '' if interval is None else f' flip_interval_ms={interval}'
    return (f'[FrameTiming] frame={number} submissions=1:2{output_field} flip_complete_at_ms={at_ms:.3f}'
            f'{interval_field} metrics=inclusive(count,sum_ms,max_ms[,bytes]) {fields}\n')


LOG = [
    'unrelated line\n',
    frame(1000.0, [('Driver.Draw.total', '(10,5.000,1.000)'), ('Async.Graphics.Draw.total', '(20,8.000,0.900)')]),
    frame(1016.0, [('Driver.Draw.total', '(10,7.000,2.000)'), ('Async.Graphics.Draw.total', '(20,12.000,1.500)'), ('Driver.Packet.dispatch', '(4,1.000,0.500,4096)')]),
    frame(3000.0, [('Driver.Draw.total', '(10,100.000,50.000)')]),
]

OUTLIER_LOG = [
    frame(1000, [], number=1, output=7),
    frame(1016, [('Driver.Draw.total', '(1,3.000,3.000)')], number=2, output=7, interval='16.000'),
    frame(1096, [('Driver.WorkerWait.total', '(1,20.000,20.000)'), ('Driver.Draw.total', '(2,45.000,30.000)')],
          number=3, output=7, interval='80.000'),
    frame(1112, [], number=4, output=7, interval='16.000'),
    frame(1192, [], number=5, output=7, interval='80.000'),
]


class FrameTimingReportTest(unittest.TestCase):
    def test_select_one_output_for_stage_counts_and_outliers(self):
        records = [
            frame(1000, [('Other', '(1,700,700)')], number=1, output=7, interval=300),
            frame(1125, [('Draw', '(4,10,5)')], number=2, output=0, interval=70),
            frame(1150, [('Other', '(2,600,300)')], number=3, output=7, interval=200),
            frame(1200, [], number=4, output=0),
            frame(1250, [('Other', '(2,40,20)')], number=5, interval=100),
        ]
        all_outputs = frame_timing_report.summarize(records)
        self.assertEqual(all_outputs['frames'], 5)
        self.assertNotIn('output', all_outputs)
        result = frame_timing_report.summarize(records, 0.125, 0.25, output_handle=0, outlier_limit=2)
        self.assertEqual(result['output'], 0)
        self.assertEqual(result['frames'], 2)
        self.assertEqual([stage['stage'] for stage in result['stages']], ['Draw'])
        self.assertEqual(result['stages'][0]['ms_per_frame'], 5.0)
        self.assertEqual(result['stages'][0]['calls_per_frame'], 2.0)
        self.assertEqual(result['stages'][0]['us_per_call'], 2500.0)
        self.assertEqual([(r['frame'], r['output'], r['line'], r['offset_s']) for r in result['outliers']],
                         [(2, 0, 2, 0.125)])

    def test_cli_output_handle_keeps_the_log_time_origin(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(frame(1000, [], output=1) + frame(1500, [], output=4294967295), encoding='utf-8')
            args = [str(path), '--from', '0.5', '--to', '0.5', '--output-handle']
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main([*args, '4294967295'])
            self.assertEqual(status, 0)
            self.assertIn('1 frames', output.getvalue())
            self.assertIn('output 4294967295', output.getvalue())
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main([*args, '1', '--json', '--outliers', '1'])
            self.assertEqual(status, 1)
            self.assertEqual(json.loads(output.getvalue()), {'output': 1, 'frames': 0, 'stages': [], 'outliers': []})
            for invalid in ('-1', '4294967296', '1.2'):
                with self.subTest(value=invalid), contextlib.redirect_stderr(io.StringIO()) as errors:
                    with self.assertRaises(SystemExit) as caught:
                        frame_timing_report.main([*args, invalid])
                    self.assertEqual(caught.exception.code, 2)
                    self.assertIn('--output-handle', errors.getvalue())

    def test_sums_per_frame_in_window(self):
        report = frame_timing_report.summarize(LOG, 0.0, 1.0)
        self.assertEqual(report['frames'], 2)
        rows = report['stages']
        by_name = {row['stage']: row for row in rows}
        self.assertEqual([row['stage'] for row in rows], ['Async.Graphics.Draw.total', 'Driver.Draw.total', 'Driver.Packet.dispatch'])
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['ms_per_frame'], 10.0)
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['calls_per_frame'], 20.0)
        self.assertAlmostEqual(by_name['Async.Graphics.Draw.total']['us_per_call'], 500.0)
        self.assertAlmostEqual(by_name['Driver.Draw.total']['max_ms'], 2.0)
        self.assertEqual(by_name['Driver.Packet.dispatch']['bytes'], 4096)

    def test_window_start_skips_early_frames(self):
        report = frame_timing_report.summarize(LOG, 1.5, None)
        self.assertEqual(report['frames'], 1)
        self.assertEqual(report['stages'][0]['stage'], 'Driver.Draw.total')
        self.assertAlmostEqual(report['stages'][0]['ms_per_frame'], 100.0)

    def test_invalid_completion_time_cannot_shift_the_window(self):
        for value in ('12ms', '12.0extra', '1..2', ''):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, 'line 2: invalid flip_complete_at_ms'):
                frame_timing_report.summarize(['startup\n', f'[FrameTiming] flip_complete_at_ms={value}\n'])


    def test_empty_window(self):
        self.assertEqual(frame_timing_report.summarize(LOG, 10.0, 20.0), {'frames': 0, 'stages': []})

    def test_outliers_rank_logged_intervals_and_keep_earlier_ties(self):
        report = frame_timing_report.summarize(OUTLIER_LOG, outlier_limit=3)
        self.assertEqual(report['frames'], 5)
        self.assertEqual([row['frame'] for row in report['outliers']], [3, 5, 2])
        self.assertEqual(report['outliers'][0], {
            'frame': 3, 'output': 7, 'line': 3, 'offset_s': 0.096, 'interval_ms': 80.0,
            'stages': [
                {'stage': 'Driver.Draw.total', 'calls': 2, 'total_ms': 45.0, 'max_ms': 30.0},
                {'stage': 'Driver.WorkerWait.total', 'calls': 1, 'total_ms': 20.0, 'max_ms': 20.0},
            ],
        })
        self.assertEqual(frame_timing_report.summarize(OUTLIER_LOG, outlier_limit=1)['outliers'],
                         report['outliers'][:1])

    def test_outliers_use_flip_completion_window_and_skip_unrecorded_intervals(self):
        report = frame_timing_report.summarize(OUTLIER_LOG, '0.096', '0.096', outlier_limit=5)
        self.assertEqual(report['frames'], 1)
        self.assertEqual([row['interval_ms'] for row in report['outliers']], [80.0])
        report = frame_timing_report.summarize(LOG, outlier_limit=5)
        self.assertEqual(report['frames'], 3)
        self.assertEqual(report['outliers'], [])

    def test_outlier_cutoff_keeps_decimal_precision(self):
        lines = [frame(1000, [], number=1, interval='16.0000000000000001'),
                 frame(1016, [], number=2, interval='16.0000000000000002'),
                 frame(1032, [], number=3, interval='16.0000000000000002')]
        outliers = frame_timing_report.summarize(lines, outlier_limit=1)['outliers']
        self.assertEqual([row['frame'] for row in outliers], [2])
        self.assertEqual(outliers[0]['interval_ms'], 16.0)


    def test_outliers_reject_invalid_logged_intervals_with_line_number(self):
        for interval in ('', '1..2', '-1', 'NaN', 'sNaN', 'Infinity', '1e1000'):
            with self.subTest(interval=interval):
                lines = [*OUTLIER_LOG, frame(1208, [], interval=interval)]
                with self.assertRaisesRegex(ValueError, 'line 6: invalid flip_interval_ms'):
                    frame_timing_report.summarize(lines, outlier_limit=1)
                self.assertEqual(frame_timing_report.summarize(lines)['frames'], 6)

    def test_cli_outliers_text_json_and_stage_filters(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(OUTLIER_LOG), encoding='utf-8')
            args = [str(path), '--outliers', '1', '--match', 'WorkerWait', '--top', '1']
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main([*args, '--json'])
            self.assertEqual(status, 0)
            report = json.loads(output.getvalue())
            self.assertEqual([row['stage'] for row in report['stages']], ['Driver.WorkerWait.total'])
            self.assertEqual(len(report['outliers']), 1)
            outlier = report['outliers'][0]
            self.assertEqual(outlier['interval_ms'], 80)
            self.assertEqual([row['stage'] for row in outlier['stages']], ['Driver.WorkerWait.total'])
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main(args)
            self.assertEqual(status, 0)
            self.assertIn('80.000 ms at +0.096 s  frame=3 output=7 line=3', output.getvalue())
            self.assertIn('20.000 ms total', output.getvalue())
            self.assertNotIn('Driver.Draw.total', output.getvalue())

    def test_closed_output_preserves_frame_status(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(LOG), encoding='utf-8')
            for options in ([], ['--json'], ['--outliers', '1'], ['--outliers', '1', '--json']):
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

    def test_utf8_bom_keeps_first_frame_and_time_origin(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(OUTLIER_LOG), encoding='utf-8-sig')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                status = frame_timing_report.main([str(path), '--to', '0.016', '--outliers', '1', '--json'])
            self.assertEqual(status, 0)
            report = json.loads(output.getvalue())
            self.assertEqual(report['frames'], 2)
            self.assertEqual(report['stages'][0]['ms_per_frame'], 1.5)
            self.assertEqual(report['outliers'][0]['offset_s'], 0.016)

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
                (['--outliers', '0'], '--outliers must be positive'),
                (['--outliers', '-1'], '--outliers must be positive'),
                (['--from', '1', '--to', '0'], '--to must be greater than or equal to --from'),
                (['--from=inf'], 'expected a decimal number of seconds'),
                (['--to=Infinity'], 'expected a decimal number of seconds'),
                (['--from', '-inf'], 'expected a decimal number of seconds'),
                (['--to', '-Infinity'], 'expected a decimal number of seconds'),
                (['--from', '-nan'], 'expected a decimal number of seconds'),
                (['--from=not-a-number'], 'expected a decimal number of seconds'),
                (['--to=nan'], 'expected a decimal number of seconds'),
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

    def test_rejects_trailing_junk_in_metric(self):
        broken = frame(1016, [('Driver.Packet.dispatch', '(4,1.000,0.500),4096')])
        with self.assertRaisesRegex(ValueError, 'line 3: malformed frame timing metric'):
            frame_timing_report.summarize([*LOG[:2], broken])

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

    def test_budget_counts_misses_excess_and_longest_streak(self):
        from decimal import Decimal
        values = [16, 20, 24, 16, 40]
        lines = [frame(1000 + 10 * index, [], number=index + 1, output=7, interval=str(value))
                 for index, value in enumerate(values)]
        report = frame_timing_report.summarize(lines, budget=Decimal('16'))
        entry = report['budget']['outputs'][0]
        self.assertEqual(report['budget']['budget_ms'], 16.0)
        self.assertEqual((entry['measured_intervals'], entry['over_budget']), (5, 3))
        self.assertEqual(entry['excess_ms'], 36.0)
        self.assertEqual(entry['longest_streak'], {'frames': 2, 'excess_ms': 12.0, 'start_frame': 2, 'end_frame': 3,
                                                   'start_offset_s': 0.01, 'end_offset_s': 0.02})

        without_middle = [line for index, line in enumerate(lines) if index != 2]
        entry = frame_timing_report.summarize(without_middle, budget=Decimal('16'))['budget']['outputs'][0]
        self.assertEqual(entry['over_budget'], 2)
        self.assertEqual(entry['longest_streak']['frames'], 1)

    def test_budget_streak_breaks_on_missing_interval_and_frame_gap(self):
        from decimal import Decimal
        missing = [frame(1000, [], number=1, output=7, interval='20'),
                   frame(1010, [], number=2, output=7), frame(1020, [], number=3, output=7, interval='24')]
        entry = frame_timing_report.summarize(missing, budget=Decimal('16'))['budget']['outputs'][0]
        self.assertEqual((entry['over_budget'], entry['longest_streak']['frames']), (2, 1))
        gap = [frame(1000, [], number=1, output=7, interval='20'), frame(1010, [], number=2, output=7, interval='24'),
               frame(1020, [], number=4, output=7, interval='24')]
        entry = frame_timing_report.summarize(gap, budget=Decimal('16'))['budget']['outputs'][0]
        self.assertEqual(entry['longest_streak']['frames'], 2)
        self.assertEqual(entry['longest_streak']['start_frame'], 1)
        self.assertEqual(entry['longest_streak']['end_frame'], 2)

    def test_budget_is_tracked_per_output_and_equal_interval_is_not_a_miss(self):
        from decimal import Decimal
        lines = [frame(1000, [], number=1, output=7, interval='20'), frame(1010, [], number=1, output=9, interval='16'),
                 frame(1020, [], number=2, output=7, interval='21')]
        budgets = frame_timing_report.summarize(lines, budget=Decimal('16'))['budget']['outputs']
        self.assertEqual([(entry['output'], entry['over_budget']) for entry in budgets], [(7, 2), (9, 0)])
        self.assertIsNone(budgets[1]['longest_streak'])

    def test_cli_budget_text_and_json(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame-timing.log'
            path.write_text(''.join(frame(1000 + 16 * index, [], number=index + 1, interval=str(value))
                                    for index, value in enumerate((16, 20, 24))), encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(frame_timing_report.main([str(path), '--budget-ms', '16', '--json']), 0)
            entry = json.loads(output.getvalue())['budget']['outputs'][0]
            self.assertEqual((entry['over_budget'], entry['longest_streak']['frames']), (2, 2))
            with contextlib.redirect_stdout(io.StringIO()) as output:
                frame_timing_report.main([str(path), '--budget-ms', '16'])
            self.assertIn('output -: 2 of 3 intervals over budget, 12.000 ms excess; longest streak 2 frames', output.getvalue())
            with contextlib.redirect_stderr(io.StringIO()) as error, self.assertRaises(SystemExit) as status:
                frame_timing_report.main([str(path), '--budget-ms', '0'])
            self.assertEqual(status.exception.code, 2)
            self.assertIn('positive decimal number of milliseconds', error.getvalue())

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
