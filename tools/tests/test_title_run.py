import contextlib
import copy
import ctypes
import errno
import io
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import unittest.mock
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import title_run


def is_app_execution_alias(program):
    return getattr(os.lstat(program), "st_reparse_tag", 0) == getattr(stat, "IO_REPARSE_TAG_APPEXECLINK", None)


ALIAS_INTERPRETER = any(is_app_execution_alias(program) for program in {sys.executable, getattr(sys, "_base_executable", sys.executable)})
ALIAS_REASON = "the interpreter is an App Execution Alias, whose process image is outside the launched directory"


def feature(name):
    value = getattr(title_run, name, None)
    assert value is not None, f"title_run.{name} is missing"
    return value


class TitlesTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def write(self, data):
        path = self.root / "titles.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def test_repository_file_is_valid(self):
        titles = title_run.load_titles(title_run.ROOT / "tools/titles.json")
        self.assertEqual(titles["PPSA85300"]["relink"], ["--registry"])
        self.assertEqual(sorted(title_id for title_id, entry in titles.items() if entry.get("smoke")),
                         ["PPSA17641", "PPSA85300", "PPSA98766", "PPSA99203", "PPSA99505", "PPSA99666"])

    def test_byte_order_mark_is_accepted(self):
        path = self.root / "titles.json"
        path.write_text(json.dumps({"PPSA00001": {"seconds": 30}}), encoding="utf-8-sig")
        self.assertEqual(title_run.load_titles(path)["PPSA00001"]["seconds"], 30)

    def test_catalog_must_be_an_object(self):
        for value in (None, True, 1, 1.5, "PPSA00001", [], ["PPSA00001"]):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, "title catalog must be an object"):
                title_run.load_titles(self.write(value))
        self.assertEqual(title_run.load_titles(self.write({})), {})

    def test_title_entries_must_be_objects(self):
        for value in (None, True, 1, 1.5, "title", [], ["--registry"]):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, "PPSA00001: title entry must be an object"):
                title_run.load_titles(self.write({"PPSA00001": value}))
        self.assertEqual(title_run.load_titles(self.write({"PPSA00001": {}})), {"PPSA00001": {}})

    def test_unknown_field_is_refused(self):
        with self.assertRaisesRegex(ValueError, "PPSA00001: unknown field rlink"):
            title_run.load_titles(self.write({"PPSA00001": {"rlink": []}}))

    def test_wrong_type_is_refused(self):
        with self.assertRaisesRegex(ValueError, "PPSA00001: seconds must be a positive integer"):
            title_run.load_titles(self.write({"PPSA00001": {"seconds": "60"}}))
        with self.assertRaisesRegex(ValueError, "PPSA00001: smoke must be bool"):
            title_run.load_titles(self.write({"PPSA00001": {"smoke": 1}}))

    def test_catalog_seconds_must_be_a_positive_integer(self):
        for value in (True, False, 0, -1):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, "PPSA00001: seconds must be a positive integer"):
                title_run.load_titles(self.write({"PPSA00001": {"seconds": value}}))
        self.assertEqual(title_run.load_titles(self.write({"PPSA00001": {"seconds": 30}}))["PPSA00001"]["seconds"], 30)

    def test_non_string_items_are_refused(self):
        with self.assertRaisesRegex(ValueError, "PPSA00001: env must hold strings"):
            title_run.load_titles(self.write({"PPSA00001": {"env": {"APS5_X": 1}}}))
        with self.assertRaisesRegex(ValueError, "PPSA00001: relink must hold strings"):
            title_run.load_titles(self.write({"PPSA00001": {"relink": [1]}}))

    def test_pad_timeline_is_checked(self):
        events = [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}, {"at_ms": 400, "hold_ms": 300, "buttons": ["right", "cross"]}]
        titles = title_run.load_titles(self.write({"PPSA00001": {"pad": {"after_s": 3, "repeat": 2, "events": events}}}))
        self.assertEqual(titles["PPSA00001"]["pad"]["repeat"], 2)
        for pad in ({"after_s": 3}, {"events": events, "delay": 3}, {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["jump"]}]},
                    {"events": events, "after_s": 3601}, {"events": events, "repeat": 0}):
            with self.assertRaises(ValueError):
                title_run.load_titles(self.write({"PPSA00001": {"pad": pad}}))

    def test_explicit_replay_conflicts_with_catalog_pad(self):
        entry = {"env": {"APS5_PAD_REPLAY": "replay.txt"}}
        catalog = {"PPSA00001": entry}
        self.assertEqual(title_run.load_titles(self.write(catalog)), catalog)
        entry["pad"] = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with self.assertRaisesRegex(ValueError, "PPSA00001: .*APS5_PAD_REPLAY.*pad"):
            title_run.load_titles(self.write(catalog))
        entry["env"]["APS5_PAD_REPLAY"] = ""
        self.assertEqual(title_run.load_titles(self.write(catalog)), catalog)

    def test_pad_timeline_size_accounts_for_full_command_header(self):
        events = [{"at_ms": 0, "hold_ms": 1, "buttons": ["cross"],
                   "left_stick": [255, 255], "right_stick": [255, 255]}]
        pad = {"events": events, "repeat": 2296, "gap_ms": 0}
        catalog = {"PPSA00001": {"pad": pad}}
        self.assertEqual(title_run.load_titles(self.write(catalog)), catalog)
        pad["repeat"] = 2297
        with self.assertRaisesRegex(ValueError, "PPSA00001: timeline command file .*runtime reads at most 65536"):
            title_run.load_titles(self.write(catalog))

    def test_hostapp_from_app0_requires_a_boolean(self):
        for enabled in (True, False):
            catalog = {"PPSA00001": {"hostapp_from_app0": enabled}}
            self.assertEqual(title_run.load_titles(self.write(catalog)), catalog)
        with self.assertRaisesRegex(ValueError, "hostapp_from_app0 must be bool"):
            title_run.load_titles(self.write({"PPSA00001": {"hostapp_from_app0": "false"}}))

    def test_files_are_checked(self):
        files = {"app0/id1/autoexec.cfg": {"text": "r_rtshadows 0\n"}, "data/x/y.mp4": {"content": "media/y.mp4"}}
        self.assertEqual(title_run.load_titles(self.write({"PPSA00001": {"files": files}}))["PPSA00001"]["files"], files)
        for bad in ({"app0": {"text": ""}}, {"sce_sys/param.json": {"text": ""}}, {"/app0/x": {"text": ""}}, {"app0/../x": {"text": ""}},
                    {"app0\\x": {"text": ""}}, {"C:/app0/x": {"text": ""}}, {"app0/x": "text"}, {"app0/x": {"text": 1}},
                    {"app0/x": {"text": "", "content": "y"}}, {"app0/x": {"path": "y"}}, {"app0/x": {"content": "../y"}},
                    {"app0/x": {"content": "/y"}}):
            with self.subTest(files=bad), self.assertRaisesRegex(ValueError, "PPSA00001: files: "):
                title_run.load_titles(self.write({"PPSA00001": {"files": bad}}))

    def test_bad_id_is_refused(self):
        with self.assertRaisesRegex(ValueError, "NOT-AN-ID is not a title ID"):
            title_run.load_titles(self.write({"NOT-AN-ID": {}}))

    def test_duplicate_titles_and_fields_are_refused(self):
        path = self.root / "titles.json"
        for text, name in (('{"PPSA00001": {"relink": ["--registry"]}, "PPSA00001": {"seconds": 45}}', "PPSA00001"),
                           ('{"PPSA00001": {"seconds": 30, "seconds": 90}}', "seconds")):
            path.write_text(text, encoding="utf-8")
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"titles.json: duplicate field '{name}'"):
                title_run.load_titles(path)

    def test_files_refuse_colons_in_every_path_component(self):
        cases = [{f"{root}/asset.bin:note": {"text": ""}} for root in ("app0", "data", "download0", "_sd")]
        cases += [
            {"app0/nested/asset.bin:note:$DATA": {"text": ""}},
            {"app0/nested/C:asset.bin": {"text": ""}},
            {"app0/nested:note/asset.bin": {"text": ""}},
            {"app0/asset.bin": {"content": "nested/asset.bin:note"}},
            {"app0/asset.bin": {"content": "nested/asset.bin:note:$DATA"}},
        ]
        for files in cases:
            with self.subTest(files=files), self.assertRaisesRegex(ValueError, "PPSA00001: files: "):
                title_run.load_titles(self.write({"PPSA00001": {"files": files}}))

    def test_name_is_refused(self):
        with self.assertRaisesRegex(ValueError, "PPSA00001: unknown field name"):
            title_run.load_titles(self.write({"PPSA00001": {"name": "Light"}}))

    def test_default_entry(self):
        self.assertEqual(title_run.relink_args({}, "windows"), ["--windows"])
        self.assertEqual(title_run.relink_args({}, "linux"), [])
        self.assertEqual(title_run.relink_args({}, "macos"), ["--macos", "--to-rosetta"])

    def test_entry_on_each_platform(self):
        entry = {"relink": ["--registry"], "fixed_base": "0x400000", "executables": ["picker/picker.bin"]}
        self.assertEqual(title_run.relink_args(entry, "windows"),
                         ["--windows", "--registry", "--windows-fixed-base", "0x400000", "--executable", "picker/picker.bin"])
        self.assertEqual(title_run.relink_args(entry, "linux"),
                         ["--registry", "--linux-fixed-base", "0x400000", "--executable", "picker/picker.bin"])
        self.assertEqual(title_run.relink_args(entry, "macos"),
                         ["--macos", "--registry", "--to-rosetta", "--macos-fixed-base", "0x400000", "--executable", "picker/picker.bin"])

    def test_intel_host_gets_to_intel(self):
        self.assertEqual(title_run.relink_args({}, "linux", intel_host=True), ["--to-intel"])
        self.assertEqual(title_run.relink_args({}, "windows", intel_host=True), ["--windows", "--to-intel"])
        self.assertEqual(title_run.relink_args({}, "macos", intel_host=True), ["--macos", "--to-intel"])

    def test_amd_host_keeps_the_entry_flags(self):
        self.assertEqual(title_run.relink_args({}, "linux", intel_host=False), [])

    def test_explicit_relinker_flags_override_host_defaults(self):
        self.assertEqual(title_run.relink_args({"relink": ["--to-intel"]}, "linux", intel_host=True), ["--to-intel"])
        for flag in ("--to-intel", "--to-rosetta", "--to-avx"):
            entry = {"relink": ["--macos", flag]}
            for intel_host in (False, True):
                with self.subTest(flag=flag, intel_host=intel_host):
                    self.assertEqual(title_run.relink_args(entry, "macos", intel_host=intel_host), ["--macos", flag])


def bmp(path, width, height, color):
    rows = b"".join(bytes(channel for x in range(width) for channel in (*color(x, y), 255)) for y in range(height))
    header = struct.pack("<2sIHHI", b"BM", 54 + len(rows), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 32, 0, len(rows), 0, 0, 0, 0)
    path.write_bytes(header + info + rows)
    return path


def bmp_rows(path, rows, top_down=True, bits=32):
    height, width = len(rows), len(rows[0])
    channels = bits // 8
    stride = (width * channels + 3) & ~3
    stored = rows if top_down else rows[::-1]
    encoded = bytearray()
    for row in stored:
        pixels = bytearray()
        for color in row:
            pixels.extend(color[:3] if channels == 3 else (*color[:3], color[3] if len(color) > 3 else 255))
        encoded.extend(pixels)
        encoded.extend(bytes(stride - len(pixels)))
    header = struct.pack("<2sIHHI", b"BM", 54 + len(encoded), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, width, -height if top_down else height, 1, bits, 0, len(encoded), 0, 0, 0, 0)
    path.write_bytes(header + info + encoded)
    return path


class AnalysisTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def test_first_error(self):
        text = "Transferring control\n  what():  sysctl_nid_postfix: unsupported MIB 1.1\nFATAL: abort()\n"
        self.assertEqual(title_run.first_error(text), "what():  sysctl_nid_postfix: unsupported MIB 1.1")
        self.assertEqual(title_run.first_error("radv/ps5: the GPU has not reached submission 12 (at 11) in 10 s\nVkResult is ERROR_DEVICE_LOST\n"), "radv/ps5: the GPU has not reached submission 12 (at 11) in 10 s")
        self.assertEqual(title_run.first_error("Converting\nFAIL: Forbidden syscall instruction at code offset 0x1\nInput: x\n"), "FAIL: Forbidden syscall instruction at code offset 0x1")
        self.assertEqual(title_run.first_error("all fine\n"), "")
        self.assertEqual(title_run.first_error("[notification] Welcome\n[notification] PICO-8: could not get access to /data.\nMake sure elfldr is running\n"), "[notification] PICO-8: could not get access to /data.")
        self.assertEqual(title_run.first_error("[notification] Welcome\nunhandled exception 'St13runtime_error'\n"), "unhandled exception 'St13runtime_error'")

    def test_run_logs_keep_stream_boundaries_for_diagnostics(self):
        stdout = self.root / "stdout.log"
        stderr = self.root / "stderr.log"
        stdout.write_bytes(b"progress update")
        stderr.write_bytes(b"[notification] stderr notification\n")
        stdout_bytes, stderr_bytes = stdout.read_bytes(), stderr.read_bytes()

        text = title_run.read_run_logs(self.root)

        self.assertEqual(text, "progress update\n[notification] stderr notification\n")
        self.assertEqual(title_run.first_error(text), "[notification] stderr notification")
        self.assertEqual(stdout.read_bytes(), stdout_bytes)
        self.assertEqual(stderr.read_bytes(), stderr_bytes)

        stdout.write_bytes(b"FA")
        stderr.write_bytes(b"TAL: abort()\n")
        self.assertEqual(title_run.first_error(title_run.read_run_logs(self.root)), "")

        stdout.write_bytes(b"FAIL: real stdout error")
        stderr.write_bytes(b"[notification] later stderr notification\n")
        self.assertEqual(title_run.first_error(title_run.read_run_logs(self.root)), "FAIL: real stdout error")

    def test_warning_counts(self):
        text = "[gpu] storage image 0x1 destroyed with GPU results pending\n" * 2
        self.assertEqual(title_run.warning_counts(text)["destroyed with GPU results pending"], 2)

    def test_first_error_reports_a_libcxxabi_termination(self):
        text = ("[debug:0] [HUI] program blur built in 5 ms\n"
                "libc++abi: terminating due to uncaught exception of type AgcDriver::VulkanUnavailable: Vulkan loader: Failed loading libvulkan.1.dylib\n")
        self.assertEqual(title_run.first_error(text), "libc++abi: terminating due to uncaught exception of type AgcDriver::VulkanUnavailable: Vulkan loader: Failed loading libvulkan.1.dylib")
        self.assertEqual(title_run.first_error("libc++abi: terminating\n"), "libc++abi: terminating")
        self.assertEqual(title_run.first_error("libc++abi: warning\nall fine\n"), "")
        self.assertEqual(title_run.first_error("libc++abi: terminating-handler\nFATAL: abort()\n"), "FATAL: abort()")
        self.assertEqual(title_run.first_error("libc++abi.dylib: terminating with uncaught exception of type std::runtime_error: lost\n"),
                         "libc++abi.dylib: terminating with uncaught exception of type std::runtime_error: lost")

    def test_first_error_reports_a_module_that_did_not_load(self):
        text = "[time] scheduler tick raised to 0.5 ms\nFailed to load module: libs/libSceSystemService.prx\nGetLastError: 127 - The specified procedure could not be found.\n"
        self.assertEqual(title_run.first_error(text), "Failed to load module: libs/libSceSystemService.prx")

    def test_first_error_reports_a_needed_module_the_loader_did_not_find(self):
        line = "work/PPSA00001/PPSA00001: error while loading shared libraries: libPlugin.prx: cannot open shared object file: No such file or directory"
        self.assertEqual(title_run.first_error(line + "\n"), line)

    def test_input_audit_skips_invalid_telemetry_lines(self):
        path = self.root / "aps5-summary.jsonl"
        good = '{"presents":10,"window":{"ms":1000},"gpu":"Good"}'
        cases = {
            "duplicate frames": '{"presents":20,"presents":30,"window":{"ms":1000}}',
            "non-object window": '{"presents":20,"window":[]}',
            "negative frame count": '{"presents":-20,"window":{"ms":1000}}',
            "negative duration": '{"presents":20,"window":{"ms":-1000}}',
            "numeric overflow": '{"presents":' + str(10**309) + ',"window":{"ms":1000}}',
            "non-finite duration": '{"presents":20,"window":{"ms":1e999}}',
            "oversized integer duration": '{"presents":20,"window":{"ms":' + str(10**400) + '}}',
            "missing duration with presents": '{"presents":20,"window":{}}',
            "zero duration with presents": '{"presents":20,"window":{"ms":0}}',
            "deep nesting": "[" * 20000 + "0" + "]" * 20000,
        }
        for label, invalid in cases.items():
            with self.subTest(label=label):
                path.write_text(good + "\n" + invalid, encoding="utf-8")
                result = title_run.read_summary(path)
                errors = result.pop("native_errors", None)
                self.assertEqual(result,
                                 {"presents": 10, "fps": 10.0, "gpu": "Good", "driver": "", "os": ""})
                if label in ("duplicate frames", "non-finite duration"):
                    self.assertEqual(errors, {"malformed_rows": 1})
                else:
                    self.assertIsNone(errors)

    def test_input_audit_ignores_non_text_telemetry_identity(self):
        path = self.root / "aps5-summary.jsonl"
        path.write_text(json.dumps({"presents": 10, "window": {"ms": 1000},
                                    "gpu": ["GPU"], "driver": "Driver", "os": {"name": "OS"}}), encoding="utf-8")
        self.assertEqual(title_run.read_summary(path),
                         {"presents": 10, "fps": 10.0, "gpu": "", "driver": "Driver", "os": ""})

    def test_input_audit_telemetry_bom_keeps_the_first_measurement(self):
        path = self.root / "aps5-summary.jsonl"
        path.write_text('{"presents":10,"window":{"ms":1000}}', encoding="utf-8-sig")
        self.assertEqual(title_run.read_summary(path)["fps"], 10.0)

    def test_input_audit_run_report_handles_malformed_or_bom_json(self):
        path = self.root / "anyps5-report.json"
        cases = {
            "duplicate report fields": '{"format":"anyps5-report","run":{},"run":{"averageFps":90}}',
            "nested report overflow": "[" * 20000 + "0" + "]" * 20000,
            "non-finite report measurement": '{"format":"anyps5-report","run":{"averageFps":1e999}}',
        }
        for label, payload in cases.items():
            with self.subTest(label=label):
                path.write_text(payload, encoding="utf-8")
                self.assertIsNone(title_run.read_report(path))
        with self.subTest(label="BOM report"):
            path.write_text('{"format":"anyps5-report","run":{"averageFps":60}}', encoding="utf-8-sig")
            self.assertEqual(title_run.read_report(path)["averageFps"], 60)

    def test_read_summary(self):
        path = self.root / "aps5-summary.jsonl"
        lines = [{"presents": 300, "window": {"ms": 10000}, "gpu": "A", "driver": "1", "os": "W"},
                 {"presents": 200, "window": {"ms": 10000}, "gpu": "B", "driver": "2", "os": "W"}]
        path.write_text("".join(json.dumps(line) + "\n" for line in lines), encoding="utf-8")
        self.assertEqual(title_run.read_summary(path), {"presents": 500, "fps": 25.0, "gpu": "B", "driver": "2", "os": "W"})
        path.write_text(path.read_text(encoding="utf-8") + '{"presents": 3', encoding="utf-8")
        self.assertEqual(title_run.read_summary(path)["presents"], 500)
        path.write_text(path.read_text(encoding="utf-8") + "\n[1, 2]\n", encoding="utf-8")
        self.assertEqual(title_run.read_summary(path)["presents"], 500)
        self.assertEqual(title_run.read_summary(self.root / "missing.jsonl")["presents"], 0)

    def test_periodic_presents_are_not_recounted_by_capture_windows(self):
        identity = {"gpu": "GPU", "driver": "Driver", "os": "OS"}
        first = dict(identity, interval_start_s=0, interval_end_s=10, presents=100, window={"ms": 10000})
        second = dict(identity, interval_start_s=10, interval_end_s=20, presents=300, window={"ms": 10000})
        capture = dict(identity, presents=300, window={"ms": 10000}, trace="aps5-trace-window.json.gz")
        path = self.root / "aps5-summary.jsonl"
        for rows in ([capture, first, second], [first, capture, second], [first, second, capture]):
            with self.subTest(capture_position=rows.index(capture)):
                path.write_text("\n".join(map(json.dumps, rows)), encoding="utf-8")
                self.assertEqual(title_run.read_summary(path), dict(identity, presents=400, fps=20.0))

    def test_malformed_periodic_rows_do_not_hide_valid_capture_measurements(self):
        path = self.root / "aps5-summary.jsonl"
        identity = {"gpu": "GPU", "driver": "Driver", "os": "OS"}
        capture = dict(identity, presents=300, window={"ms": 10000}, trace="capture.json.gz")
        malformed = [
            {"interval_start_s": None},
            {"interval_start_s": 10, "interval_end_s": 0, "presents": 100, "window": {"ms": 10000}},
            {"interval_start_s": 0, "presents": 100, "window": {"ms": 10000}},
            {"interval_start_s": 0, "interval_end_s": 10, "window": {"ms": 10000}},
            {"interval_start_s": 0, "interval_end_s": 10, "presents": 100, "window": {}},
            {"interval_start_s": True, "interval_end_s": 10, "presents": 100, "window": {"ms": 10000}},
        ]
        for marker in malformed:
            with self.subTest(marker=marker):
                for rows in ([capture, marker], [marker, capture]):
                    path.write_text("\n".join(map(json.dumps, rows)), encoding="utf-8")
                    self.assertEqual(title_run.read_summary(path),
                                     dict(identity, presents=300, fps=30.0))

    def test_fractional_periodic_endpoints_are_valid(self):
        path = self.root / "aps5-summary.jsonl"
        identity = {"gpu": "GPU", "driver": "Driver", "os": "OS"}
        intervals = [dict(identity, interval_start_s=0.25, interval_end_s=10.25,
                          presents=300, window={"ms": 10000}),
                     dict(identity, interval_start_s=10.25, interval_end_s=20.5,
                          presents=500, window={"ms": 10250})]
        path.write_text("\n".join(map(json.dumps, intervals)), encoding="utf-8")
        self.assertEqual(title_run.read_summary(path), dict(identity, presents=800, fps=39.5))

    def test_unicode_separators_inside_title_names_keep_periodic_measurements(self):
        path = self.root / "aps5-summary.jsonl"
        identity = {"gpu": "GPU", "driver": "Driver", "os": "OS"}
        for separator in ("\u0085", "\u2028", "\u2029"):
            with self.subTest(separator=repr(separator)):
                title = f"Main title{separator}Subtitle"
                intervals = [dict(identity, title=title, interval_start_s=start, interval_end_s=start + 10,
                                  presents=presents, window={"ms": 10000})
                             for start, presents in ((0, 300), (10, 500))]
                path.write_text("".join(json.dumps(row, ensure_ascii=False) + "\n" for row in intervals), encoding="utf-8")
                self.assertEqual(title_run.read_summary(path), dict(identity, presents=800, fps=40.0))

    def test_empty_periodic_window_does_not_fall_back_to_capture_frames(self):
        path = self.root / "aps5-summary.jsonl"
        interval = {"interval_start_s": 0, "interval_end_s": 10, "presents": 0, "window": {"ms": 10000}}
        capture = {"presents": 300, "window": {"ms": 10000}, "trace": "capture.json.gz"}
        path.write_text("\n".join(map(json.dumps, [interval, capture])), encoding="utf-8")
        self.assertEqual(title_run.read_summary(path), {"presents": 0, "fps": 0.0, "gpu": "", "driver": "", "os": ""})

    def test_capture_only_summary_remains_available(self):
        path = self.root / "aps5-summary.jsonl"
        capture = {"presents": 300, "window": {"ms": 10000}, "trace": "capture.json.gz", "gpu": "A", "driver": "1", "os": "W"}
        path.write_text(json.dumps(capture), encoding="utf-8")
        self.assertEqual(title_run.read_summary(path), {"presents": 300, "fps": 30.0, "gpu": "A", "driver": "1", "os": "W"})

    def test_frame_is_uniform(self):
        black = bmp(self.root / "black.bmp", 8, 4, lambda x, y: (0, 0, 0))
        noisy = bmp(self.root / "noisy.bmp", 8, 4, lambda x, y: (3, 2, 1) if x < 7 else (200, 200, 200))
        nearly = bmp(self.root / "nearly.bmp", 8, 4, lambda x, y: (x, 0, 0))
        self.assertTrue(title_run.frame_is_uniform(black))
        self.assertFalse(title_run.frame_is_uniform(noisy))
        self.assertTrue(title_run.frame_is_uniform(nearly))
        truncated = self.root / "truncated.bmp"
        truncated.write_bytes(black.read_bytes()[:40])
        self.assertIsNone(title_run.frame_is_uniform(truncated))
        cut = self.root / "cut.bmp"
        cut.write_bytes(noisy.read_bytes()[:-20])
        self.assertIsNone(title_run.frame_is_uniform(cut))

    def test_blank_classification_uses_channel_ranges_in_both_bmp_orientations(self):
        rows = [[(16, 16, 16)], [(0, 0, 0)], [(8, 8, 8)]]
        for top_down in (True, False):
            with self.subTest(top_down=top_down):
                frame = bmp_rows(self.root / f"orientation-{top_down}.bmp", rows, top_down=top_down)
                self.assertFalse(title_run.frame_is_uniform(frame, tolerance=8))

    def test_blank_threshold_is_inclusive_and_alpha_is_ignored(self):
        rows = [[(16, 24, 32)], [(8, 16, 24)], [(12, 20, 28)]]
        for top_down in (True, False):
            with self.subTest(top_down=top_down):
                frame = bmp_rows(self.root / f"threshold-{top_down}.bmp", rows, top_down=top_down)
                self.assertTrue(title_run.frame_is_uniform(frame, tolerance=8))
        alpha = bmp_rows(self.root / "alpha.bmp", [[(8, 16, 24, 0), (8, 16, 24, 255)]])
        self.assertTrue(title_run.frame_is_uniform(alpha, tolerance=8))

    def test_malformed_bmp_headers_are_unreadable(self):
        frame = bmp(self.root / "frame.bmp", 8, 4, lambda x, y: (0, 0, 0))
        original = frame.read_bytes()
        mutations = (
            ("signature", 0, b"ZZ"),
            ("pixel offset", 10, struct.pack("<I", 12)),
            ("DIB size", 14, struct.pack("<I", 12)),
            ("zero width", 18, struct.pack("<i", 0)),
            ("negative width", 18, struct.pack("<i", -8)),
            ("zero height", 22, struct.pack("<i", 0)),
            ("planes", 26, struct.pack("<H", 2)),
            ("compression", 30, struct.pack("<I", 1)),
        )
        for label, offset, value in mutations:
            with self.subTest(label=label):
                data = bytearray(original)
                data[offset:offset + len(value)] = value
                frame.write_bytes(data)
                self.assertIsNone(title_run.frame_is_uniform(frame))

    def test_unsupported_frame_bit_depth_is_unreadable(self):
        frame = bmp(self.root / "unsupported.bmp", 8, 4, lambda x, y: (0, 0, 0))
        data = bytearray(frame.read_bytes()) + bytes(128)
        for bits in (25, 31, 33, 39, 40, 48, 64):
            with self.subTest(bits=bits):
                struct.pack_into("<H", data, 28, bits)
                frame.write_bytes(data)
                uniform = title_run.frame_is_uniform(frame)
                self.assertIsNone(uniform)
                self.assertEqual(title_run.classify(True, None, 1.0, True, uniform), "frame-unreadable")

    def test_24_bit_frames_ignore_row_padding(self):
        frame = self.root / "24bit.bmp"
        for pixels, uniform in ((bytes(9), True), (bytes(6) + bytes((255, 255, 255)), False)):
            with self.subTest(uniform=uniform):
                rows = (pixels + bytes((255, 255, 255))) * 2
                header = struct.pack("<2sIHHI", b"BM", 54 + len(rows), 0, 0, 54)
                info = struct.pack("<IiiHHIIiiII", 40, 3, 2, 1, 24, 0, len(rows), 0, 0, 0, 0)
                frame.write_bytes(header + info + rows)
                self.assertIs(title_run.frame_is_uniform(frame), uniform)
                outcome = "blank" if uniform else "rendering"
                self.assertEqual(title_run.classify(True, None, 1.0, True, uniform), outcome)

    def test_classify_reads_the_last_frame(self):
        uniform = bmp(self.root / "uniform.bmp", 8, 4, lambda x, y: (9, 9, 9))
        varied = bmp(self.root / "varied.bmp", 8, 4, lambda x, y: (x * 30, y * 60, 0))
        truncated = self.root / "truncated.bmp"
        truncated.write_bytes(varied.read_bytes()[:-20])
        for frame, outcome in ((uniform, "blank"), (varied, "rendering"), (truncated, "frame-unreadable")):
            self.assertEqual(title_run.classify(True, None, 5.0, True, title_run.frame_is_uniform(frame)), outcome, frame.name)

    def test_classify(self):
        cases = [
            ((False, None, None, False, None), "relink-failed"),
            ((True, 3221226505, None, False, None), "crashed"),
            ((True, 0, None, False, None), "exited"),
            ((True, None, None, False, None), "stalled"),
            ((True, None, 25.0, True, False), "stalled"),
            ((True, None, 5.0, False, None), "stalled"),
            ((True, None, 5.0, True, True), "blank"),
            ((True, None, 5.0, True, False), "rendering"),
            ((True, None, 5.0, True, None), "frame-unreadable"),
        ]
        for arguments, outcome in cases:
            self.assertEqual(title_run.classify(*arguments), outcome, arguments)

    def test_stall_requires_a_full_observation_when_no_summary_exists(self):
        for seconds, expected in ((1, "incomplete"), (3, "incomplete"), (9, "incomplete"),
                                  (10, "incomplete"), (19.96, "incomplete"), (19.999, "incomplete"),
                                  (20, "stalled"), (20.001, "stalled"), (21, "stalled")):
            for framed in (False, True):
                with self.subTest(seconds=seconds, framed=framed):
                    self.assertEqual(title_run.classify(True, None, None, framed, False, seconds), expected)

    def test_short_observation_preserves_exit_and_recorded_frame_outcomes(self):
        for arguments, expected in (((False, None, None, False, None, 1), "relink-failed"),
                                    ((True, 0, None, False, None, .1), "exited"),
                                    ((True, 7, None, True, False, .1), "crashed"),
                                    ((True, None, 1, True, False, 3), "rendering"),
                                    ((True, None, 1, True, True, 3), "blank"),
                                    ((True, None, 1, True, None, 3), "frame-unreadable"),
                                    ((True, None, 25, True, False, 3), "stalled")):
            with self.subTest(arguments=arguments):
                self.assertEqual(title_run.classify(*arguments), expected)


def run(outcome, cache="cold", fps=0.0, error=""):
    return {"outcome": outcome, "cache": cache, "fps": fps, "first_error": error}


def summary(titles):
    return {"build": {"commit": "abc1234", "dirty": False, "note": "main + #6814"},
            "machine": {"os": "Windows 11", "gpu": "Radeon 860M", "driver": "32.0.13058.8001", "cpu": "Ryzen AI 7 350"},
            "runs": 2, "seconds": 60, "titles": titles}


class NativeProvenanceTests(unittest.TestCase):
    def test_non_string_format_cannot_discard_a_conflicting_summary_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            clean = {"commit": "a" * 12, "dirty": False, "presents": 60, "window": {"ms": 1000}}
            for declared_format in [None, 7, [], ""]:
                conflicting = dict(clean, commit="b" * 12, format=declared_format)
                path.write_text("\n".join(map(json.dumps, [clean, conflicting])), encoding="utf-8")
                parsed = title_run.read_summary(path)
                native = {"native": {"summary": parsed.get("native", [])}}
                with self.subTest(format=declared_format):
                    self.assertEqual(title_run.title_run_provenance.qualification(native,
                        {"commit": "a" * 40, "dirty": False})["status"], "conflicting")

    def test_capture_identity_is_kept_when_only_periodic_frames_are_counted(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            periodic = {"commit": "a" * 12, "dirty": False, "interval_start_s": 0, "interval_end_s": 1, "presents": 60, "window": {"ms": 1000}}
            capture = {"commit": "b" * 12, "dirty": False, "presents": 1000, "window": {"ms": 1000}}
            incomplete = periodic.copy()
            del incomplete["interval_end_s"]
            for row, expected in ((periodic, 60.0), (incomplete, 1000.0)):
                with self.subTest(row=row):
                    path.write_text("\n".join(map(json.dumps, [row, capture])), encoding="utf-8")
                    parsed = title_run.read_summary(path)
                    self.assertEqual(parsed["fps"], expected)
                    run = {"native": {"summary": parsed.get("native", [])}}
                    result = title_run.title_run_provenance.qualification(run, {"commit": "a" * 40, "dirty": False})
                    self.assertEqual(result["status"], "conflicting")

    def test_integer_dirty_cannot_merge_with_false_during_summary_deduplication(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "summary.jsonl"
            path.write_text("\n".join(json.dumps({"commit": "a" * 12, "dirty": value}) for value in [False, 0]), encoding="utf-8")
            parsed = title_run.read_summary(path)
            result = title_run.title_run_provenance.qualification({"native": {"summary": parsed.get("native", [])}},
                                                                 {"commit": "a" * 40, "dirty": False})
            self.assertEqual(result["status"], "unknown")

    def test_legacy_summary_still_compares_metrics_with_unknown_native_provenance(self):
        legacy = summary({"PPSA00001": {"name": "Fixture", "version": "1", "runs": [run("rendering", fps=60)]}})
        compared = json.loads(title_run.compare_json(legacy, legacy))["titles"]["PPSA00001"]
        self.assertEqual(compared["fps"], {"before": 60, "now": 60})
        self.assertEqual(compared["provenance"]["now"]["status"], "unknown")
        self.assertIn("unknown", title_run.render_markdown(legacy))

    def test_report_only_clean_identity_and_unknown_or_modified_sources(self):
        observed = {"native": {"report": {"commit": "a" * 40, "modified": False}}}
        for source, expected in [({"commit": "a" * 12, "dirty": False}, "matched"),
                                 ({"commit": "a" * 12, "dirty": True}, "source-modified"),
                                 ({"commit": "a" * 12, "dirty": 0}, "unknown"), ({}, "unknown")]:
            with self.subTest(source=source):
                self.assertEqual(title_run.title_run_provenance.qualification(observed, source)["status"], expected)


@unittest.skipUnless(os.name == "posix", "executable script fixture requires POSIX")
class NativeProvenanceFlowTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="anyps5-native-provenance-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.source = self.root / "source"
        self.source.mkdir()
        subprocess.run(["git", "init", "-q", str(self.source)], check=True, capture_output=True)
        subprocess.run(["git", "-C", str(self.source), "-c", "user.name=Fixture", "-c", "user.email=fixture@invalid",
                        "-c", "commit.gpgsign=false", "-c", f"core.hooksPath={os.devnull}",
                        "commit", "-q", "--allow-empty", "-m", "test: source identity"], check=True, capture_output=True)
        self.commit = subprocess.check_output(["git", "-C", str(self.source), "rev-parse", "HEAD"], text=True).strip()

    def run_fixture(self, identities, report, summary_rows=(), report_text=None):
        build = self.root / "build"
        relinker = build / "core/relinker/relinker"
        relinker.parent.mkdir(parents=True)
        (build / "core/libs/libs").mkdir(parents=True)
        for name in ("libmimalloc.so", "libmimalloc.dylib"):
            (build / "core/libs/libs" / name).write_bytes(name.encode("utf-8"))
        (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={self.source}\n", encoding="utf-8")
        native = relinker.with_name("native.py")
        native.write_text("#!" + sys.executable + "\n" + '''import json, os, struct, time
from pathlib import Path
evidence = json.loads(os.environ["FIXTURE_NATIVE_EVIDENCE"])
rows = []
for index, identity in enumerate(evidence["summary"]):
    rows.append(dict(identity, interval_start_s=index, interval_end_s=index + 1,
                     presents=60, window={"ms": 1000}, gpu="Fixture GPU", driver="Fixture driver", os="Fixture OS"))
serialized = [json.dumps(row) for row in rows] + evidence["summary_rows"]
Path(os.environ["APS5_TRACE_DIR"], "aps5-summary.jsonl").write_text("\\n".join(serialized), encoding="utf-8")
document = {"format": "anyps5-report", "version": 1, "anyps5": evidence["report"], "run": {"averageFps": 60.0}}
Path("anyps5-report.json").write_text(evidence["report_text"] if evidence["report_text"] is not None else json.dumps(document), encoding="utf-8")
pixels = bytes([0, 0, 0, 255, 255, 255, 255, 255])
Path("frame_1.bmp").write_bytes(struct.pack("<2sIHHI", b"BM", 62, 0, 0, 54) +
    struct.pack("<IiiHHIIiiII", 40, 2, -1, 1, 32, 0, 8, 0, 0, 0, 0) + pixels)
print("host CPU Fixture CPU: has fixture features", flush=True)
time.sleep(60)
''', encoding="utf-8")
        relinker.write_text("#!" + sys.executable + "\nimport os, shutil, sys\nfrom pathlib import Path\n"
                            "target = Path(sys.argv[-1])\nshutil.copyfile(Path(__file__).with_name('native.py'), target)\n"
                            "target.chmod(0o700)\n", encoding="utf-8")
        relinker.chmod(0o700)
        package = self.root / "games/PPSA00001"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").write_bytes(b"\x7fELF" + bytes(60))
        (package / "sce_sys/param.json").write_text(json.dumps({"titleId": "PPSA00001", "titleName": "Fixture", "contentVersion": "01.00"}), encoding="utf-8")
        titles = self.root / "titles.json"
        evidence = {"summary": identities, "report": report, "summary_rows": list(summary_rows), "report_text": report_text}
        titles.write_text(json.dumps({"PPSA00001": {"env": {"FIXTURE_NATIVE_EVIDENCE": json.dumps(evidence)}}}), encoding="utf-8")
        out = self.root / "out"
        command = [sys.executable, str(Path(title_run.__file__)), "--games", str(self.root / "games"),
                   "--build", str(build), "--titles", str(titles), "--out", str(out), "--runs", "1", "--seconds", "1", "PPSA00001"]
        completed = subprocess.run(command, capture_output=True, text=True, timeout=15)
        self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
        paths = list(out.glob("*/summary.json"))
        self.assertEqual(len(paths), 1, completed.stdout)
        summary = json.loads(paths[0].read_text(encoding="utf-8"))
        self.assertTrue(self.commit.startswith(summary["build"]["commit"]))
        run = summary["titles"]["PPSA00001"]["runs"][0]
        self.assertEqual(run["outcome"], "rendering", run)
        self.assertEqual(run["fps"], 60.0)
        return summary, run, paths[0], paths[0].with_name("summary.md").read_text(encoding="utf-8")

    def test_cli_comparison_retains_real_metrics_but_qualifies_changed_content(self):
        previous, native, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
                                                           {"commit": self.commit, "modified": False})
        previous["titles"]["PPSA00001"]["version"] = "older-content"
        previous["titles"]["PPSA00001"]["runs"][0].update(outcome="blank", fps=10)
        path.write_text(json.dumps(previous), encoding="utf-8")
        command = [sys.executable, str(Path(title_run.__file__)), "--games", str(self.root / "games"),
                   "--build", str(self.root / "build"), "--titles", str(self.root / "titles.json"),
                   "--out", str(self.root / "out"), "--runs", "1", "--seconds", "1", "--compare", str(path), "--json", "PPSA00001"]
        completed = subprocess.run(command, capture_output=True, text=True, timeout=15)
        self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
        compared = json.loads(completed.stdout)["titles"]["PPSA00001"]
        self.assertEqual(compared["fps"], {"before": 10, "now": 60.0})
        self.assertIn("context", compared)
        self.assertEqual(compared["context"]["status"], "differing")
        self.assertEqual(compared["context"]["differences"], ["contentVersion"])
        self.assertEqual(compared["context"]["unknowns"], {"before": [], "now": []})
        self.assertEqual(compared["context"]["now"]["requestedSeconds"], 1)
        self.assertEqual(compared["provenance"]["now"]["status"], "matched")
        self.assertIn("written to", completed.stderr)
        reports = list((self.root / "out").glob("*/summary.md"))
        self.assertEqual(len(reports), 2)
        latest = next(report for report in reports if report.parent != path.parent).read_text(encoding="utf-8")
        self.assertNotIn("Improvements", latest)
        self.assertIn("differences: contentVersion", latest)
        self.assertIn("exploratory", latest)

    def assert_qualification(self, summary, status):
        compared = json.loads(title_run.compare_json(summary, summary))["titles"]["PPSA00001"]
        self.assertIn("provenance", compared)
        self.assertEqual(compared["provenance"]["now"]["status"], status)
        self.assertIn(status, "\n".join(title_run.render_compare({"PPSA00001": compared})))

    def test_stale_native_binary_is_retained_and_rejected_by_bisect(self):
        import performance_bisect
        native = "b" * 40
        summary, run, path, markdown = self.run_fixture([{"commit": native[:12], "dirty": False}], {"commit": native, "modified": False})
        self.assertIn("native", run)
        self.assertEqual(run["native"]["summary"][0]["commit"], native[:12])
        self.assertEqual(run["native"]["report"], {"commit": native, "modified": False})
        self.assert_qualification(summary, "mismatch")
        self.assertIn("source checkout", markdown.lower())
        self.assertIn("mismatch", markdown)
        with self.assertRaisesRegex(ValueError, "native.*mismatch"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)

    def test_matching_native_identity_reaches_comparison_and_bisect(self):
        import performance_bisect
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}], {"commit": self.commit, "modified": False})
        self.assert_qualification(summary, "matched")
        self.assertEqual(performance_bisect.sample_summary(path, "PPSA00001", self.commit)["fps"], 60.0)
        self.assertIn("matched", markdown)

    def test_unknown_native_identity_does_not_certify_source_commit(self):
        import performance_bisect
        summary, run, path, markdown = self.run_fixture([{"commit": "unknown", "dirty": None}], {"commit": None, "modified": None})
        self.assert_qualification(summary, "unknown")
        self.assertIn("unknown", markdown)
        with self.assertRaisesRegex(ValueError, "native.*unknown"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)

    def test_modified_report_components_override_clean_trace(self):
        import performance_bisect
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}], {"commit": self.commit, "modified": True})
        self.assert_qualification(summary, "modified")
        with self.assertRaisesRegex(ValueError, "native.*modified"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)

    def test_conflicting_report_does_not_choose_the_source_matching_commit(self):
        summary, run, path, markdown = self.run_fixture([{"commit": "b" * 12, "dirty": False}], {"commit": self.commit, "modified": False})
        self.assert_qualification(summary, "conflicting")

    def test_earlier_conflicting_periodic_identity_is_not_overwritten(self):
        summary, run, path, markdown = self.run_fixture([{"commit": "b" * 12, "dirty": False},
            {"commit": self.commit[:12], "dirty": False}], {"commit": self.commit, "modified": False})
        self.assert_qualification(summary, "conflicting")
        self.assertEqual(len(run["native"]["summary"]), 2)

    def test_truncated_trace_record_cannot_certify_the_matching_intervals(self):
        import performance_bisect
        broken = '{"commit":"bbbbbbbbbbbb","dirty":false,"interval_start_s":1,'
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, summary_rows=[broken])
        with self.assertRaisesRegex(ValueError, "native.*unknown"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)
        self.assert_qualification(summary, "unknown")
        self.assertEqual(run["native"]["summary_errors"], {"malformed_rows": 1})
        self.assertNotIn("bbbbbbbbbbbb", json.dumps(run["native"]))
        self.assertIn("unknown", markdown)

    def test_protocol_tagged_non_object_rows_cannot_certify_the_valid_intervals(self):
        import performance_bisect
        rows = ['"aps5-bench/1"', '["aps5-bench/1",null]',
                '[{"format":"aps5-bench/1","commit":"bbbbbbbbbbbb","dirty":false}]']
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, summary_rows=rows)
        with self.assertRaisesRegex(ValueError, "native.*unknown"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)
        self.assert_qualification(summary, "unknown")
        self.assertEqual(run["native"]["summary_errors"], {"non_object_rows": len(rows)})
        self.assertNotIn("bbbbbbbbbbbb", json.dumps(run["native"]))
        self.assertIn("unknown", markdown)

    def test_ordinary_log_records_outside_the_summary_protocol_do_not_taint_native_identity(self):
        import performance_bisect
        logs = ['worker started', '[notification] ordinary message',
                '[]', 'null', 'true', '7', '"worker ready"', '[1,2,3]',
                '"status mentions aps5-bench/1"', '["info","aps5-bench/1"]',
                '[{"format":"app-log","commit":"bbbbbbbbbbbb"}]',
                '[{"details":{"format":"aps5-bench/1","commit":"bbbbbbbbbbbb"}}]',
                '{"level":"info","message":"ordinary JSON log"}',
                '{"format":"application-log","commit":"bbbbbbbbbbbb","dirty":false,"message":"source log"}',
                '{"format":"aps5-log/1","commit":"bbbbbbbbbbbb","dirty":false,"message":"ordinary native log"}', '']
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, summary_rows=logs)
        self.assertEqual(performance_bisect.sample_summary(path, "PPSA00001", self.commit)["fps"], 60.0)
        self.assert_qualification(summary, "matched")
        self.assertFalse(run["native"].get("summary_errors"))

    def test_damaged_summary_prefix_cannot_certify_matching_native_identity(self):
        import performance_bisect
        rows = ['x{"commit":"bbbbbbbbbbbb","dirty":false}',
                'x{"format":"aps5-bench/1","commit":"bbbbbbbbbbbb","dirty":false}',
                '[INFO] {"format":"aps5-bench/1","commit":"bbbbbbbbbbbb","dirty":false}']
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, summary_rows=rows)
        self.assert_qualification(summary, "unknown")
        self.assertEqual(run["native"]["summary_errors"], {"malformed_rows": 3})
        self.assertNotIn("bbbbbbbbbbbb", json.dumps(run["native"]))
        self.assertIn("unknown", markdown)
        with self.assertRaisesRegex(ValueError, "native.*unknown"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)

    def test_truncated_ordinary_json_logs_do_not_taint_matching_native_identity(self):
        import performance_bisect
        rows = ['{"level":"info","message":',
                '{"format":"aps5-log/1","commit":"bbbbbbbbbbbb","dirty":false,',
                '{"level":"info","details":{"commit":"bbbbbbbbbbbb","dirty":false},"message":',
                'x{"format":"application-log","commit":"bbbbbbbbbbbb","dirty":false,',
                '[2026-11-22 20:12:00] renderer ready', '[1/4] loading modules',
                '[1, 2,', '"ordinary truncated log',
                '[2026-11-22 20:12:00] {"format":"other/1","commit":"bbbbbbbbbbbb"}',
                '[INFO] {"level":"info","details":{"commit":"bbbbbbbbbbbb"},"message":']
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, summary_rows=rows)
        self.assert_qualification(summary, "matched")
        self.assertFalse(run["native"].get("summary_errors"))
        self.assertIn("matched", markdown)
        self.assertEqual(performance_bisect.sample_summary(path, "PPSA00001", self.commit)["fps"], 60.0)

    def test_malformed_report_does_not_qualify_from_clean_trace_alone(self):
        import performance_bisect
        summary, run, path, markdown = self.run_fixture([{"commit": self.commit[:12], "dirty": False}],
            {"commit": self.commit, "modified": False}, report_text='{"format":"anyps5-report","anyps5":')
        self.assertIsNone(run["report"])
        self.assert_qualification(summary, "unknown")
        with self.assertRaisesRegex(ValueError, "native.*unknown"):
            performance_bisect.sample_summary(path, "PPSA00001", self.commit)


class ReportTests(unittest.TestCase):
    def test_incomplete_observations_are_visible_without_a_progress_rank(self):
        incomplete = run("incomplete", fps=0.0)
        incomplete["reason"] = "no summary before the stall observation window"
        for other in ("rendering", "stalled", "incomplete", "crashed"):
            for reverse in (False, True):
                title = {"name": "Fixture", "version": "1.00", "seconds": 3, "missing_content": []}
                before = summary({"PPSA00001": {**title, "runs": [run(other)]}})
                now = summary({"PPSA00001": {**title, "runs": [copy.deepcopy(incomplete)]}})
                for item in (before, now):
                    item["driver_cache"] = "isolated"
                if reverse:
                    before, now = now, before
                with self.subTest(other=other, reverse=reverse):
                    self.assertEqual(title_run.compare(now, before), ([], []))
                    compared = json.loads(title_run.compare_json(now, before))["titles"]["PPSA00001"]
                    side = "before" if reverse else "now"
                    self.assertEqual(compared["outcomes"][side], "incomplete")
                    self.assertIsNone(compared["fps"][side])
                    self.assertEqual(compared["context"]["status"], "matched")
                    self.assertIn("provenance", compared)
                    markdown = title_run.render_markdown(now, before)
                    self.assertNotIn("Regressions", markdown)
                    self.assertNotIn("Improvements", markdown)
                    self.assertIn("incomplete", markdown)
        for other in ("rendering", "crashed"):
            mixed = [incomplete, run(other, "warm", 60.0)]
            self.assertEqual(title_run.worst(mixed), "incomplete")
            self.assertEqual(title_run.worst_recorded(mixed), "incomplete")
            self.assertIn("incomplete", title_run.cell(mixed, "cold"))
            self.assertIn("incomplete 1/2", title_run.cell([incomplete, run(other)], "cold"))
        visible = summary({"PPSA00001": {"name": "Fixture", "version": "1.00", "runs": [incomplete]}})
        markdown = title_run.render_markdown(visible)
        self.assertIn("not recorded", markdown)
        self.assertIn(incomplete["reason"], markdown)

    def test_cell(self):
        runs = [run("crashed"), run("rendering", "warm"), run("crashed", "warm")]
        self.assertEqual(title_run.cell(runs, "cold"), "crashed")
        self.assertEqual(title_run.cell(runs, "warm"), "crashed 1/2, rendering 1/2")
        self.assertEqual(title_run.cell([run("rendering", "warm"), run("rendering", "warm")], "warm"), "rendering 2/2")
        self.assertEqual(title_run.cell([run("rendering")], "warm"), "-")

    def test_worst_and_compare(self):
        now = summary({"PPSA85300": {"name": "Light", "version": "0.4", "runs": [run("crashed"), run("crashed", "warm")]},
                       "PPSA97358": {"name": "XPSemu", "version": "A2.1", "runs": [run("rendering"), run("rendering", "warm")]}})
        before = summary({"PPSA85300": {"name": "Light", "version": "0.4", "runs": [run("rendering"), run("rendering", "warm")]},
                          "PPSA97358": {"name": "XPSemu", "version": "A2.1", "runs": [run("stalled"), run("stalled", "warm")]}})
        for item in (before, now):
            item["driver_cache"] = "isolated"
            for title in item["titles"].values():
                title.update(seconds=60, missing_content=[])
        self.assertEqual(title_run.worst(now["titles"]["PPSA85300"]["runs"]), "crashed")
        self.assertEqual(title_run.compare(now, before),
                         ([("PPSA85300", "rendering", "crashed")], [("PPSA97358", "stalled", "rendering")]))

    def test_render_markdown(self):
        now = summary({"PPSA85300": {"name": "Light", "version": "0.4",
                                     "runs": [run("crashed", error="what(): unsupported MIB 1.1 | x"), run("rendering", "warm", 31.0)]}})
        before = summary({"PPSA85300": {"name": "Light", "version": "0.4", "runs": [run("rendering"), run("rendering", "warm")]}})
        for item in (before, now):
            item["driver_cache"] = "isolated"
            item["titles"]["PPSA85300"].update(seconds=60, missing_content=[])
        report = title_run.render_markdown(now, before)
        self.assertTrue(report.startswith("\n".join([
            "AnyPS5 `abc1234`, main + #6814. Windows 11, Radeon 860M, driver 32.0.13058.8001, CPU Ryzen AI 7 350. 2 runs per title, 60 s each.",
            "",
            "Build identity above records the source checkout. Native runtime identity is reported per run below.",
            "",
            "Regressions (recorded context matched): Light (PPSA85300) rendering -> crashed",
            "",
            "| Title | ID | Version | Cold | Warm | FPS | First error | Native runtime provenance | Before |",
            "|---|---|---|---|---|---|---|---|---|",
            "| Light | PPSA85300 | 0.4 | crashed | rendering | 31.0 | what(): unsupported MIB 1.1 \\| x | unknown; unknown | rendering |",
            "",
        ])))
        self.assertIn("| Title | ID | Measure | Before | Now |", report)
        self.assertNotIn("Before", title_run.render_markdown(now))
        now["machine"] = {"os": "", "gpu": "", "driver": "", "cpu": "Ryzen AI 7 350"}
        self.assertTrue(title_run.render_markdown(now).startswith("AnyPS5 `abc1234`, main + #6814. CPU Ryzen AI 7 350. 2 runs"))

    def test_render_markdown_keeps_literal_pipes_in_table_cells(self):
        now = summary({"PPSA85300": {"name": "Game | Deluxe", "version": "1 | preview",
                                     "runs": [run("crashed", error="shader | unavailable")]}})
        report = title_run.render_markdown(now, now)
        self.assertIn(r"| Game \| Deluxe | PPSA85300 | 1 \| preview |", report)
        self.assertIn(r"| shader \| unavailable | unknown | crashed |", report)
        self.assertIn(r"| Game \| Deluxe | PPSA85300 | FPS |", report)

    def test_render_markdown_states_the_run_length_of_the_titles(self):
        for lengths, stated in (((90, 90), "90 s each."), ((30, 120, 45), "30 to 120 s each.")):
            with self.subTest(lengths=lengths):
                now = summary({f"PPSA0000{index}": {"name": "Game", "version": "1", "seconds": seconds, "runs": [run("rendering")]}
                               for index, seconds in enumerate(lengths)})
                self.assertIn(f" 2 runs per title, {stated}\n", title_run.render_markdown(now))

    def test_render_markdown_skips_runs_without_an_error(self):
        now = summary({"PPSA01325": {"name": "Playroom", "version": "01.905.000",
                                     "runs": [run("stalled"), run("crashed", "warm", error="vkQueueSubmit recorder: Vulkan result -4")]}})
        self.assertIn("| stalled | crashed | 0.0 | vkQueueSubmit recorder: Vulkan result -4 |", title_run.render_markdown(now))

    def test_render_markdown_lists_missing_titles(self):
        now = summary({"PPSA85300": {"name": "Light", "version": "0.4", "runs": [run("rendering"), run("rendering", "warm")]}})
        before = summary({"PPSA85300": {"name": "Light", "version": "0.4", "runs": [run("rendering"), run("rendering", "warm")]},
                          "PPSA97358": {"name": "XPSemu", "version": "A2.1", "runs": [run("stalled"), run("stalled", "warm")]}})
        self.assertIn("Missing: XPSemu (PPSA97358)", title_run.render_markdown(now, before))

    def test_render_markdown_lists_titles_run_without_content(self):
        now = summary({"PPSA99010": {"name": "vkQuake", "version": "01.000.000", "missing_content": ["quake/pak0.pak"],
                                     "runs": [run("exited"), run("exited", "warm")]}})
        self.assertIn("\nRan without content: vkQuake (PPSA99010) quake/pak0.pak\n", title_run.render_markdown(now))
        self.assertNotIn("Ran without", title_run.render_markdown(summary({"PPSA99010": {"name": "vkQuake", "version": "1", "missing_content": [],
                                                                                         "runs": [run("exited")]}})))


def package(root, title_id, version="01.000.000", name="Game"):
    (root / "sce_sys").mkdir(parents=True)
    (root / "eboot.bin").write_bytes(b"\x7fELF" + bytes(60))
    params = {"titleId": title_id, "contentVersion": version,
              "localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": name}}}
    (root / "sce_sys/param.json").write_text(json.dumps(params), encoding="utf-8")
    return root


class AssetCopyTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.source = self.root / "source.bin"
        self.content = bytes(range(256)) * 256
        self.source.write_bytes(self.content)
        self.source.chmod(0o640)
        os.utime(self.source, ns=(1600000000000000000, 1600000000123456789))
        self.mode = stat.S_IMODE(self.source.stat().st_mode)
        self.mtime = self.source.stat().st_mtime_ns

    def require_reflink(self):
        import fcntl
        probe = self.root / "clone-probe"
        try:
            with self.source.open("rb") as source, probe.open("xb") as target:
                fcntl.ioctl(target.fileno(), getattr(fcntl, "FICLONE", 0x40049409), source.fileno())
        except OSError as error:
            self.skipTest(f"filesystem cannot clone regular files: {error}")

    def assert_source_unchanged(self):
        self.assertEqual(self.source.read_bytes(), self.content)
        self.assertEqual(stat.S_IMODE(self.source.stat().st_mode), self.mode)
        self.assertEqual(self.source.stat().st_mtime_ns, self.mtime)

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_link_tree_clones_assets_with_independent_bytes_and_metadata(self):
        import fcntl
        self.require_reflink()
        source = self.root / "pkg"
        (source / "nested").mkdir(parents=True)
        for name in ("overwrite", "append", "truncate", "chmod", "empty"):
            path = source / "nested" / name
            shutil.copy2(self.source, path)
            if name == "empty":
                path.write_bytes(b"")
        (source / "alias").symlink_to(self.source)
        (source / "sce_module").mkdir()
        (source / "sce_module/skipped").write_bytes(b"module")
        target = self.root / "app0"
        with unittest.mock.patch.dict(fcntl.__dict__), \
                unittest.mock.patch.object(title_run.shutil, "copy2", side_effect=AssertionError("ordinary copy was used")):
            fcntl.__dict__.pop("FICLONE", None)
            title_run.link_tree(source, target, {"sce_module"})
        self.assertFalse((target / "sce_module").exists())
        self.assertFalse((target / "alias").is_symlink())
        self.assertEqual((target / "alias").read_bytes(), self.content)
        for name in ("overwrite", "append", "truncate", "chmod", "empty"):
            with self.subTest(name=name):
                original, staged = source / "nested" / name, target / "nested" / name
                original_bytes, original_mode = original.read_bytes(), stat.S_IMODE(original.stat().st_mode)
                self.assertFalse(original.samefile(staged))
                self.assertEqual(staged.read_bytes(), original_bytes)
                self.assertEqual(stat.S_IMODE(staged.stat().st_mode), original_mode)
                self.assertEqual(staged.stat().st_mtime_ns, original.stat().st_mtime_ns)
                if name == "overwrite":
                    with staged.open("r+b") as stream:
                        stream.write(b"working")
                elif name == "append":
                    with staged.open("ab") as stream:
                        stream.write(b"working")
                elif name == "truncate":
                    with staged.open("r+b") as stream:
                        stream.truncate(10)
                elif name == "chmod":
                    staged.chmod(0o400)
                self.assertEqual(original.read_bytes(), original_bytes)
                self.assertEqual(stat.S_IMODE(original.stat().st_mode), original_mode)
        self.assert_source_unchanged()
        self.source.write_bytes(b"source later changed")
        self.assertEqual((target / "alias").read_bytes(), self.content)
        (target / "alias").write_bytes(b"changed alias")
        self.assertEqual(self.source.read_bytes(), b"source later changed")

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_prepare_clones_assets_and_preserves_module_staging(self):
        self.require_reflink()
        source = package(self.root / "pkg", "PPSA00001")
        (source / "nested").mkdir()
        asset = source / "nested/config.bin"
        asset.write_bytes(self.content)
        (source / "sce_module").mkdir()
        (source / "sce_module/libc.prx").write_bytes(b"\x7fELF" + bytes(60))
        build, work = self.root / "build", self.root / "work"
        (build / "core/libs/libs").mkdir(parents=True)
        (build / "core/libs/libs/libkernel.prx").write_bytes(b"runtime")
        (build / "core/libs/libs/libmimalloc.so").write_bytes(b"allocator runtime")
        work.mkdir()

        def convert(command, **kwargs):
            Path(command[-1]).write_bytes(b"converted")
            return subprocess.CompletedProcess(command, 0)

        with unittest.mock.patch.object(title_run.subprocess, "run", side_effect=convert), \
                unittest.mock.patch.object(title_run.shutil, "copy2", side_effect=AssertionError("ordinary copy was used")):
            title_run.prepare("PPSA00001", {"package": source}, {}, "linux", build, work)
        self.assertEqual((work / "input/sce_module/libc.prx").read_bytes(), b"\x7fELF" + bytes(60))
        self.assertEqual((work / "libs/libkernel.prx").read_bytes(), b"runtime")
        self.assertFalse((work / "app0/sce_module").exists())
        (work / "app0/nested/config.bin").write_bytes(b"working")
        self.assertEqual(asset.read_bytes(), self.content)

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_clone_errors_fall_back_after_partial_destination_writes(self):
        import fcntl
        for error in (errno.EOPNOTSUPP, errno.EXDEV, errno.EINVAL, errno.ENOTTY, errno.EPERM, errno.EIO):
            with self.subTest(error=error):
                target = self.root / str(error)

                def fail(destination, request, source):
                    os.write(destination, b"partial destination" * 10000)
                    raise OSError(error, "clone refused")

                with unittest.mock.patch.object(fcntl, "ioctl", side_effect=fail) as clone, \
                        unittest.mock.patch.object(title_run.shutil, "copy2", wraps=shutil.copy2) as fallback:
                    feature("copy_asset")(self.source, target)
                clone.assert_called_once()
                fallback.assert_called_once_with(self.source, target)
                self.assertEqual(target.read_bytes(), self.content)
                self.assertFalse(target.samefile(self.source))
                self.assertEqual(stat.S_IMODE(target.stat().st_mode), self.mode)
                self.assertEqual(target.stat().st_mtime_ns, self.mtime)
                self.assert_source_unchanged()

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_cross_filesystem_falls_back_to_an_independent_copy(self):
        import fcntl
        try:
            directory = tempfile.TemporaryDirectory(dir="/dev/shm")
        except OSError as error:
            self.skipTest(f"separate temporary filesystem unavailable: {error}")
        self.addCleanup(directory.cleanup)
        target = Path(directory.name) / "copied.bin"
        if target.parent.stat().st_dev == self.source.stat().st_dev:
            self.skipTest("temporary directory is not on a different filesystem")
        with unittest.mock.patch.object(fcntl, "ioctl", wraps=fcntl.ioctl) as clone, \
                unittest.mock.patch.object(title_run.shutil, "copy2", wraps=shutil.copy2) as fallback:
            feature("copy_asset")(self.source, target)
        clone.assert_called_once()
        fallback.assert_called_once_with(self.source, target)
        self.assertEqual(target.read_bytes(), self.content)
        self.assertEqual(stat.S_IMODE(target.stat().st_mode), self.mode)
        target.write_bytes(b"working")
        target.chmod(0o400)
        self.assert_source_unchanged()

    def test_other_platforms_use_copy2_without_importing_fcntl(self):
        for platform in ("win32", "darwin"):
            with self.subTest(platform=platform), unittest.mock.patch.object(sys, "platform", platform), \
                    unittest.mock.patch.dict(sys.modules, {"fcntl": None}), \
                    unittest.mock.patch.object(title_run.shutil, "copy2", wraps=shutil.copy2) as fallback:
                target = self.root / platform
                feature("copy_asset")(self.source, target)
                fallback.assert_called_once_with(self.source, target)
                self.assertEqual(target.read_bytes(), self.content)
                self.assertFalse(target.samefile(self.source))
                target.write_bytes(b"working")
                self.assert_source_unchanged()

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_missing_fcntl_uses_copy2(self):
        target = self.root / "copied.bin"
        with unittest.mock.patch.dict(sys.modules, {"fcntl": None}), \
                unittest.mock.patch.object(title_run.shutil, "copy2", wraps=shutil.copy2) as fallback:
            feature("copy_asset")(self.source, target)
        fallback.assert_called_once_with(self.source, target)
        self.assertEqual(target.read_bytes(), self.content)
        self.assert_source_unchanged()

    def test_existing_targets_keep_copy2_same_file_protection(self):
        target = self.root / "existing"
        target.write_bytes(b"old destination")
        feature("copy_asset")(self.source, target)
        self.assertEqual(target.read_bytes(), self.content)
        for name in ("hardlink", "symlink"):
            with self.subTest(name=name):
                alias = self.root / name
                try:
                    if name == "hardlink":
                        os.link(self.source, alias)
                    else:
                        alias.symlink_to(self.source)
                except (OSError, NotImplementedError) as error:
                    self.skipTest(f"{name} unavailable: {error}")
                with self.assertRaises((shutil.SameFileError, PermissionError)) as caught:
                    feature("copy_asset")(self.source, alias)
                if isinstance(caught.exception, PermissionError):
                    self.assertEqual(os.name, "nt")
                    self.assertEqual(getattr(caught.exception, "winerror", None), 32)
                self.assertEqual(alias.read_bytes(), self.content)
                self.assert_source_unchanged()
        with self.assertRaises((shutil.SameFileError, PermissionError)) as caught:
            feature("copy_asset")(self.source, self.source)
        if isinstance(caught.exception, PermissionError):
            self.assertEqual(os.name, "nt")
            self.assertEqual(getattr(caught.exception, "winerror", None), 32)
        self.assert_source_unchanged()

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_cloned_metadata_failure_propagates_without_copy_fallback(self):
        import fcntl
        self.require_reflink()
        target = self.root / "metadata-error"
        with unittest.mock.patch.object(title_run.shutil, "copystat", side_effect=PermissionError("metadata refused")), \
                unittest.mock.patch.object(title_run.shutil, "copy2", side_effect=AssertionError("metadata failure was hidden")):
            with self.assertRaisesRegex(PermissionError, "metadata refused"):
                feature("copy_asset")(self.source, target)
        self.assertFalse(target.samefile(self.source))
        self.assertEqual(target.read_bytes(), self.content)
        self.assert_source_unchanged()

    @unittest.skipUnless(sys.platform == "linux", "FIFO validation is POSIX-specific")
    def test_nonregular_and_missing_sources_keep_copy2_validation(self):
        import fcntl
        fifo = self.root / "fifo"
        os.mkfifo(fifo)
        with unittest.mock.patch.object(fcntl, "ioctl", side_effect=AssertionError("nonregular source was cloned")):
            with self.assertRaises(shutil.SpecialFileError):
                feature("copy_asset")(fifo, self.root / "out")
            with self.assertRaises(FileNotFoundError):
                feature("copy_asset")(self.root / "missing", self.root / "out")
        self.assertFalse((self.root / "out").exists())

    @unittest.skipUnless(sys.platform == "linux", "FICLONE is Linux-specific")
    def test_copy_fallback_failure_propagates_without_touching_source(self):
        import fcntl
        with unittest.mock.patch.object(fcntl, "ioctl", side_effect=OSError(errno.EXDEV, "different filesystem")), \
                unittest.mock.patch.object(title_run.shutil, "copy2", side_effect=PermissionError("copy refused")):
            with self.assertRaisesRegex(PermissionError, "copy refused"):
                feature("copy_asset")(self.source, self.root / "out")
        self.assert_source_unchanged()


class PreparationTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def test_replay_conflicts_are_rejected_before_the_default_run_group(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        out = self.root / "out"
        titles = self.root / "titles.json"
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        titles.write_text(json.dumps({"PPSA00001": {"pad": pad}}), encoding="utf-8")
        for replay in ("pad-record.txt", "pad-input.txt"):
            with self.subTest(replay=replay), patch.dict(os.environ, {"APS5_PAD_REPLAY": replay, "APS5_PAD_RECORD": "pad-record.txt"}), \
                    patch.object(title_run, "prepare", side_effect=AssertionError("unexpected preparation")), \
                    self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY"):
                title_run.main(["--games", str(self.root / "games"), "--out", str(out), "--titles", str(titles), "PPSA00001"])
        self.assertFalse(out.exists())

    def test_replay_group_checks_surviving_links_and_successors_before_preparation(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        out = self.root / "out"
        titles = self.root / "titles.json"
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        titles.write_text(json.dumps({"PPSA00001": {"pad": pad}}), encoding="utf-8")
        replay = self.root / "external"
        saved = self.root / "saved.txt"
        saved.write_bytes(b"previous")
        for parent in (self.root, out):
            (parent / "next").mkdir(parents=True)
            (parent / "next/main").touch()
        try:
            replay.symlink_to(out / "work/PPSA00001/record.txt")
            os.link(saved, self.root / "next/record.txt")
        except OSError as error:
            self.skipTest(f"links unavailable: {error}")
        for source, executable in ((str(replay), ""), ("../saved.txt", "../../next/main")):
            settings = {"APS5_PAD_REPLAY": source, "APS5_PAD_RECORD": "record.txt", "APS5_EBOOT": executable}
            with self.subTest(replay=source), patch.dict(os.environ, settings), \
                    patch.object(title_run, "prepare", side_effect=AssertionError("unexpected preparation")), \
                    self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
                title_run.main(["--games", str(self.root / "games"), "--out", str(out), "--titles", str(titles), "PPSA00001"])
        self.assertEqual(list(out.iterdir()), [out / "next"])
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_reset_work_removes_a_read_only_file(self):
        work = self.root / "work"
        (work / "cert_cache").mkdir(parents=True)
        cached = work / "cert_cache" / "CA_LIST.cer"
        cached.write_bytes(b"list")
        cached.chmod(stat.S_IREAD)
        title_run.reset_work(work)
        self.assertEqual(list(work.iterdir()), [])

    def test_a_running_title_is_left_alone(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        out = self.root / "out"
        marker = out / "work/PPSA00001/app0/eboot.bin"
        marker.parent.mkdir(parents=True)
        marker.write_bytes(b"running")
        held = title_run.lock_work(out / "work/PPSA00001.lock")
        self.addCleanup(held.close)
        self.assertIsNotNone(held)
        with self.assertRaisesRegex(SystemExit, "already running in .*: PPSA00001"):
            title_run.main(["--games", str(self.root / "games"), "--out", str(out), "PPSA00001"])
        self.assertEqual(marker.read_bytes(), b"running")
        held.close()
        again = title_run.lock_work(out / "work/PPSA00001.lock")
        self.assertIsNotNone(again)
        again.close()

    def test_busy_title_does_not_probe_recording_directory(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        out = self.root / "out"
        titles = self.root / "titles.json"
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        titles.write_text(json.dumps({"PPSA00001": {"pad": pad}}), encoding="utf-8")
        settings = {"APS5_PAD_REPLAY": str(self.root / "Pad.txt"), "APS5_PAD_RECORD": str(self.root / "pad.txt")}
        args = ["--games", str(self.root / "games"), "--out", str(out), "--titles", str(titles), "PPSA00001"]
        with patch.dict(os.environ, settings), patch("stubgen.case_insensitive_directory", return_value=True) as probe:
            with title_run.lock_work(out / "work/PPSA00001.lock"), self.assertRaisesRegex(SystemExit, "already running"):
                title_run.main(args)
            probe.assert_not_called()
            with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
                title_run.main(args)
            probe.assert_called_once_with(self.root.resolve())
        self.assertFalse((out / "work/PPSA00001").exists())

    def test_work_lock_failure_reports_the_path_and_error(self):
        title_id = "PPSA00001"
        games = self.root / "games"
        package(games / title_id, title_id)
        out = self.root / "out"
        lock = out.resolve() / "work" / f"{title_id}.lock"
        locking = "msvcrt.locking" if os.name == "nt" else "fcntl.flock"
        failure = OSError(errno.EINVAL, "filesystem does not support locking")

        with patch(locking, side_effect=failure), self.assertRaises(SystemExit) as message:
            title_run.main(["--games", str(games), "--out", str(out), title_id])

        self.assertIn(f"cannot acquire work lock {lock}", str(message.exception))
        self.assertIn(failure.strerror, str(message.exception))
        self.assertEqual(list(out.iterdir()), [out / "work"])

    def test_work_lock_is_released_with_a_retained_failure_traceback(self):
        title_id = "PPSA00001"
        package(self.root / "games" / title_id, title_id)
        out = self.root / "out"
        lock = out / "work" / f"{title_id}.lock"
        failure = SystemExit("git failed")

        def fail(*args):
            self.assertIsNone(title_run.lock_work(lock))
            raise failure

        try:
            with patch.object(title_run, "git", side_effect=fail):
                try:
                    title_run.main(["--games", str(self.root / "games"), "--out", str(out), title_id])
                except SystemExit as error:
                    self.assertIs(error, failure)
                else:
                    self.fail("the Git failure was not propagated")
            self.assertIsNotNone(failure.__traceback__)
            again = title_run.lock_work(lock)
            if again is not None:
                again.close()
            self.assertIsNotNone(again)
        finally:
            failure.__traceback__ = None

    def test_busy_title_releases_the_other_work_locks(self):
        first, second = "PPSA00001", "PPSA00002"
        for title_id in (first, second):
            package(self.root / "games" / title_id, title_id)
        out = self.root / "out"
        failure = None
        with title_run.lock_work(out / "work" / f"{second}.lock"):
            try:
                try:
                    title_run.main(["--games", str(self.root / "games"), "--out", str(out), first, second])
                except SystemExit as error:
                    failure = error
                self.assertIsNotNone(failure)
                self.assertIn(f": {second}", str(failure))
                again = title_run.lock_work(out / "work" / f"{first}.lock")
                if again is not None:
                    again.close()
                self.assertIsNotNone(again)
                self.assertIsNone(title_run.lock_work(out / "work" / f"{second}.lock"))
            finally:
                if failure is not None:
                    failure.__traceback__ = None

    def accepted_layout(self, build, *patches):
        stopped = RuntimeError("the layout was accepted")
        try:
            with contextlib.ExitStack() as stack:
                for active in (patch.object(title_run, "lock_work", side_effect=stopped), *patches):
                    stack.enter_context(active)
                with self.assertRaises(RuntimeError) as raised:
                    title_run.main(["--games", str(self.root / "games"), "--out", str(self.root / "out"), "--build", str(build), "PPSA00001"])
            self.assertIs(raised.exception, stopped)
        finally:
            stopped.__traceback__ = None

    def test_a_build_directory_removed_during_the_layout_check_is_skipped(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        build = self.root / "build"
        gone = build / "core/relinker/test-temp/gone"
        gone.mkdir(parents=True)
        (build / "core/libs/libs").mkdir(parents=True)
        scandir = os.scandir

        def scan(path=".", *args, **kwargs):
            if isinstance(path, (str, os.PathLike)) and Path(path) == gone:
                gone.rmdir()
            return scandir(path, *args, **kwargs)

        self.accepted_layout(build, patch.object(title_run.os, "scandir", scan))
        self.assertFalse(gone.exists())

    @unittest.skipUnless(os.name == "nt", "reparse point attributes are read on Windows only")
    def test_a_build_file_removed_during_the_layout_check_is_skipped(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        build = self.root / "build"
        gone = build / "core/relinker/test-temp/gone.tmp"
        gone.parent.mkdir(parents=True)
        gone.write_bytes(b"")
        (build / "core/libs/libs").mkdir(parents=True)
        exists = Path.exists

        def vanish(path, *args, **kwargs):
            present = exists(path, *args, **kwargs)
            if present and path == gone:
                gone.unlink()
            return present

        self.accepted_layout(build, patch.object(Path, "exists", vanish))
        self.assertFalse(exists(gone))

    def test_lock_acquisition_error_releases_the_earlier_work_lock(self):
        first, second = "PPSA00001", "PPSA00002"
        for title_id in (first, second):
            package(self.root / "games" / title_id, title_id)
        out = self.root / "out"
        lock_work = title_run.lock_work
        failure = OSError("cannot open the second lock")

        def acquire(path):
            if path.stem == second:
                raise failure
            return lock_work(path)

        try:
            with patch.object(title_run, "lock_work", side_effect=acquire):
                try:
                    title_run.main(["--games", str(self.root / "games"), "--out", str(out), first, second])
                except OSError as error:
                    self.assertIs(error, failure)
                else:
                    self.fail("the lock acquisition error was not propagated")
            again = lock_work(out / "work" / f"{first}.lock")
            if again is not None:
                again.close()
            self.assertIsNotNone(again)
        finally:
            failure.__traceback__ = None

    def test_unreadable_catalog_and_comparison_files_are_reported_without_a_traceback(self):
        import contextlib
        import io
        package(self.root / "games/PPSA00001", "PPSA00001")
        unknown = self.root / "unknown.json"
        unknown.write_text(json.dumps({"PPSA00001": {"rlink": []}}), encoding="utf-8")
        invalid = self.root / "invalid.json"
        invalid.write_text("not json", encoding="utf-8")
        array_catalog = self.root / "array.json"
        array_catalog.write_text("[]", encoding="utf-8")
        null_entry = self.root / "null-entry.json"
        null_entry.write_text('{"PPSA00001": null}', encoding="utf-8")
        for option, path, message in (("--titles", self.root / "missing.json", "No such file"), ("--titles", self.root / "games", ""),
                                      ("--titles", unknown, "unknown field rlink"), ("--titles", invalid, "Expecting value"),
                                      ("--titles", array_catalog, "title catalog must be an object"),
                                      ("--titles", null_entry, "PPSA00001: title entry must be an object"),
                                      ("--compare", self.root / "missing.json", "No such file"), ("--compare", invalid, "Expecting value")):
            with self.subTest(option=option, path=path.name):
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    title_run.main(["--games", str(self.root / "games"), "--out", str(self.root / "out"), option, str(path)])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn(f"error: {option}: ", errors.getvalue())
                self.assertIn(message, errors.getvalue())
                self.assertFalse((self.root / "out").exists())

    def test_smoke_runs_the_marked_titles(self):
        for title_id in ("PPSA00001", "PPSA00002", "PPSA00003"):
            package(self.root / "games" / title_id, title_id)
        titles = self.root / "titles.json"
        titles.write_text(json.dumps({"PPSA00001": {"smoke": True}, "PPSA00002": {}, "PPSA00003": {"smoke": True}}), encoding="utf-8")
        out = self.root / "out"
        held = [title_run.lock_work(out / f"work/{title_id}.lock") for title_id in ("PPSA00001", "PPSA00002", "PPSA00003")]
        for handle in held:
            self.addCleanup(handle.close)
        with self.assertRaisesRegex(SystemExit, r"already running in .*: PPSA00001, PPSA00003$"):
            title_run.main(["--games", str(self.root / "games"), "--out", str(out), "--titles", str(titles), "--smoke"])

    def test_smoke_refuses_title_ids_and_an_empty_set(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        titles = self.root / "titles.json"
        titles.write_text(json.dumps({"PPSA00001": {}}), encoding="utf-8")
        common = ["--games", str(self.root / "games"), "--out", str(self.root / "out"), "--titles", str(titles), "--smoke"]
        with unittest.mock.patch("sys.stderr"), self.assertRaises(SystemExit) as raised:
            title_run.main(common + ["PPSA00001"])
        self.assertEqual(raised.exception.code, 2)
        with self.assertRaisesRegex(SystemExit, "no title in .* is marked smoke"):
            title_run.main(common)
        self.assertFalse((self.root / "out").exists())

    def test_games_without_a_title_package_are_refused(self):
        games = self.root / "games"
        games.mkdir()
        with self.assertRaisesRegex(SystemExit, "no title package under --games: .*games$"):
            title_run.main(["--games", str(games), "--out", str(self.root / "out")])
        self.assertFalse((self.root / "out").exists())

    def test_input_audit_comparison_refuses_bad_structure_before_discovery(self):
        import contextlib
        import io
        path = self.root / "comparison.json"
        cases = (
            ("[]", "must be an object with a titles object"),
            ('{"titles":[]}', "must be an object with a titles object"),
            ('{"titles":{"PPSA00001":false}}', "comparison title PPSA00001 must be an object with a name"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[]}}}', "comparison title PPSA00001 needs recorded runs"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"unknown"}]}}}', "unrecognized outcome"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"rendering","fps":NaN}]}}}', "JSON numbers must be finite"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"rendering","report":[1]}]}}}', "report must be an object"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"rendering","report":{"shaders":[1]}}]}}}', "shaders must be an object"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"rendering","report":{"missing":[1]}}]}}}', "missing must be a list of objects"),
            ('{"titles":{"PPSA00001":{"name":"Test","runs":[{"outcome":"rendering","report":{"missing":[{"calls":2}]}}]}}}',
             "comparison title PPSA00001 report missing must be a list of named functions"),
        )
        for text, message in cases:
            with self.subTest(message=message):
                path.write_text(text, encoding="utf-8")
                errors = io.StringIO()
                with unittest.mock.patch.object(title_run, "discover", return_value={}) as discover, \
                        contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    title_run.main(["--games", str(self.root), "--compare", str(path)])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn(message, errors.getvalue())
                discover.assert_not_called()

    def test_input_audit_title_catalog_checks_each_object(self):
        path = self.root / "titles.json"
        for text, message in (
            ("[]", "title catalog must be an object"),
            ('{"PPSA00001":null}', "PPSA00001: title entry must be an object"),
            ("[" * 20000 + "0" + "]" * 20000, "nested too deeply|title catalog must be an object"),
        ):
            with self.subTest(message=message):
                path.write_text(text, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, message):
                    title_run.load_titles(path)

    def test_input_audit_discovery_rejects_malformed_package_metadata(self):
        base = self.root / "pkg"
        package(base, "PPSA00001")
        param = base / "sce_sys/param.json"
        cases = (
            ("[]", "package metadata must be an object"),
            ('{"titleId":"PPSA00001","titleId":"PPSA00002"}', "duplicate field"),
            ('{"titleId":"PPSA00001","localizedParameters":[]}', "localizedParameters must be an object"),
            ('{"titleId":"PPSA00001","localizedParameters":{"defaultLanguage":[]}}', "defaultLanguage must be a string"),
            ('{"titleId":"PPSA00001","localizedParameters":{"en-US":null}}', "localized entry must be an object"),
            ('{"titleId":"PPSA00001","defaultLanguage":null,"localizedParameters":{}}', "defaultLanguage must be a string"),
            ('{"titleId":"PPSA00001","defaultLanguage":"fr-FR","localizedParameters":{"fr-FR":null,"en-US":{}}}',
             "localized entry must be an object"),
            ('{"titleId":"PPSA00001","contentVersion":4}', "contentVersion must be a string"),
        )
        for text, message in cases:
            with self.subTest(message=message):
                param.write_text(text, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, message):
                    title_run.discover([self.root])

    def test_input_audit_cli_reports_malformed_game_metadata_without_a_traceback(self):
        base = self.root / "games" / "pkg"
        package(base, "PPSA00001")
        (base / "sce_sys/param.json").write_text("[]", encoding="utf-8")
        result = subprocess.run([sys.executable, title_run.__file__, "--games", str(self.root / "games")],
                                capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("error: --games:", result.stderr)
        self.assertIn("param.json", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_input_audit_discovery_uses_title_id_for_empty_name(self):
        base = self.root / "pkg"
        package(base, "PPSA00001")
        param = base / "sce_sys/param.json"
        param.write_text('{"titleId":"PPSA00001","localizedParameters":{"en-US":{"titleName":null}}}',
                         encoding="utf-8")
        self.assertEqual(title_run.discover([self.root])["PPSA00001"]["name"], "PPSA00001")

    def test_discover(self):
        package(self.root / "a/src/PPSA00001", "PPSA00001", "01.000.110", "Light")
        package(self.root / "b/PPSA00002", "PPSA00002")
        found = title_run.discover([self.root])
        self.assertEqual(sorted(found), ["PPSA00001", "PPSA00002"])
        self.assertEqual(found["PPSA00001"]["version"], "01.000.110")
        self.assertEqual(found["PPSA00001"]["name"], "Light")

    def test_discover_uses_runtime_language_fallbacks(self):
        param = package(self.root / "pkg", "PPSA00001") / "sce_sys/param.json"
        english = {"titleName": "English"}
        french = {"titleName": "French"}
        japanese = {"titleName": "Japanese"}
        cases = (
            ({"defaultLanguage": "fr-FR"}, {"en-US": english, "fr-FR": french}, "French"),
            ({"defaultLanguage": "fr-FR"}, {"defaultLanguage": "ja-JP", "fr-FR": french, "ja-JP": japanese}, "Japanese"),
            ({"defaultLanguage": "fr-FR"}, {"defaultLanguage": "es-ES", "fr-FR": french, "en-US": english}, "English"),
            ({}, {"fr-FR": french}, "French"),
            ({}, {"defaultLanguage": "es-ES", "ja-JP": japanese, "fr-FR": french}, "Japanese"),
        )
        for root, localized, expected in cases:
            with self.subTest(root=root, localized=localized):
                data = {"titleId": "PPSA00001", **root, "localizedParameters": localized}
                param.write_text(json.dumps(data), encoding="utf-8")
                self.assertEqual(title_run.discover([self.root])["PPSA00001"]["name"], expected)

    def test_overlapping_game_directories_find_each_package_once(self):
        games = self.root / "games"
        homebrew = games / "homebrew"
        package(homebrew / "PPSA00001", "PPSA00001")
        package(games / "PPSA00002", "PPSA00002")
        expected = title_run.discover([games])
        for directories in ([games, homebrew], [homebrew, games], [games, games]):
            with self.subTest(directories=directories):
                self.assertEqual(title_run.discover(directories), expected)

    def test_discover_ignores_duplicates_of_titles_not_asked_for(self):
        package(self.root / "a/PPSA00001", "PPSA00001")
        package(self.root / "b/PPSA00001", "PPSA00001")
        package(self.root / "c/PPSA00002", "PPSA00002")
        self.assertEqual(sorted(title_run.discover([self.root], ["PPSA00002"])), ["PPSA00002"])
        with self.assertRaisesRegex(ValueError, "PPSA00001 found more than once"):
            title_run.discover([self.root], ["PPSA00001"])

    def test_source_root_follows_the_build(self):
        build = self.root / "build"
        build.mkdir()
        self.assertEqual(title_run.source_root(build), title_run.ROOT)
        (build / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=Release\nCMAKE_HOME_DIRECTORY:INTERNAL=C:/src/AnyPS5\n", encoding="utf-8")
        self.assertEqual(title_run.source_root(build), Path("C:/src/AnyPS5"))

    def test_source_root_preserves_unicode_in_cmake_cache_paths(self):
        build = self.root / "build"
        build.mkdir()
        cache = build / "CMakeCache.txt"
        for encoding in ("utf-8", "utf-8-sig"):
            with self.subTest(encoding=encoding):
                source = "C:/src/Any\u2028PS5=checkout"
                cache.write_bytes(f"CMAKE_HOME_DIRECTORY:INTERNAL={source}\r\n".encode(encoding))
                self.assertEqual(title_run.source_root(build), Path(source))

    def test_discover_refuses_duplicates(self):
        package(self.root / "a/PPSA00001", "PPSA00001")
        package(self.root / "b/PPSA00001", "PPSA00001")
        with self.assertRaisesRegex(ValueError, "PPSA00001 found more than once"):
            title_run.discover([self.root])

    def test_git_refuses_a_failed_call(self):
        failed = subprocess.CompletedProcess(["git"], 128, stdout="", stderr="fatal: not a git repository")
        with unittest.mock.patch.object(title_run.subprocess, "run", return_value=failed):
            with self.assertRaisesRegex(SystemExit, "exit 128.*not a git repository"):
                title_run.git(self.root, "rev-parse", "--short", "HEAD")
        with unittest.mock.patch.object(title_run.subprocess, "run", side_effect=FileNotFoundError("git")):
            with self.assertRaisesRegex(SystemExit, "cannot run git"):
                title_run.git(self.root, "status", "--porcelain")

    def test_discover_refuses_a_package_without_title_id(self):
        package(self.root / "a/PPSA00001", "PPSA00001")
        param = self.root / "a/PPSA00001/sce_sys/param.json"
        param.write_text(json.dumps({"contentVersion": "01.000.000"}), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "param.json: no titleId"):
            title_run.discover([self.root])

    def test_discover_refuses_a_title_id_that_is_not_one(self):
        for index, title_id in enumerate(("../../outside", str(self.root / "elsewhere"), "PPSA0001")):
            package(self.root / str(index) / "PPSA00001", title_id)
            with self.assertRaisesRegex(ValueError, "is not a title ID"):
                title_run.discover([self.root / str(index)])

    def test_unwrap_or_copy_keeps_an_elf(self):
        source = self.root / "eboot.bin"
        source.write_bytes(b"\x7fELF" + bytes(60))
        title_run.unwrap_or_copy(source, self.root / "out/eboot.elf")
        self.assertEqual((self.root / "out/eboot.elf").read_bytes(), source.read_bytes())

    def test_module_dirs_are_staged_for_the_relinker(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name in ("eboot.bin", "sce_module/libc.prx", "Media/Modules/Il2CppUserAssemblies.prx", "Media/Plugins/lib_burst_generated.prx", "Media/Other/skip.prx"):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(elf)
        entry = {"relink": ["--trap-sdk-syscall-stubs", "--module-dir", "Media/Modules", "--module-dir", "Media/Plugins"]}
        self.assertEqual(title_run.module_dirs(entry), ["Media/Modules", "Media/Plugins"])
        title_run.stage_inputs(source, entry, self.root / "input")
        staged = sorted(path.relative_to(self.root / "input").as_posix() for path in (self.root / "input").rglob("*.*"))
        self.assertEqual(staged, ["Media/Modules/Il2CppUserAssemblies.prx", "Media/Plugins/lib_burst_generated.prx", "eboot.elf", "sce_module/libc.prx"])
        self.assertEqual(title_run.module_dirs({"relink": ["--module-dir"]}), [])

    def test_standard_module_dirs_are_staged_without_a_module_dir(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name in ("eboot.bin", "sce_module/libc.prx", "sce_modules/libfoo.prx", "prx/akcompressor.prx", "prx/readme.txt"):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(elf if name.endswith((".bin", ".prx")) else b"text")
        expected = ["eboot.elf", "prx/akcompressor.prx", "sce_module/libc.prx", "sce_modules/libfoo.prx"]
        entries = ({}, {"relink": ["--module-dir", "prx"]}, {"relink": ["--rpath", "--skip-sce-module"]})
        for index, entry in enumerate(entries):
            target = self.root / f"input{index}"
            title_run.stage_inputs(source, entry, target)
            self.assertEqual(sorted(path.relative_to(target).as_posix() for path in target.rglob("*.*")), expected)

    def test_skip_sce_module_stages_only_the_main_executable(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        (source / "eboot.bin").write_bytes(elf)
        (source / "sce_module").mkdir()
        (source / "sce_module/libc.prx").write_bytes(elf)
        staged = self.root / "input"
        entry = {"relink": ["--skip-sce-module"]}

        title_run.stage_inputs(source, entry, staged)

        self.assertEqual((staged / "eboot.elf").read_bytes(), elf)
        self.assertEqual(list(staged.iterdir()), [staged / "eboot.elf"])

    def test_plural_module_dir_is_staged_without_singular_fallback(self):
        package_root = package(self.root / "pkg", "PPSA00001")
        modules = package_root / "sce_modules"
        modules.mkdir()
        elf = b"\x7fELF" + bytes(60)
        (package_root / "eboot.bin").write_bytes(elf)
        (modules / "helper.prx").write_bytes(elf)
        staged = self.root / "input"

        title_run.stage_inputs(package_root, {}, staged)

        self.assertEqual((staged / "sce_modules/helper.prx").read_bytes(), elf)
        self.assertFalse((staged / "sce_module").exists())

    def test_module_dirs_keep_every_module_and_empty_directories(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name, data in (("eboot.bin", elf), ("Media/Plugins/anchor.prx", elf), ("Media/Plugins/plugin.sprx", elf), ("Media/Plugins/readme.txt", b"text")):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(data)
        (source / "Media/Empty").mkdir(parents=True)
        entry = {"relink": ["--module-dir", "Media/Plugins", "--module-dir", "Media/Empty", "--module-dir", "Media/Missing"]}
        title_run.stage_inputs(source, entry, self.root / "input")
        staged = self.root / "input/Media"
        self.assertEqual(sorted(path.name for path in (staged / "Plugins").iterdir()), ["anchor.prx", "plugin.sprx"])
        self.assertTrue((staged / "Empty").is_dir())
        self.assertFalse((staged / "Missing").exists())

    def test_module_dirs_leave_out_the_executables_and_their_aliases(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name in ("eboot.bin", "tool.elf", "plugin.prx"):
            (source / name).write_bytes(elf)
        os.link(source / "eboot.bin", source / "alias.bin")
        entry = {"relink": ["--module-dir", "."], "executables": ["tool.elf"]}
        title_run.stage_inputs(source, entry, self.root / "input")
        staged = sorted(path.name for path in (self.root / "input").iterdir() if path.is_file())
        self.assertEqual(staged, ["eboot.elf", "plugin.prx", "tool.elf"])

    def test_link_tree_skips(self):
        source = package(self.root / "pkg", "PPSA00001")
        (source / "sce_module").mkdir()
        (source / "sce_module/libc.prx").write_bytes(b"x")
        title_run.link_tree(source, self.root / "app0", {"sce_module"})
        self.assertTrue((self.root / "app0/sce_sys/param.json").is_file())
        self.assertTrue((self.root / "app0/eboot.bin").is_file())
        self.assertFalse((self.root / "app0/sce_module").exists())

    def test_staged_asset_writes_leave_the_package_unchanged(self):
        for operation in ("overwrite", "append", "truncate"):
            with self.subTest(operation=operation):
                source = self.root / operation / "pkg"
                original = source / "assets/nested/data.bin"
                original.parent.mkdir(parents=True)
                original.write_bytes(b"original package bytes")
                staged = self.root / operation / "app0"
                title_run.link_tree(source, staged, set())
                asset = staged / "assets/nested/data.bin"
                if operation == "overwrite":
                    with asset.open("r+b") as stream:
                        stream.write(b"changed")
                    expected = b"changedl package bytes"
                elif operation == "append":
                    with asset.open("ab") as stream:
                        stream.write(b" appended")
                    expected = b"original package bytes appended"
                else:
                    with asset.open("r+b") as stream:
                        stream.truncate(8)
                    expected = b"original"
                self.assertEqual(asset.read_bytes(), expected)
                self.assertEqual(original.read_bytes(), b"original package bytes")

    def test_staged_asset_permissions_leave_the_package_unchanged(self):
        source = self.root / "pkg"
        source.mkdir()
        original = source / "data.bin"
        original.write_bytes(b"package bytes")
        original.chmod(0o600)
        mode = stat.S_IMODE(original.stat().st_mode)
        title_run.link_tree(source, self.root / "app0", set())
        staged = self.root / "app0/data.bin"
        self.addCleanup(staged.chmod, 0o600)
        self.addCleanup(original.chmod, 0o600)
        staged.chmod(0o400)
        self.assertFalse(staged.stat().st_mode & stat.S_IWRITE)
        self.assertEqual(stat.S_IMODE(original.stat().st_mode), mode)
        self.assertEqual(original.read_bytes(), b"package bytes")

    def test_staged_symlinked_asset_does_not_write_through_to_its_target(self):
        source = self.root / "pkg"
        source.mkdir()
        original = self.root / "outside.bin"
        original.write_bytes(b"linked source bytes")
        alias = source / "alias.bin"
        try:
            alias.symlink_to(original)
        except (OSError, NotImplementedError) as error:
            self.skipTest(f"symlinks unavailable: {error}")
        title_run.link_tree(source, self.root / "app0", set())
        staged = self.root / "app0/alias.bin"
        self.assertEqual(staged.read_bytes(), b"linked source bytes")
        staged.write_bytes(b"working bytes")
        self.assertEqual(original.read_bytes(), b"linked source bytes")
        self.assertTrue(alias.is_symlink())
        self.assertFalse(staged.is_symlink())

    def make_directory_link(self, link, target):
        if os.name == "nt":
            made = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True, encoding="oem", errors="replace")
            if made.returncode != 0:
                self.skipTest("cannot create a junction: " + made.stderr.strip())
            self.addCleanup(link.rmdir)
        else:
            link.symlink_to(target, target_is_directory=True)
            self.addCleanup(link.unlink)

    def test_staged_linked_directories_get_independent_asset_copies(self):
        source = self.root / "pkg"
        shared = self.root / "shared"
        source.mkdir()
        (shared / "nested").mkdir(parents=True)
        original = shared / "nested/data.bin"
        original.write_bytes(b"source bytes")
        for name in ("voices", "subtitles", "sce_module"):
            self.make_directory_link(source / name, shared)
        staged = self.root / "app0"

        title_run.link_tree(source, staged, {"sce_module"})

        voice = staged / "voices/nested/data.bin"
        self.assertEqual(voice.read_bytes(), b"source bytes")
        voice.write_bytes(b"changed")
        self.assertEqual((staged / "subtitles/nested/data.bin").read_bytes(), b"source bytes")
        self.assertEqual(original.read_bytes(), b"source bytes")
        self.assertFalse(title_run.linked_path(staged / "voices"))
        self.assertFalse((staged / "sce_module").exists())

    def test_staging_rejects_an_asset_directory_cycle(self):
        source = package(self.root / "pkg", "PPSA00001")
        (source / "assets").mkdir()
        self.make_directory_link(source / "assets/back", source)

        packages = []
        found = title_run.discover([self.root], packages=packages)
        self.assertEqual(found["PPSA00001"]["package"], source)
        self.assertEqual(packages, [source])
        with self.assertRaisesRegex(ValueError, "asset directory cycle"):
            title_run.link_tree(source, self.root / "app0", set())

    def test_prepare_isolates_assets_and_keeps_module_inputs(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name in ("sce_module/libc.prx", "sce_modules/helper.prx", "Media/Plugins/plugin.sprx"):
            module = source / name
            module.parent.mkdir(parents=True, exist_ok=True)
            module.write_bytes(elf)
        asset = source / "Media/Plugins/config.bin"
        asset.write_bytes(b"source configuration")
        build = self.root / "build"
        (build / "core/libs/libs").mkdir(parents=True)
        (build / "core/libs/libs/libkernel.prx").write_bytes(b"host runtime")
        (build / "core/libs/libs/libkernel_sys.prx").write_bytes(b"split kernel")
        (build / "core/libs/libs/libmimalloc.so").write_bytes(b"allocator runtime")
        work = self.root / "work"
        work.mkdir()
        entry = {"relink": ["--module-dir", "Media/Plugins"]}

        def convert(command, **kwargs):
            self.assertEqual((work / "libs/libkernel_sys.prx").read_bytes(), b"split kernel")
            Path(command[-1]).write_bytes(b"converted executable")
            return subprocess.CompletedProcess(command, 0)

        with patch.object(title_run, "host_is_intel", return_value=False), patch.object(title_run.subprocess, "run", side_effect=convert):
            executable = title_run.prepare("PPSA00001", {"package": source}, entry, "linux", build, work)
        self.assertEqual(executable.read_bytes(), b"converted executable")
        self.assertEqual((work / "input/sce_module/libc.prx").read_bytes(), elf)
        self.assertEqual((work / "input/sce_modules/helper.prx").read_bytes(), elf)
        self.assertEqual((work / "input/Media/Plugins/plugin.sprx").read_bytes(), elf)
        self.assertFalse((work / "app0/sce_module").exists())
        self.assertEqual((work / "libs/libkernel.prx").read_bytes(), b"host runtime")
        (work / "app0/Media/Plugins/config.bin").write_bytes(b"run configuration")
        (work / "app0/Media/Plugins/plugin.sprx").write_bytes(b"run module")
        self.assertEqual(asset.read_bytes(), b"source configuration")
        self.assertEqual((source / "Media/Plugins/plugin.sprx").read_bytes(), elf)
        self.assertEqual((work / "input/Media/Plugins/plugin.sprx").read_bytes(), elf)

    def other_modules_package(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        files = {"eboot.bin": elf, "sce_module/libc.prx": elf, "sce_module/nested/libNested.prx": elf, "modules/libPlugin.prx": elf,
                 "modules/readme.txt": b"text", "modules/tool.elf": elf, "data/notes.prx": b"text", "data/locked.prx": b"\x4f\x15\x3d\x1d" + bytes(60),
                 "Media/Plugins/extra.SPRX": elf, "top.prx": elf}
        for name, data in files.items():
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(data)
        return source

    def test_modules_outside_the_given_directories_are_staged_for_the_scan(self):
        source = self.other_modules_package()
        staged = title_run.stage_other_modules(source, {}, self.root / "input", set())
        self.assertEqual({directory: [path.relative_to(self.root / "input").as_posix() for path in paths] for directory, paths in staged.items()},
                         {".": ["top.prx"], "Media/Plugins": ["Media/Plugins/extra.SPRX"], "modules": ["modules/libPlugin.prx"],
                          "sce_module/nested": ["sce_module/nested/libNested.prx"]})
        self.assertEqual(sorted(path.relative_to(self.root / "input").as_posix() for path in (self.root / "input").rglob("*") if path.is_file()),
                         ["Media/Plugins/extra.SPRX", "modules/libPlugin.prx", "sce_module/nested/libNested.prx", "top.prx"])
        given = {"relink": ["--module-dir", "modules", "--module-dir", "Media/Plugins"], "executables": ["top.prx"]}
        self.assertEqual(list(title_run.stage_other_modules(source, given, self.root / "given", set())), ["sce_module/nested"])
        self.assertEqual(title_run.stage_other_modules(source, {"relink": ["--skip-sce-module"]}, self.root / "skipped", set()), {})
        self.assertFalse((self.root / "skipped").exists())

    def test_needed_module_dirs_follow_the_relinker_report(self):
        log = ("Converted modules: 1\n"
               "Needed module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n"
               "Needed module not converted: libOther.prx at modules/libOther.sprx; add --module-dir modules\n"
               "Needed module not converted: libWrapped.prx at Media/My Plugins/libWrapped.prx; add --module-dir Media/My Plugins and unwrap the SELF container\n"
               "Needed module not converted: libTop.prx at libTop.prx; add --module-dir .\n"
               "Needed module not converted: libGone.prx at gone/libGone.prx; add --module-dir gone\n")
        staged = {".": [], "Media/My Plugins": [], "modules": [], "unused": []}
        self.assertEqual(title_run.needed_module_dirs(log, staged), ["modules", "Media/My Plugins", "."])
        self.assertEqual(title_run.needed_module_dirs("Converted modules: 1\n", staged), [])

    def prepare_with_relinker_report(self, report, entry=None, source=None, second=0):
        source = source or self.other_modules_package()
        build = self.root / "build"
        (build / "core/libs/libs").mkdir(parents=True, exist_ok=True)
        (build / "core/libs/libs/libmimalloc.so").write_bytes(b"allocator runtime")
        work = self.root / "work"
        work.mkdir()
        commands = []

        def convert(command, stdout, **kwargs):
            commands.append(command)
            if callable(report):
                code, output, binary = report(command, work, len(commands))
            elif len(commands) == 1:
                code, output, binary = 0, "Converted modules: 1\n" + report, b"first conversion"
            else:
                code, output, binary = second, "Converted modules: 2\n", b"second conversion"
            stdout.write(output)
            stdout.flush()
            Path(command[-1]).write_bytes(binary)
            return subprocess.CompletedProcess(command, code)

        with unittest.mock.patch.object(title_run.subprocess, "run", side_effect=convert), \
                unittest.mock.patch.object(title_run, "host_is_intel", return_value=False):
            executable = title_run.prepare("PPSA00001", {"package": source}, entry or {}, "linux", build, work)
        staged = sorted(path.relative_to(work / "input").as_posix() for path in (work / "input").rglob("*") if path.is_file())
        return executable, commands, staged, work

    def staged_package(self, files):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        for name in files:
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(elf)
        return source

    def test_prepare_leaves_hostapp_absent_by_default(self):
        _, _, _, work = self.prepare_with_relinker_report("")
        self.assertFalse((work / "hostapp").exists())

    def test_hostapp_shares_only_the_staged_assets_when_requested(self):
        source = self.other_modules_package()
        try:
            _, _, _, work = self.prepare_with_relinker_report("", {"hostapp_from_app0": True}, source)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                self.skipTest("directory symlinks require Windows Developer Mode or permission")
            raise
        self.assertTrue((work / "hostapp").samefile(work / "app0"))
        self.assertFalse((work / "hostapp/sce_module").exists())
        title_run.stage_files({"app0/modules/readme.txt": {"text": "override"}}, work, None)
        asset = work / "hostapp/modules/readme.txt"
        self.assertEqual(asset.read_bytes(), b"override")
        asset.write_bytes(b"changed")
        self.assertEqual((work / "app0/modules/readme.txt").read_bytes(), b"changed")
        title_run.reset_work(work)
        self.assertEqual((source / "modules/readme.txt").read_bytes(), b"text")

    def test_prepare_converts_a_needed_module_the_relinker_reports(self):
        report = "Needed module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n"
        executable, commands, staged, work = self.prepare_with_relinker_report(report, {"relink": ["--registry"]})
        self.assertEqual(executable.read_bytes(), b"second conversion")
        self.assertEqual([command[1:-2] for command in commands], [["--registry"], ["--module-dir", "modules", "--registry"]])
        self.assertEqual(staged, ["eboot.elf", "modules/libPlugin.prx", "sce_module/libc.prx"])
        self.assertFalse((work / "input/Media").exists())
        self.assertEqual((work / "relink.log").read_text(encoding="utf-8"),
                         "Converted modules: 1\n" + report + "Relinking with --module-dir modules\nConverted modules: 2\n")
        self.assertEqual((work / "app0/modules/libPlugin.prx").read_bytes(), b"\x7fELF" + bytes(60))

    def test_prepare_leaves_out_modules_the_build_ships(self):
        source = self.other_modules_package()
        for name in ("extra/libShipped.prx", "modules/libshipped.sprx"):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(b"\x7fELF" + bytes(60))
        (self.root / "build/core/libs/libs").mkdir(parents=True)
        (self.root / "build/core/libs/libs/libShipped.prx").write_bytes(b"shipped library")
        report = ("Needed module not converted: libShipped.prx at extra/libShipped.prx; add --module-dir extra\n"
                  "Needed module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n")
        executable, commands, staged, work = self.prepare_with_relinker_report(report, source=source)
        self.assertEqual(commands[1][1:-2], ["--module-dir", "modules"])
        self.assertEqual(staged, ["eboot.elf", "modules/libPlugin.prx", "sce_module/libc.prx"])
        self.assertEqual((work / "libs/libShipped.prx").read_bytes(), b"shipped library")

    def test_prepare_discovers_before_omitting_unavailable_dependencies(self):
        def report(command, work, number):
            if (work / "libs").exists():
                return 0, "", b"final"
            return 0, "Needed module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n", b"scan"

        entry = {"relink": ["--omit-unavailable-dependencies"]}
        executable, commands, staged, work = self.prepare_with_relinker_report(report, entry)
        self.assertEqual(executable.read_bytes(), b"final")
        self.assertEqual(commands[-1][1:-2], ["--module-dir", "modules", "--omit-unavailable-dependencies"])
        self.assertIn("modules/libPlugin.prx", staged)
        self.assertEqual(len(commands), 3)

    def test_prepare_only_autoruns_with_staged_libraries(self):
        flags = ["--exclude-sce-module", "--autorun", "--omit-unavailable-dependencies"]
        entry = {"relink": [*flags, "--autorun"]}
        _, commands, _, _ = self.prepare_with_relinker_report("", entry)
        self.assertEqual([command[1:-2] for command in commands], [flags, [*flags, "--autorun"]])

    def test_prepare_does_not_defer_for_an_option_value(self):
        entry = {"relink": ["--exclude-sce-module", "--omit-unavailable-dependencies"]}
        _, commands, _, _ = self.prepare_with_relinker_report("", entry)
        self.assertEqual(len(commands), 1)

    def test_prepare_relinks_once_when_no_other_module_is_needed(self):
        report = "Needed module not converted: libGone.prx at gone/libGone.prx; add --module-dir gone\n"
        executable, commands, staged, work = self.prepare_with_relinker_report(report)
        self.assertEqual(executable.read_bytes(), b"first conversion")
        self.assertEqual(len(commands), 1)
        self.assertEqual(staged, ["eboot.elf", "sce_module/libc.prx"])
        self.assertEqual(sorted(path.name for path in (work / "input").iterdir()), ["eboot.elf", "sce_module"])
        self.assertEqual(sorted(path.name for path in (work / "input/sce_module").iterdir()), ["libc.prx"])

    def test_prepare_reports_a_failed_second_conversion(self):
        report = "Needed module not converted: libTop.prx at top.prx; add --module-dir .\n"
        executable, commands, staged, work = self.prepare_with_relinker_report(report, second=1)
        self.assertIsNone(executable)
        self.assertEqual(commands[1][1:-2], ["--module-dir", "."])
        self.assertEqual(staged, ["Media/Plugins/extra.SPRX", "eboot.elf", "modules/libPlugin.prx",
                                  "sce_module/libc.prx", "sce_module/nested/libNested.prx", "top.prx"])
        self.assertFalse((work / "app0").exists())

    def test_prepare_discovers_chained_module_dirs_across_rounds(self):
        source = self.staged_package(("eboot.bin", "sce_module/libc.prx", "explicit/libExplicit.prx", "alpha/A.prx",
                                      "alpha/nested/libNestedUnused.prx", "beta/B.prx", "gamma/C.prx", "unused/libUnused.prx"))
        entry = {"relink": ["--module-dir", "explicit", "--registry"]}
        chain = [("alpha", "A.prx"), ("beta", "B.prx"), ("gamma", "C.prx")]

        def convert(command, work, round_number):
            self.assertTrue((work / "input/unused/libUnused.prx").is_file())
            self.assertTrue((work / "input/alpha/nested/libNestedUnused.prx").is_file())
            if round_number <= len(chain):
                directory, module = chain[round_number - 1]
                self.assertTrue((work / "input" / directory / module).is_file())
                return 0, f"Converted modules: {round_number + 1}\nNeeded module not converted: {module} at {directory}/{module}; add --module-dir {directory}\n", f"round {round_number}".encode()
            return 0, f"Converted modules: {round_number + 1}\n", f"round {round_number}".encode()

        executable, commands, staged, work = self.prepare_with_relinker_report(convert, entry, source=source)
        self.assertEqual(executable.read_bytes(), b"round 4")
        self.assertEqual([command[1:-2] for command in commands], [
            ["--module-dir", "explicit", "--registry"],
            ["--module-dir", "alpha", "--module-dir", "explicit", "--registry"],
            ["--module-dir", "alpha", "--module-dir", "beta", "--module-dir", "explicit", "--registry"],
            ["--module-dir", "alpha", "--module-dir", "beta", "--module-dir", "gamma", "--module-dir", "explicit", "--registry"],
        ])
        self.assertEqual(staged, ["alpha/A.prx", "beta/B.prx", "eboot.elf", "explicit/libExplicit.prx", "gamma/C.prx", "sce_module/libc.prx"])
        self.assertFalse((work / "input/unused").exists())
        self.assertFalse((work / "input/alpha/nested").exists())
        self.assertEqual((work / "app0/beta/B.prx").read_bytes(), b"\x7fELF" + bytes(60))
        self.assertEqual((work / "app0/gamma/C.prx").read_bytes(), b"\x7fELF" + bytes(60))
        self.assertEqual((work / "relink.log").read_text(encoding="utf-8"), (
            "Converted modules: 2\nNeeded module not converted: A.prx at alpha/A.prx; add --module-dir alpha\n"
            "Relinking with --module-dir alpha\n"
            "Converted modules: 3\nNeeded module not converted: B.prx at beta/B.prx; add --module-dir beta\n"
            "Relinking with --module-dir alpha --module-dir beta\n"
            "Converted modules: 4\nNeeded module not converted: C.prx at gamma/C.prx; add --module-dir gamma\n"
            "Relinking with --module-dir alpha --module-dir beta --module-dir gamma\n"
            "Converted modules: 5\n"))

    def test_prepare_stops_when_relinker_makes_no_progress(self):
        reports = [
            "Converted modules: 1\nNeeded module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n",
            ("Converted modules: 2\n"
             "Needed module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n"
             "Needed module not converted: extra.SPRX at Media/Plugins/extra.SPRX; add --module-dir Media/Plugins\n"
             "Needed module not converted: libGone.prx at gone/libGone.prx; add --module-dir gone\n"),
            ("Converted modules: 3\n"
             "Needed module not converted: extra.SPRX at Media/Plugins/extra.SPRX; add --module-dir Media/Plugins\n"
             "Needed module not converted: libGone.prx at gone/libGone.prx; add --module-dir gone\n"),
        ]

        def convert(command, work, round_number):
            self.assertLessEqual(round_number, len(reports))
            return 0, reports[round_number - 1], f"round {round_number}".encode()

        executable, commands, staged, work = self.prepare_with_relinker_report(convert)
        self.assertEqual(executable.read_bytes(), b"round 3")
        self.assertEqual([command[1:-2] for command in commands], [
            [],
            ["--module-dir", "modules"],
            ["--module-dir", "modules", "--module-dir", "Media/Plugins"],
        ])
        self.assertEqual(staged, ["Media/Plugins/extra.SPRX", "eboot.elf", "modules/libPlugin.prx", "sce_module/libc.prx"])
        self.assertFalse((work / "input/sce_module/nested").exists())

    def test_prepare_retries_followup_relinker_when_locked(self):
        source = self.other_modules_package()
        build = self.root / "build"
        (build / "core/libs/libs").mkdir(parents=True)
        (build / "core/libs/libs/libmimalloc.so").write_bytes(b"allocator runtime")
        work = self.root / "work"
        work.mkdir()
        commands = []
        attempts = 0

        def convert(command, stdout, **kwargs):
            nonlocal attempts
            attempts += 1
            commands.append(command)
            if attempts == 1:
                stdout.write("Converted modules: 1\nNeeded module not converted: libPlugin.prx at modules/libPlugin.prx; add --module-dir modules\n")
                stdout.flush()
                Path(command[-1]).write_bytes(b"first conversion")
                return subprocess.CompletedProcess(command, 0)
            if attempts == 2:
                err = OSError("locked")
                err.winerror = 32
                raise err
            stdout.write("Converted modules: 2\n")
            stdout.flush()
            Path(command[-1]).write_bytes(b"second conversion")
            return subprocess.CompletedProcess(command, 0)

        with unittest.mock.patch.object(title_run.subprocess, "run", side_effect=convert), \
                unittest.mock.patch.object(title_run, "host_is_intel", return_value=False), \
                unittest.mock.patch.object(title_run.time, "sleep"):
            executable = title_run.prepare("PPSA00001", {"package": source}, {}, "linux", build, work)
        self.assertEqual(attempts, 3)
        self.assertEqual(executable.read_bytes(), b"second conversion")

    def test_clean_up_keeps_the_directories_staged_before_the_scan(self):
        source = package(self.root / "pkg", "PPSA00001")
        elf = b"\x7fELF" + bytes(60)
        files = {"eboot.bin": elf, "sce_module/nested/optional.prx": elf, "Media/Empty/nested/optional.prx": elf,
                 "Media/Empty/locked/locked.prx": b"\x4f\x15\x3d\x1d" + bytes(60)}
        for name, data in files.items():
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_bytes(data)
        executable, commands, staged, work = self.prepare_with_relinker_report("", {"relink": ["--module-dir", "Media/Empty"]}, source)
        self.assertEqual(executable.read_bytes(), b"first conversion")
        self.assertEqual(staged, ["eboot.elf"])
        self.assertEqual(sorted(path.relative_to(work / "input").as_posix() for path in (work / "input").rglob("*")),
                         ["Media", "Media/Empty", "eboot.elf", "sce_module"])

    def test_files_are_staged_without_touching_the_package(self):
        source = package(self.root / "pkg", "PPSA00001")
        (source / "id1").mkdir()
        (source / "id1/autoexec.cfg").write_text("old\n", encoding="utf-8")
        (source / "id1/pak0.pak").write_bytes(b"bundled data")
        work = self.root / "work"
        title_run.link_tree(source, work / "app0", {"sce_module"})
        content = self.root / "content"
        (content / "quake").mkdir(parents=True)
        (content / "quake/pak0.pak").write_bytes(b"PACK")
        files = {"app0/id1/autoexec.cfg": {"text": "r_rtshadows 0\n"}, "app0/id1/pak0.pak": {"content": "quake/pak0.pak"},
                 "data/media/clip.mp4": {"content": "media/clip.mp4"}}
        self.assertEqual(title_run.stage_files(files, work, content), ["media/clip.mp4"])
        self.assertEqual((work / "app0/id1/autoexec.cfg").read_bytes(), b"r_rtshadows 0\n")
        self.assertEqual((source / "id1/autoexec.cfg").read_text(encoding="utf-8"), "old\n")
        self.assertEqual((work / "app0/id1/pak0.pak").read_bytes(), b"PACK")
        self.assertEqual((source / "id1/pak0.pak").read_bytes(), b"bundled data")
        self.assertFalse((work / "data/media/clip.mp4").exists())

    def test_save_files_are_staged_beside_the_executable(self):
        work = self.root / "work"
        work.mkdir()
        content = self.root / "content"
        (content / "save/SaveData1").mkdir(parents=True)
        (content / "save/SaveData1/slot_0.sav").write_bytes(b"\x00save\xff")
        (content / "save/SaveData1.param").write_bytes(b"param")
        files = {"_sd/SaveData1/slot_0.sav": {"content": "save/SaveData1/slot_0.sav"}, "_sd/SaveData1.param": {"content": "save/SaveData1.param"}}
        title_run.check_files(files)

        self.assertEqual(title_run.stage_files(files, work, content), [])

        self.assertEqual((work / "_sd/SaveData1/slot_0.sav").read_bytes(), b"\x00save\xff")
        self.assertEqual((work / "_sd/SaveData1.param").read_bytes(), b"param")

    def test_files_override_read_only_bundled_assets(self):
        source = package(self.root / "pkg", "PPSA00001")
        content = self.root / "content"
        content.mkdir()
        (content / "replacement.bin").write_bytes(b"external")
        files = {"app0/config.ini": {"text": "override"}, "app0/asset.bin": {"content": "replacement.bin"}}
        for name in ("config.ini", "asset.bin"):
            original = source / name
            original.write_bytes(b"bundled")
            original.chmod(stat.S_IREAD)
        work = self.root / "work"
        title_run.link_tree(source, work / "app0", {"sce_module"})

        self.assertEqual(title_run.stage_files(files, work, content), [])

        self.assertEqual((work / "app0/config.ini").read_bytes(), b"override")
        self.assertEqual((work / "app0/asset.bin").read_bytes(), b"external")
        for name in ("config.ini", "asset.bin"):
            original = source / name
            self.assertEqual(original.read_bytes(), b"bundled")
            self.assertFalse(original.stat().st_mode & stat.S_IWRITE)

    def test_missing_external_content_preserves_the_staged_package_file(self):
        source = package(self.root / "pkg", "PPSA00001")
        (source / "id1").mkdir()
        (source / "id1/pak0.pak").write_bytes(b"bundled data")
        content = self.root / "content"
        content.mkdir()
        files = {"app0/id1/pak0.pak": {"content": "quake/pak0.pak"},
                 "data/clip.mp4": {"content": "media/clip.mp4"}}
        for index, content_dir in enumerate((None, content)):
            with self.subTest(content=content_dir):
                work = self.root / f"work-{index}"
                title_run.link_tree(source, work / "app0", {"sce_module"})
                missing = title_run.stage_files(files, work, content_dir)
                target = work / "app0/id1/pak0.pak"
                self.assertTrue(target.is_file(), "the run must retain the package's data file")
                self.assertEqual(target.read_bytes(), b"bundled data")
                self.assertEqual(missing, ["media/clip.mp4"])

    def test_a_non_ascii_title_name_is_reported_as_utf8(self):
        package(self.root / "games/PPSA00001", "PPSA00001", name="テスト")
        out = self.root / "out"
        build = self.root / "build"
        build.mkdir()
        source = self.root / "source"
        subprocess.run(["git", "init", "-q", str(source)], check=True)
        subprocess.run(["git", "-C", str(source), "-c", "user.name=AnyPS5", "-c", "user.email=anyps5@example.invalid", "-c", "commit.gpgsign=false",
                        "commit", "-q", "--allow-empty", "-m", "source"], check=True)
        (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={source}\n", encoding="utf-8")
        done = subprocess.run([sys.executable, str(Path(title_run.__file__)), "--games", str(self.root / "games"), "--out", str(out),
                               "--build", str(build), "--runs", "1", "PPSA00001"],
                              capture_output=True, env={**os.environ, "PYTHONIOENCODING": "cp1252"}, timeout=120)
        self.assertEqual(done.returncode, 0, done.stderr.decode("utf-8", "replace"))
        stdout = done.stdout.decode("utf-8")
        self.assertIn("| テスト | PPSA00001 |", stdout)
        self.assertIn(f"written to {out.resolve()}", stdout)

    def test_repeated_title_ids_run_once_in_request_order(self):
        first, second = "PPSA00002", "PPSA00001"
        games = self.root / "games"
        out = self.root / "out"
        for title_id in (first, second):
            package(games / title_id, title_id)

        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            (work / "relink.log").write_text("", encoding="utf-8")
            return work / title_id

        with patch.object(title_run, "prepare", side_effect=prepare) as prepared, \
                patch.object(title_run, "Session") as session, patch("sys.stdout"), \
                patch.object(title_run, "git", side_effect=lambda root, *args: "abc1234" if args[0] == "rev-parse" else ""):
            session.return_value.alive.return_value = False
            session.return_value.exit_code.return_value = 0
            result = title_run.main(["--games", str(games), "--out", str(out), "--runs", "2", first, second, first])

        self.assertEqual(result, 0)
        self.assertEqual([call.args[0] for call in prepared.call_args_list], [first, second])
        self.assertEqual(session.call_count, 4)
        [report] = out.glob("*/summary.json")
        self.assertTrue(report.with_suffix(".md").is_file())
        titles = json.loads(report.read_text(encoding="utf-8"))["titles"]
        self.assertEqual({title_id: [run["cache"] for run in title["runs"]] for title_id, title in titles.items()},
                         {first: ["cold", "warm"], second: ["cold", "warm"]})

    def test_json_comparison_is_the_only_output_on_stdout(self):
        package(self.root / "games/PPSA00001", "PPSA00001")
        titles = self.root / "titles.json"
        titles.write_text(json.dumps({"PPSA00001": {"seconds": 90, "files": {"app0/pak0.pak": {"content": "pak0.pak"}}}}), encoding="utf-8")
        previous = self.root / "previous.json"
        previous.write_text(json.dumps(summary({"PPSA00001": {"name": "Game", "version": "01.000.000", "runs": [run("rendering", fps=30.0), run("rendering", "warm", fps=30.0)]}})),
                            encoding="utf-8")

        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("", encoding="utf-8")
            return work / title_id

        def run_title(executable, work, run_dir, seconds, extra_env, pad=None):
            return {"outcome": "exited", "exit_code": 0, "seconds": 0.1, "presents": 0, "fps": 0.0, "first_error": "", "warnings": {},
                    "frames": [], "report": None, "os": "", "gpu": "", "driver": "", "cpu": ""}

        out = self.root / "out"
        with tempfile.TemporaryFile("w+", encoding="utf-8") as stdout, tempfile.TemporaryFile("w+", encoding="utf-8") as stderr:
            with unittest.mock.patch.object(title_run, "prepare", side_effect=prepare), \
                    unittest.mock.patch.object(title_run, "run_title", side_effect=run_title), \
                    unittest.mock.patch.object(title_run, "git", side_effect=lambda root, *args: "abc1234" if args[0] == "rev-parse" else ""), \
                    unittest.mock.patch("sys.stdout", stdout), unittest.mock.patch("sys.stderr", stderr):
                title_run.main(["--games", str(self.root / "games"), "--out", str(out), "--build", str(self.root / "build"), "--titles", str(titles),
                                "--runs", "2", "--compare", str(previous), "--json", "PPSA00001"])
            stdout.seek(0)
            stderr.seek(0)
            printed, progress = stdout.read(), stderr.read()
        compared = json.loads(printed)["titles"]["PPSA00001"]
        self.assertEqual(compared["fps"], {"before": 30.0, "now": 0.0})
        self.assertIn("context", compared)
        self.assertEqual(compared["context"]["status"], "unknown")
        self.assertEqual(compared["context"]["now"]["requestedSeconds"], 90)
        self.assertEqual(compared["context"]["now"]["missingContent"], ["pak0.pak"])
        self.assertEqual(compared["context"]["now"]["runCaches"], ["cold", "warm"])
        self.assertIsNone(compared["context"]["before"]["requestedSeconds"])
        self.assertIsNone(compared["context"]["before"]["missingContent"])
        self.assertEqual(json.loads(next(out.glob("*/summary.json")).read_text(encoding="utf-8"))["titles"]["PPSA00001"]["seconds"], 90)
        self.assertIn("PPSA00001: --content lacks pak0.pak; running without\n", progress)
        self.assertIn("PPSA00001 run1: exited\nPPSA00001 run2: exited\n", progress)
        self.assertIn(f"written to {out.resolve()}", progress)

    def cancelled_main(self, prepare, run_title):
        package(self.root / "games/PPSA00001", "PPSA00001")
        out = self.root / "out"
        with tempfile.TemporaryFile("w+", encoding="utf-8") as stdout:
            with unittest.mock.patch.object(title_run, "prepare", side_effect=prepare), \
                    unittest.mock.patch.object(title_run, "run_title", side_effect=run_title), \
                    unittest.mock.patch("sys.stdout", stdout):
                result = title_run.main(["--games", str(self.root / "games"), "--out", str(out), "--build", str(self.root / "build"),
                                         "--runs", "2", "PPSA00001"])
            stdout.seek(0)
            printed = stdout.read()
        [report] = out.glob("*/summary.json")
        lock = title_run.lock_work(out / "work/PPSA00001.lock")
        self.assertIsNotNone(lock)
        lock.close()
        return result, printed, json.loads(report.read_text(encoding="utf-8")), report.with_suffix(".md").read_text(encoding="utf-8")

    def test_cancelling_a_run_records_the_completed_runs_and_the_cancelled_one(self):
        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("", encoding="utf-8")
            return work / title_id

        results = iter([{"outcome": "exited", "exit_code": 0, "seconds": 0.1, "presents": 0, "fps": 0.0, "first_error": "", "warnings": {},
                         "frames": [], "report": None, "os": "", "gpu": "", "driver": "", "cpu": ""}, KeyboardInterrupt()])

        def run_title(*args, **kwargs):
            result = next(results)
            if isinstance(result, BaseException):
                raise result
            return result

        result, printed, summary, markdown = self.cancelled_main(prepare, run_title)
        self.assertEqual(result, title_run.CANCELLED_EXIT)
        self.assertEqual(summary["cancelled"], {"title": "PPSA00001", "name": "Game", "run": 2})
        self.assertEqual([run["outcome"] for run in summary["titles"]["PPSA00001"]["runs"]], ["exited"])
        self.assertIn("Cancelled: Game (PPSA00001) during run 2", markdown)
        self.assertIn("PPSA00001 run1: exited\nPPSA00001 run2: cancelled\n", printed)

    def test_cancelling_the_preparation_records_no_run(self):
        def prepare(*args, **kwargs):
            raise KeyboardInterrupt

        result, printed, summary, markdown = self.cancelled_main(prepare, None)
        self.assertEqual(result, title_run.CANCELLED_EXIT)
        self.assertEqual(summary["cancelled"], {"title": "PPSA00001", "name": "Game", "run": None})
        self.assertEqual(summary["titles"], {})
        self.assertIn("Cancelled: Game (PPSA00001) during preparation", markdown)
        self.assertIn("PPSA00001 preparation: cancelled\n", printed)

    def test_cancelling_first_run_keeps_red_zone_on_cancellation_record(self):
        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("Red-zone framing: 1 of 42 red-zone leaves left unframed\n", encoding="utf-8")
            return work / title_id

        def run_title(*args, **kwargs):
            raise KeyboardInterrupt

        result, _, summary, _ = self.cancelled_main(prepare, run_title)
        self.assertEqual(result, title_run.CANCELLED_EXIT)
        self.assertEqual(
            summary["cancelled"]["red_zone"],
            {"leaves": 42, "unframed": 1, "images_without_bounds": 0, "skipped": []},
        )

    def test_preparation_failure_after_relink_preserves_red_zone_and_error(self):
        games = self.root / "games"
        package = games / "title"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").write_bytes(b"")
        (package / "sce_sys/param.json").write_text(json.dumps({"titleId": "PPSA00001", "localizedParameters": {"en-US": {"titleName": "Game"}}, "contentVersion": "1.0"}), encoding="utf-8")
        out = self.root / "out"
        build = self.root / "build"
        build.mkdir()
        (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:PATH={title_run.ROOT}\n", encoding="utf-8")

        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("error: unrelated earlier line\nRed-zone framing: 0 of 120 red-zone leaves left unframed\n", encoding="utf-8")
            return work / title_id

        with patch.object(title_run, "prepare", side_effect=prepare), \
                patch.object(title_run, "stage_files", side_effect=RuntimeError("staging failed")), \
                patch.object(title_run, "git", return_value="abc1234"):
            with io.StringIO() as buf, contextlib.redirect_stdout(buf):
                rc = title_run.main(["--games", str(games), "--out", str(out), "--build", str(build), "--runs", "1", "PPSA00001"])
        self.assertEqual(rc, 0)
        summary_path = next(out.glob("*/summary.json"))
        summary = json.loads(summary_path.read_text(encoding="utf-8"))
        title = summary["titles"]["PPSA00001"]
        self.assertEqual(title["red_zone"], {"leaves": 120, "unframed": 0, "images_without_bounds": 0, "skipped": []})
        self.assertEqual(title["runs"][0]["outcome"], "relink-failed")
        self.assertIn("staging failed", title["runs"][0]["first_error"])

    def test_cancelling_staging_after_relink_preserves_red_zone_and_log(self):
        games = self.root / "games"
        package = games / "title"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").write_bytes(b"")
        (package / "sce_sys/param.json").write_text(json.dumps({"titleId": "PPSA00001", "localizedParameters": {"en-US": {"titleName": "Game"}}, "contentVersion": "1.0"}), encoding="utf-8")
        out = self.root / "out"
        build = self.root / "build"
        build.mkdir()
        (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:PATH={title_run.ROOT}\n", encoding="utf-8")

        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("Red-zone framing: 2 of 80 red-zone leaves left unframed\n", encoding="utf-8")
            return work / title_id

        with patch.object(title_run, "prepare", side_effect=prepare), \
                patch.object(title_run, "stage_files", side_effect=KeyboardInterrupt), \
                patch.object(title_run, "git", return_value="abc1234"):
            with io.StringIO() as buf, contextlib.redirect_stdout(buf):
                rc = title_run.main(["--games", str(games), "--out", str(out), "--build", str(build), "--runs", "1", "PPSA00001"])
        self.assertEqual(rc, title_run.CANCELLED_EXIT)
        run_dir = next(out.glob("abc1234-*"))
        summary = json.loads((run_dir / "summary.json").read_text(encoding="utf-8"))
        self.assertEqual(
            summary["cancelled"]["red_zone"],
            {"leaves": 80, "unframed": 2, "images_without_bounds": 0, "skipped": []},
        )
        copied = run_dir / "PPSA00001" / "relink.log"
        self.assertIn("Red-zone framing: 2 of 80 red-zone leaves left unframed", copied.read_text(encoding="utf-8"))

    def test_cli_forwards_frame_red_zone_and_guards_non_windows(self):
        games = self.root / "games"
        package = games / "title"
        (package / "sce_sys").mkdir(parents=True)
        (package / "eboot.bin").write_bytes(b"")
        (package / "sce_sys/param.json").write_text(json.dumps({"titleId": "PPSA00001", "localizedParameters": {"en-US": {"titleName": "Game"}}, "contentVersion": "1.0"}), encoding="utf-8")
        out = self.root / "out"
        build = self.root / "build"
        build.mkdir()
        (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:PATH={title_run.ROOT}\n", encoding="utf-8")
        seen = []

        def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
            seen.append(frame_red_zone)
            work.mkdir(parents=True, exist_ok=True)
            (work / "relink.log").write_text("", encoding="utf-8")
            return work / title_id

        fake_run = {"outcome": "exited", "exit_code": 0, "seconds": 0.1, "presents": 0, "fps": 0.0,
                    "first_error": "", "warnings": {}, "frames": [], "report": None, "os": "", "gpu": "", "driver": "", "cpu": ""}
        for extra, expected in (([], False), (["--frame-red-zone"], True)):
            seen.clear()
            with patch.object(title_run, "prepare", side_effect=prepare), \
                    patch.object(title_run, "run_title", return_value=dict(fake_run)), \
                    patch.object(title_run, "host_platform", return_value="windows"), \
                    patch.object(title_run, "git", return_value="abc1234"):
                with io.StringIO() as buf, contextlib.redirect_stdout(buf):
                    rc = title_run.main(["--games", str(games), "--out", str(out), "--build", str(build), "--runs", "1", *extra, "PPSA00001"])
            self.assertEqual(rc, 0)
            self.assertEqual(seen, [expected])
        with patch.object(title_run, "host_platform", return_value="linux"), \
                io.StringIO() as err, contextlib.redirect_stderr(err):
            with self.assertRaises(SystemExit) as caught:
                title_run.main(["--games", str(games), "--out", str(out), "--build", str(build), "--frame-red-zone", "PPSA00001"])
            self.assertNotEqual(caught.exception.code, 0)
            self.assertIn("only supported on Windows", err.getvalue())

    def test_a_cancelled_run_kills_its_session(self):
        work = self.root / "work"
        work.mkdir()
        with patch.object(title_run, "Session") as session, patch.object(title_run.time, "sleep", side_effect=KeyboardInterrupt), \
                self.assertRaises(KeyboardInterrupt):
            session.return_value.alive.return_value = True
            title_run.run_title(work / "PPSA00001.exe", work, self.root / "run1", 60, {})
        session.return_value.kill.assert_called_once_with()

    def test_a_stop_signal_while_the_title_starts_kills_it(self):
        number = getattr(title_run.signal, title_run.STOP_SIGNALS[0])
        work = self.root / "work"
        work.mkdir()
        popen = subprocess.Popen
        stages = {"process": None}
        if os.name == "nt":
            stages.update(job=(title_run.kernel32, "AssignProcessToJobObject"), watcher=(title_run.threading.Event, "wait"))

        def interrupting(function):
            def call(*args, **kwargs):
                result = function(*args, **kwargs)
                title_run.signal.raise_signal(number)
                return result
            return call

        for stage, target in stages.items():
            with self.subTest(stage=stage):
                children = []

                def start(command, *args, **kwargs):
                    child = popen([sys.executable, "-c", "import time; time.sleep(60)"], *args, **kwargs)
                    children.append(child)
                    self.addCleanup(lambda: child.poll() is None and (child.kill(), child.wait()))
                    return child

                with contextlib.ExitStack() as stack:
                    stack.enter_context(patch.object(title_run.subprocess, "Popen", interrupting(start) if target is None else start))
                    if target is not None:
                        stack.enter_context(patch.object(*target, interrupting(getattr(*target))))
                    stack.enter_context(title_run.cancel_on_stop_signals())
                    with self.assertRaises(KeyboardInterrupt):
                        title_run.run_title(work / "PPSA00001.exe", work, self.root / f"run-{stage}", 60, {})
                self.assertEqual(len(children), 1)
                self.assertTrue(wait_until(lambda: children[0].poll() is not None, 5), f"the title outlived a stop signal during {stage}")

    def held_work(self):
        work = self.root / "work"
        work.mkdir()
        held = (work / "PPSA00001.exe").open("wb")
        self.addCleanup(held.close)
        return work, held

    @unittest.skipUnless(os.name == "nt", "sharing violations are Windows-specific")
    def test_resetting_waits_for_a_file_held_open_for_a_moment(self):
        work, held = self.held_work()
        release = threading.Timer(0.5, held.close)
        release.start()
        self.addCleanup(release.join)
        title_run.reset_work(work)
        self.assertEqual(list(work.iterdir()), [])

    @unittest.skipUnless(os.name == "nt", "sharing violations are Windows-specific")
    def test_resetting_stops_waiting_for_a_file_that_stays_open(self):
        work, _ = self.held_work()
        started = time.monotonic()
        with patch.object(title_run, "LOCKED_SECONDS", 0.5), self.assertRaisesRegex(OSError, "still in use by another process after 0.5 s"):
            title_run.reset_work(work)
        self.assertLess(time.monotonic() - started, 5)

    @unittest.skipUnless(os.name == "nt", "sharing violations are Windows-specific")
    def test_starting_waits_for_an_executable_held_for_a_moment(self):
        popen = subprocess.Popen
        attempts = []

        def start(*args, **kwargs):
            attempts.append(args)
            if len(attempts) == 1:
                raise OSError(13, "The process cannot access the file because it is being used by another process", None, 32)
            return popen(*args, **kwargs)

        with patch.object(title_run.subprocess, "Popen", side_effect=start), \
                title_run.running([sys.executable, "-c", "import time; time.sleep(60)"], Path.cwd(), dict(os.environ),
                                  subprocess.DEVNULL, subprocess.DEVNULL) as session:
            self.assertTrue(session.alive())
        self.assertEqual(len(attempts), 2)
        self.assertFalse(session.alive())

    @unittest.skipUnless(os.name == "nt", "job objects are Windows-specific")
    def test_a_refused_job_assignment_fails_at_once_without_relaunching(self):
        popen = subprocess.Popen
        attempts = []

        def start(*args, **kwargs):
            attempts.append(popen(*args, **kwargs))
            return attempts[-1]

        started = time.monotonic()
        with patch.object(title_run.subprocess, "Popen", side_effect=start), \
                patch.object(title_run.kernel32, "AssignProcessToJobObject", return_value=0), \
                patch.object(title_run.ctypes, "get_last_error", return_value=5), \
                self.assertRaises(OSError) as caught:
            with title_run.running([sys.executable, "-c", "import time; time.sleep(60)"], Path.cwd(), dict(os.environ),
                                   subprocess.DEVNULL, subprocess.DEVNULL):
                pass
        self.assertEqual(getattr(caught.exception, "winerror", None), 5)
        self.assertNotIn("still in use", str(caught.exception))
        self.assertEqual(len(attempts), 1)
        self.assertLess(time.monotonic() - started, 5)
        attempts[0].wait(10)
        self.assertIsNotNone(attempts[0].poll())

    @unittest.skipUnless(os.name == "nt", "sharing violations are Windows-specific")
    def test_a_stop_signal_ends_the_wait_for_a_held_executable(self):
        attempts = []

        def start(*args, **kwargs):
            attempts.append(args)
            title_run.cancellation["pending"] = True
            raise OSError(13, "The process cannot access the file because it is being used by another process", None, 32)

        started = time.monotonic()
        with patch.object(title_run.subprocess, "Popen", side_effect=start), self.assertRaises(KeyboardInterrupt):
            with title_run.running([sys.executable, "-c", "pass"], Path.cwd(), dict(os.environ), subprocess.DEVNULL, subprocess.DEVNULL):
                pass
        self.assertEqual(len(attempts), 1)
        self.assertFalse(title_run.cancellation["pending"])
        self.assertLess(time.monotonic() - started, 5)

    def test_a_stop_signal_cancels_and_the_previous_handler_returns(self):
        number = getattr(title_run.signal, title_run.STOP_SIGNALS[0])
        previous = title_run.signal.getsignal(number)
        with title_run.cancel_on_stop_signals():
            with self.assertRaises(KeyboardInterrupt):
                title_run.signal.raise_signal(number)
            self.assertEqual(title_run.signal.getsignal(number), title_run.signal.SIG_IGN)
        self.assertEqual(title_run.signal.getsignal(number), previous)


def wait_until(condition, seconds=10):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.1)
    return False


class NativeRuntimePreparationTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.package = package(self.root / "package", "PPSA00001")
        self.build = self.root / "build"
        self.libraries = self.build / "core/libs/libs"
        self.libraries.mkdir(parents=True)
        self.compiler = self.root / "configured compiler/bin"
        self.compiler.mkdir(parents=True)
        for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
            (self.compiler / name).write_bytes(b"compiler " + name.encode())
        for name in ("libc.prx", "libmimalloc.so", "mimalloc.dll", "mimalloc-redirect.dll", "libmimalloc.dylib",
                     "libTracyClient.so.0.14.1", "libTracyClient.dll", "libTracyClient.0.14.1.dylib", "unrelated.dll", "libunrelated.so"):
            (self.libraries / name).write_bytes(name.encode())
        self.sequence = 0

    def prepare(self, platform, cache="APS5_ENABLE_TRACY:BOOL=OFF\n"):
        (self.build / "CMakeCache.txt").write_text(
            "CMAKE_CXX_COMPILER:FILEPATH=" + (self.compiler / "g++.exe").as_posix() + "\n" + cache, encoding="utf-8")
        self.sequence += 1
        work = self.root / f"work{self.sequence}"
        work.mkdir()

        def convert(command, **kwargs):
            Path(command[-1]).write_bytes(b"converted fixture")
            return subprocess.CompletedProcess(command, 0)

        with patch.object(title_run, "host_is_intel", return_value=False), patch.object(title_run.subprocess, "run", side_effect=convert) as relink:
            executable = title_run.prepare("PPSA00001", {"package": self.package}, {}, platform, self.build, work)
        self.assertEqual(executable.read_bytes(), b"converted fixture")
        if platform == "macos":
            self.assertEqual(relink.call_args.args[0][1:-2], ["--macos", "--to-rosetta"])
        return {path.name: path.read_bytes() for path in (work / "libs").iterdir()}

    def test_prepare_stages_only_the_target_allocator_and_compiler_runtimes(self):
        cases = (("linux", {"libc.prx", "libmimalloc.so"}),
                 ("windows", {"libc.prx", "mimalloc.dll", "mimalloc-redirect.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"}),
                 ("macos", {"libc.prx", "libmimalloc.dylib"}))
        for platform, names in cases:
            with self.subTest(platform=platform):
                staged = self.prepare(platform)
                self.assertEqual(set(staged), names)
                for name in names:
                    self.assertEqual(staged[name], (b"compiler " if name.startswith(("libgcc", "libstdc++", "libwinpthread")) else b"") + name.encode())

    def test_prepare_stages_the_enabled_target_tracy_client(self):
        for platform, name in (("linux", "libTracyClient.so.0.14.1"), ("windows", "libTracyClient.dll"), ("macos", "libTracyClient.0.14.1.dylib")):
            with self.subTest(platform=platform):
                staged = self.prepare(platform, "APS5_ENABLE_TRACY:BOOL=ON\n")
                self.assertEqual(staged.get(name), name.encode())
                self.assertEqual([candidate for candidate in staged if "Tracy" in candidate], [name])

    def test_prepare_ignores_stale_tracy_when_disabled(self):
        for value in ("OFF", "TRACY-NOTFOUND", ""):
            with self.subTest(value=value):
                self.assertFalse(any("Tracy" in name for name in self.prepare("linux", f"APS5_ENABLE_TRACY:BOOL={value}\n")))

    def test_prepare_refuses_missing_or_ambiguous_enabled_tracy(self):
        (self.libraries / "libTracyClient.so.0.14.1").unlink()
        with self.assertRaisesRegex(RuntimeError, "Missing or ambiguous Tracy"):
            self.prepare("linux", "APS5_ENABLE_TRACY:BOOL=ON\n")
        for name in ("libTracyClient.so.0.13.1", "libTracyClient.so.0.14.1"):
            (self.libraries / name).write_bytes(name.encode())
        with self.assertRaisesRegex(RuntimeError, "Missing or ambiguous Tracy"):
            self.prepare("linux", "APS5_ENABLE_TRACY:BOOL=ON\n")

    def test_prepare_does_not_stage_an_allocator_for_linux_sanitizer_builds(self):
        for name in ("ANYPS5_ENABLE_ASAN", "ANYPS5_ENABLE_TSAN"):
            with self.subTest(option=name):
                staged = self.prepare("linux", f"{name}:BOOL=ON\n")
                self.assertEqual(staged, {"libc.prx": b"libc.prx"})
        staged = self.prepare("linux", "ANYPS5_ENABLE_ASAN:BOOL=OFF\nANYPS5_ENABLE_TSAN:BOOL=FALSE\n")
        self.assertEqual(staged.get("libmimalloc.so"), b"libmimalloc.so")

    def test_prepare_refuses_a_missing_target_allocator(self):
        (self.libraries / "libmimalloc.so").unlink()
        with self.assertRaises(FileNotFoundError):
            self.prepare("linux")

    def test_prepare_accepts_a_tracy_symlink_to_a_regular_file(self):
        client = self.libraries / "libTracyClient.so.0.14.1"
        client.unlink()
        target = self.root / "client-runtime"
        target.write_bytes(b"linked Tracy client")
        try:
            client.symlink_to(target)
        except (OSError, NotImplementedError) as error:
            self.skipTest(f"symlinks unavailable: {error}")
        staged = self.prepare("linux", "APS5_ENABLE_TRACY:BOOL=ON\n")
        self.assertEqual(staged[client.name], b"linked Tracy client")


class PadTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name) / "work"
        self.work.mkdir()
        self.run_index = 0
        self.environment = dict(os.environ)
        self.environment.pop("APS5_PAD_RECORD", None)

    def run_with(self, pad, seconds=1, ready_after=0, recording="APS5_PAD_RECORDING 1\n0 0 128 128 128 128 0 0\n", extra_env=None):
        seen = {}
        clock = [0.0]
        self.run_index += 1
        run_dir = self.work.parent / f"run{self.run_index}"

        def sleep(seconds):
            clock[0] += seconds

        class FakeSession:
            def __init__(self, command, cwd, env, stdout, stderr, owned=None):
                seen["env"] = env
                self.recorded = False
                self.record = Path(env.get("APS5_PAD_RECORD") or run_dir / "pad-record.txt")
                if not self.record.is_absolute():
                    self.record = cwd / self.record

            def alive(self):
                if pad and not self.recorded and ready_after is not None and clock[0] >= ready_after:
                    self.record.parent.mkdir(parents=True, exist_ok=True)
                    self.record.write_text(recording, encoding="utf-8")
                    self.recorded = True
                return True

            def send_new_windows_to_back(self):
                pass

            def exit_code(self):
                return None

            def close(self):
                seen["closed"] = True

            def kill(self):
                pass

        with unittest.mock.patch.object(os, "environ", self.environment), \
                unittest.mock.patch.object(title_run, "Session", FakeSession), \
                unittest.mock.patch.object(title_run, "CLOSE_SECONDS", 0), \
                unittest.mock.patch.object(title_run.time, "monotonic", side_effect=lambda: clock[0]), \
                unittest.mock.patch.object(title_run.time, "sleep", side_effect=sleep):
            result = title_run.run_title(self.work / "eboot.exe", self.work, run_dir, seconds, extra_env or {}, pad)
        return result, seen["env"]

    def test_timeline_is_queued_after_the_delay(self):
        stale = self.work / "pad-input.txt"
        stale.write_text("cross\n", encoding="utf-8")
        result, env = self.run_with({"after_s": 0, "repeat": 2, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["right", "cross"]}]})
        self.assertEqual(env["APS5_PAD_INPUT_FILE"], str(stale))
        lines = stale.read_text(encoding="utf-8").splitlines()
        self.assertRegex(lines[0], r"^APS5_PAD_TIMELINE 1 [0-9]+ 2$")
        self.assertEqual(lines[1:], [f"0 200 {0x20 | 0x4000}", f"400 200 {0x20 | 0x4000}"])
        self.assertIsNotNone(result["pad_queued_s"])

    def test_timeline_preserves_inherited_replay_before_launch(self):
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        original = b"APS5_PAD_RECORDING 1\n0 10 128 128 128 128 0 0\n"
        command = self.work / "pad-input.txt"
        replay = self.work / "pad-record.txt"
        replay.write_bytes(original)
        self.environment["APS5_PAD_RECORD"] = replay.name
        for source, settings in ((replay, {}), (replay, {"APS5_PAD_RECORD": "", "APS5_TRACE_DIR": "."}),
                                 (command, {"APS5_PAD_RECORD": "other.txt"})):
            with self.subTest(source=source, settings=settings):
                self.environment["APS5_PAD_REPLAY"] = source.name
                command.write_bytes(original)
                with patch.object(title_run, "running", side_effect=AssertionError("unexpected launch")), \
                        self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY"):
                    self.run_with(pad, extra_env=settings)
                self.assertEqual(command.read_bytes(), original)
                self.assertEqual(replay.read_bytes(), original)
        self.environment["APS5_PAD_REPLAY"] = str(replay)
        result, env = self.run_with(pad, extra_env={"APS5_PAD_RECORD": "other.txt"})
        self.assertIsNotNone(result["pad_queued_s"])
        self.assertNotIn("APS5_PAD_REPLAY", env)
        self.assertEqual(replay.read_bytes(), original)

    def test_timeline_rejects_recording_alias_of_inherited_replay(self):
        replay = self.work / "saved.txt"
        original = b"APS5_PAD_RECORDING 1\n0 10 128 128 128 128 0 0\n"
        replay.write_bytes(original)
        try:
            os.link(replay, self.work / "alias.txt")
        except OSError as error:
            self.skipTest(f"hard links unavailable: {error}")
        self.environment["APS5_PAD_REPLAY"] = str(replay)
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            self.run_with(pad, extra_env={"APS5_PAD_RECORD": "alias.txt"})
        self.assertEqual(replay.read_bytes(), original)

    def test_timeline_rejects_dangling_replay_alias(self):
        try:
            (self.work / "link.txt").symlink_to("missing.txt")
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        self.environment["APS5_PAD_REPLAY"] = "link.txt"
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            self.run_with(pad, extra_env={"APS5_PAD_RECORD": "missing.txt"})
        self.assertFalse((self.work / "missing.txt").exists())

    def test_timeline_honors_empty_replay_override(self):
        self.environment["APS5_PAD_REPLAY"] = "saved.txt"
        saved = self.work / "saved.txt"
        saved.write_bytes(b"previous")
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        result, env = self.run_with(pad, extra_env={"APS5_PAD_REPLAY": "", "APS5_PAD_RECORD": "saved.txt"})
        self.assertIsNotNone(result["pad_queued_s"])
        self.assertNotIn("APS5_PAD_REPLAY", env)
        self.assertNotEqual(saved.read_bytes(), b"previous")

    def test_timeline_protects_relative_replay_in_eboot_directory(self):
        directory = self.work / "successor"
        directory.mkdir()
        (directory / "main").touch()
        saved = directory / "saved.txt"
        saved.write_bytes(b"previous")
        self.environment["APS5_PAD_REPLAY"] = saved.name
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            self.run_with(pad, extra_env={"APS5_EBOOT": str(directory / "main"), "APS5_PAD_RECORD": str(saved)})
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_timeline_checks_replay_across_successor_directories(self):
        pad = {"events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        saved = self.work.parent / "saved.txt"
        saved.write_bytes(b"previous")
        first = self.work / "next"
        second = first / "next"
        second.mkdir(parents=True)
        (first / "main").touch()
        (second / "main").touch()
        try:
            os.link(saved, first / "record.txt")
            os.link(saved, second / "saved.txt")
            os.link(saved, second / "later.txt")
        except OSError as error:
            self.skipTest(f"hard links unavailable: {error}")
        for replay, record, executable in (("../saved.txt", "record.txt", str(first / "main")),
                                           ("saved.txt", "later.txt", "next/main")):
            with self.subTest(replay=replay), self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
                self.environment["APS5_PAD_REPLAY"] = replay
                self.run_with(pad, extra_env={"APS5_EBOOT": executable, "APS5_PAD_RECORD": record})
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_replay_group_ignores_discarded_work_link(self):
        saved = self.work.parent / "saved.txt"
        saved.write_bytes(b"previous")
        try:
            os.link(saved, self.work / "record.txt")
        except OSError as error:
            self.skipTest(f"hard links unavailable: {error}")
        self.environment.update(APS5_PAD_REPLAY=str(saved), APS5_PAD_RECORD="record.txt")
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with patch.object(os, "environ", self.environment):
            title_run.check_pad_group({"pad": pad}, self.work, False)
        title_run.reset_work(self.work)
        result, _ = self.run_with(pad)
        self.assertIsNotNone(result["pad_queued_s"])
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_replay_reset_follows_case_alias_of_work(self):
        alias = self.work.with_name("Work")
        saved = self.work.parent / "saved.txt"
        saved.write_bytes(b"previous")
        target = self.work / "record.txt"
        try:
            if not alias.exists():
                alias.symlink_to(self.work, target_is_directory=True)
            target.symlink_to(saved)
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        alternate = alias / target.name
        child = {"APS5_PAD_REPLAY": str(saved), "APS5_PAD_RECORD": str(alternate)}
        with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            title_run.check_pad_replay(True, {}, child.copy(), self.work)
        title_run.check_pad_replay(True, {}, child.copy(), self.work, before_reset=True)
        child["APS5_PAD_REPLAY"] = str(target)
        with patch("stubgen.case_insensitive_directory", return_value=False), self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            title_run.check_pad_replay(True, {}, child, self.work, before_reset=True)
        title_run.reset_work(self.work)
        self.assertFalse(title_run.pad_paths_match(saved, alternate))
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_replay_checks_the_real_executable_directory(self):
        real = self.work.parent / "real"
        real.mkdir()
        (real / "main").touch()
        saved = real / "saved.txt"
        saved.write_bytes(b"previous")
        try:
            (self.work / "main").symlink_to(real / "main")
            os.link(saved, real / "record.txt")
        except OSError as error:
            self.skipTest(f"links unavailable: {error}")
        self.environment.update(APS5_PAD_REPLAY="saved.txt", APS5_EBOOT=str(self.work / "main"))
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
            self.run_with(pad, extra_env={"APS5_PAD_RECORD": "record.txt"})
        result, _ = self.run_with(pad, extra_env={"APS5_PAD_RECORD": "distinct.txt"})
        self.assertIsNotNone(result["pad_queued_s"])
        self.assertEqual(saved.read_bytes(), b"previous")

    def test_replay_discards_only_links_inside_the_old_work_tree(self):
        saved = self.work.parent / "saved.txt"
        saved.write_bytes(b"previous")
        external = self.work.parent / "external"
        previous = self.work / "previous"
        work = self.work.resolve()
        try:
            external.symlink_to(previous)
            previous.symlink_to(saved)
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        self.assertTrue(title_run.pad_paths_match(external, previous, work))
        self.assertFalse(title_run.pad_paths_match(external, saved, work))
        previous.unlink()
        os.link(saved, previous)
        self.assertFalse(title_run.pad_paths_match(external, saved, work))
        self.assertTrue(title_run.pad_paths_match(external, saved))

    def test_replay_reset_handles_prefixed_windows_link_targets(self):
        from pathlib import PureWindowsPath

        class WindowsPath(PureWindowsPath):
            def is_symlink(self):
                return self in links

            def readlink(self):
                return links[self]

            def resolve(self):
                return self

        for root, extended in (
            (WindowsPath("C:/runs"), WindowsPath("//?/C:/runs")),
            (WindowsPath("//server/share/runs"), WindowsPath("//?/UNC/server/share/runs")),
        ):
            work = root / "work"
            external = root / "external"
            previous = work / "previous"
            prefixed = extended / "work/previous"
            saved = root / "saved.txt"
            links = {external: prefixed, previous: saved, prefixed: saved}
            for target, expected in ((previous, True), (saved, False)):
                with self.subTest(root=root, target=target):
                    self.assertEqual(title_run.pad_paths_match(external, target, work), expected)
            self.assertTrue(title_run.pad_paths_match(external, saved))

    def test_replay_reset_recognizes_short_windows_names(self):
        from pathlib import PureWindowsPath

        short, full = "C:/Users/RUNNER~1", "C:/Users/runneradmin"

        class WindowsPath(PureWindowsPath):
            def is_symlink(self):
                return self.resolve() in links

            def readlink(self):
                return links[self.resolve()]

            def resolve(self):
                return type(self)(str(self).replace("RUNNER~1", "runneradmin"))

            def samefile(self, other):
                return self.resolve() == other.resolve()

        work = WindowsPath(full, "work")
        saved = WindowsPath(short, "saved.txt")
        links = {work / "record.txt": saved, WindowsPath(full, "external"): WindowsPath(short, "work/record.txt")}
        for name in ("work", "Work"):
            record = WindowsPath(short, name, "record.txt")
            with self.subTest(name=name):
                self.assertTrue(title_run.pad_paths_match(saved, record))
                self.assertFalse(title_run.pad_paths_match(saved, record, work))
                self.assertTrue(title_run.pad_paths_match(work / "record.txt", record, work))
        self.assertFalse(title_run.pad_paths_match(WindowsPath(short, "external"), saved, work))
        self.assertFalse(title_run.pad_paths_match(WindowsPath(full, "work~1/other.txt"), work / "other.txt", work))

    def test_replay_parent_traversal_follows_the_host(self):
        work = self.work.resolve()
        sibling = work.parent / "sibling"
        external = work.parent / "external"
        sibling.mkdir()
        (external / "sub").mkdir(parents=True)
        try:
            (sibling / "link").symlink_to(external / "sub", target_is_directory=True)
        except OSError as error:
            self.skipTest(f"symlinks unavailable: {error}")
        replay = work / "../sibling/link/../record.txt"
        recordings = [directory / "record.txt" for directory in (external, sibling)]
        for recording in recordings:
            recording.write_bytes(b"previous")
        for recording in recordings:
            matches = replay.samefile(recording)
            self.assertEqual(matches, recording.parent == (sibling if os.name == "nt" else external))
            for reset in (work, None):
                self.assertEqual(title_run.pad_paths_match(replay, recording, reset), matches)
                self.assertEqual(title_run.pad_paths_match(recording, replay, reset), matches)
            self.assertEqual(title_run.pad_paths_match(work / "app0/../../sibling/link/../record.txt", recording, work), matches)

    def test_replay_reset_distinguishes_windows_directory_identities(self):
        from pathlib import PureWindowsPath

        class WindowsPath(PureWindowsPath):
            def samefile(self, other):
                return directories[self.parts].samefile(directories[other.parts])

            def is_symlink(self):
                return self.parts == alias.parts

            def readlink(self):
                return recording

            def resolve(self):
                return self

        work = WindowsPath("C:/runs/PPSA00001")
        sibling = WindowsPath("C:/runs/ppsa00001")
        alias = sibling / "alias"
        recording = work / "record.txt"
        external = self.work.parent / "external"
        external.mkdir()
        for reset, other in ((self.work, external), (self.work, self.work), (self.work.parent / "missing", external)):
            directories = {work.parts: reset, sibling.parts: other}
            for replay in (alias, work / ".." / sibling.name / "alias"):
                with self.subTest(reset=reset, other=other, replay=replay):
                    self.assertEqual(title_run.pad_paths_match(replay, recording, work), other == external)

    def test_replay_checks_case_distinct_windows_successors(self):
        from pathlib import PureWindowsPath

        class WindowsPath(PureWindowsPath):
            def resolve(self):
                return self

            def is_symlink(self):
                return False

            def is_file(self):
                return self.parts == executable.parts

            def local(self):
                if self.parts in directories:
                    return directories[self.parts]
                return directories[self.parent.parts] / self.name

            def samefile(self, other):
                return self.local().samefile(other.local())

        work = WindowsPath("C:/runs/PPSA00001")
        sibling = WindowsPath("C:/runs/ppsa00001")
        executable = sibling / "main.exe"
        external = self.work.parent / "external"
        external.mkdir()
        saved = external / "saved.txt"
        saved.write_bytes(b"previous")
        try:
            os.link(saved, external / "record.txt")
        except OSError as error:
            self.skipTest(f"hard links unavailable: {error}")
        directories = {work.parts: self.work, sibling.parts: external}
        child = {"APS5_PAD_REPLAY": "saved.txt", "APS5_EBOOT": str(executable), "APS5_PAD_RECORD": "record.txt"}
        with patch.object(title_run, "Path", WindowsPath):
            for reset in (False, True):
                with self.subTest(reset=reset), self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
                    title_run.check_pad_replay(True, {}, child.copy(), work, reset)
                title_run.check_pad_replay(True, {}, dict(child, APS5_PAD_RECORD="separate.txt"), work, reset)
            with patch("stubgen.case_insensitive_directory", return_value=True):
                for resetting in (None, work):
                    with self.subTest(resetting=resetting):
                        self.assertFalse(title_run.pad_paths_match(sibling / saved.name, work / "SAVED.txt", resetting))
                        self.assertFalse(title_run.pad_paths_match(work / "SAVED.txt", sibling / saved.name, resetting))
            directories[work.parts] = external
            title_run.check_pad_replay(True, {}, child.copy(), work, before_reset=True)
            with self.assertRaisesRegex(SystemExit, "APS5_PAD_REPLAY.*APS5_PAD_RECORD"):
                title_run.check_pad_replay(True, {}, child, work)

    def test_replay_case_variants_follow_the_volume(self):
        replay = self.work / "Pad.txt"
        recording = self.work / "pad.txt"
        replay.write_bytes(b"previous")
        aliases = recording.exists()
        self.assertEqual(title_run.pad_paths_match(replay, recording), aliases)
        replay.unlink()
        self.assertEqual(title_run.pad_paths_match(replay, recording), aliases)
        with patch.object(title_run.sys, "platform", "linux"):
            self.assertEqual(title_run.pad_paths_match(replay, recording), aliases)

    def test_ambient_replay_does_not_override_catalog_pad(self):
        self.environment["APS5_PAD_REPLAY"] = "ambient.txt"
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}
        result, env = self.run_with(pad)
        self.assertIsNone(env.get("APS5_PAD_REPLAY"))
        self.assertIsNotNone(result["pad_queued_s"])
        _, env = self.run_with(None)
        self.assertEqual(env["APS5_PAD_REPLAY"], "ambient.txt")
        _, env = self.run_with(None, extra_env={"APS5_PAD_REPLAY": "catalog.txt"})
        self.assertEqual(env["APS5_PAD_REPLAY"], "catalog.txt")

    def test_no_pad_leaves_the_input_file_alone(self):
        self.environment["APS5_PAD_INPUT_FILE"] = str(self.work / "outside.txt")
        result, env = self.run_with(None)
        self.assertNotIn("APS5_PAD_INPUT_FILE", env)
        self.assertNotIn("pad_queued_s", result)

    def test_a_late_delay_queues_nothing(self):
        result, _ = self.run_with({"after_s": 30, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]})
        self.assertIsNone(result["pad_queued_s"])
        self.assertFalse((self.work / "pad-input.txt").exists())
        self.assertIn("minimum input delay not reached", (self.work.parent / f"run{self.run_index}" / "stderr.log").read_text())

    def test_delayed_first_read_does_not_lose_the_timeline(self):
        result, _ = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}, ready_after=0.5)
        self.assertGreaterEqual(result["pad_queued_s"], 0.5)

    def test_ready_input_still_waits_for_the_requested_delay(self):
        result, _ = self.run_with({"after_s": 0.5, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]})
        self.assertGreaterEqual(result["pad_queued_s"], 0.5)

    def test_no_first_read_queues_nothing(self):
        result, _ = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}, ready_after=None)
        self.assertIsNone(result["pad_queued_s"])
        self.assertFalse((self.work / "pad-input.txt").exists())
        self.assertIn("no fresh controller sample observed", (self.work.parent / f"run{self.run_index}" / "stderr.log").read_text())

    def test_incomplete_and_malformed_recordings_do_not_signal_readiness(self):
        for record in ["APS5_PAD_RECORDING 1\n", "APS5_PAD_RECORDING 1\n0 0 128 128 128 128 0 0",
                       "wrong header\n0 0 128 128 128 128 0 0\n", "APS5_PAD_RECORDING 1\n0 zz 128 128 128 128 0 0\n",
                       "APS5_PAD_RECORDING 1\n0 0 256 128 128 128 0 0\n", "APS5_PAD_RECORDING 1\n-1 0 128 128 128 128 0 0\n"]:
            with self.subTest(record=record):
                result, _ = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}, recording=record)
                self.assertIsNone(result["pad_queued_s"])
                self.assertFalse((self.work / "pad-input.txt").exists())

    def test_unchanged_recording_from_a_previous_run_is_not_readiness(self):
        previous = self.work / "previous.txt"
        previous.write_text("APS5_PAD_RECORDING 1\n0 0 128 128 128 128 0 0\n", encoding="utf-8")
        result, env = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]},
                                    ready_after=None, extra_env={"APS5_PAD_RECORD": "previous.txt"})
        self.assertEqual(env["APS5_PAD_RECORD"], "previous.txt")
        self.assertIsNone(result["pad_queued_s"])

    def test_relative_recording_override_observes_the_new_first_read(self):
        previous = self.work / "previous.txt"
        previous.write_text("APS5_PAD_RECORDING 1\n0 0 0 0 0 0 0 0\n", encoding="utf-8")
        result, env = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]},
                                    ready_after=0.5, extra_env={"APS5_PAD_RECORD": "previous.txt"})
        self.assertEqual(env["APS5_PAD_RECORD"], "previous.txt")
        self.assertGreaterEqual(result["pad_queued_s"], 0.5)

    def test_pad_recording_cannot_be_replaced_by_timeline(self):
        pad = {"after_s": 0, "events": [{"at_ms": 10, "hold_ms": 25, "buttons": ["cross"]}]}
        command = self.work / "pad-input.txt"
        original = b"APS5_PAD_RECORDING 1\n0 0 128 128 128 128 0 0\n"
        for name in (command.name, str(command), "record-link.txt"):
            with self.subTest(name=name):
                if name == "record-link.txt":
                    try:
                        (self.work / name).symlink_to(command)
                    except OSError as error:
                        self.skipTest(f"symlinks unavailable: {error}")
                command.write_bytes(original)
                with patch.object(title_run, "running", side_effect=AssertionError("unexpected launch")), \
                        self.assertRaisesRegex(SystemExit, "APS5_PAD_RECORD.*pad-input.txt"):
                    self.run_with(pad, extra_env={"APS5_PAD_RECORD": name})
                self.assertEqual(command.read_bytes(), original)

        alternate = self.work / "PAD-INPUT.TXT"
        aliases = alternate.exists()
        for existing in (False, True):
            with self.subTest(existing=existing, aliases=aliases):
                command.unlink(missing_ok=True)
                if existing:
                    alternate.write_bytes(b"previous")
                if aliases:
                    with self.assertRaisesRegex(SystemExit, "APS5_PAD_RECORD.*pad-input.txt"):
                        self.run_with(pad, extra_env={"APS5_PAD_RECORD": alternate.name})
                    self.assertEqual(alternate.exists(), existing)
                    if existing:
                        self.assertEqual(alternate.read_bytes(), b"previous")
                else:
                    result, _ = self.run_with(pad, extra_env={"APS5_PAD_RECORD": alternate.name})
                    self.assertIsNotNone(result["pad_queued_s"])
                    self.assertEqual(alternate.read_text(encoding="utf-8"), original.decode())

        result, env = self.run_with(pad, extra_env={"APS5_PAD_RECORD": "separate.txt"})
        self.assertIsNotNone(result["pad_queued_s"])
        self.assertEqual(env["APS5_PAD_RECORD"], "separate.txt")
        self.assertEqual((self.work / "separate.txt").read_text(encoding="utf-8"), original.decode())
        self.assertTrue(command.read_bytes().startswith(b"APS5_PAD_TIMELINE "))

    def test_empty_recording_override_gets_a_fresh_default(self):
        result, env = self.run_with({"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]},
                                    extra_env={"APS5_PAD_RECORD": ""})
        self.assertTrue(Path(env["APS5_PAD_RECORD"]).is_absolute())
        self.assertTrue(Path(env["APS5_PAD_RECORD"]).is_file())
        self.assertIsNotNone(result["pad_queued_s"])

    def test_default_audio_driver_is_dummy(self):
        self.environment.pop("SDL_AUDIODRIVER", None)
        _, env = self.run_with(None)
        self.assertEqual(env["SDL_AUDIODRIVER"], "dummy")

    def test_inherited_audio_driver_is_preserved(self):
        self.environment["SDL_AUDIODRIVER"] = "wasapi"
        _, env = self.run_with(None)
        self.assertEqual(env["SDL_AUDIODRIVER"], "wasapi")


class SessionTests(unittest.TestCase):
    WINDOW = ("import ctypes; user32 = ctypes.WinDLL('user32'); user32.CreateWindowExW.argtypes = [ctypes.c_uint, ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_uint] + [ctypes.c_int] * 4 + [ctypes.c_void_p] * 4; "
              "user32.CreateWindowExW(0x08000000, 'STATIC', 'title_run test', 0x10CF0000, 100, 100, 200, 200, None, None, None, None); message = ctypes.create_string_buffer(64)\n"
              "while user32.GetMessageW(message, None, 0, 0) > 0: user32.DispatchMessageW(message)")

    def start(self, code, **options):
        session = title_run.Session([sys.executable, "-c", code], Path.cwd(), dict(os.environ), subprocess.DEVNULL, subprocess.DEVNULL, **options)
        self.addCleanup(session.kill)
        return session

    def test_exit_code(self):
        session = self.start("import sys; sys.exit(3)")
        self.assertTrue(wait_until(lambda: not session.alive()))
        self.assertEqual(session.exit_code(), 3)

    @unittest.skipUnless(sys.platform.startswith("linux"), "child subreapers are Linux-specific")
    def test_exited_members_nobody_reaped_do_not_keep_it_alive(self):
        prctl = ctypes.CDLL(None, use_errno=True).prctl
        self.assertEqual(prctl(36, 1, 0, 0, 0), 0)
        self.addCleanup(prctl, 36, 0, 0, 0, 0)
        session = self.start("import subprocess, sys; subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'])")
        self.addCleanup(self.reap, session)
        self.assertTrue(wait_until(lambda: session.exit_code() == 0))
        self.assertTrue(session.alive())
        session.kill()
        self.assertTrue(wait_until(lambda: not session.alive()))
        os.killpg(session.process.pid, 0)
        with patch.object(title_run.os, "readlink", return_value="0"):
            self.assertTrue(session.alive())

    def reap(self, session):
        session.kill()
        try:
            while True:
                os.waitid(os.P_PGID, session.process.pid, os.WEXITED)
        except ChildProcessError:
            pass

    @unittest.skipUnless(os.name == "nt", "native handles are Windows-specific")
    @unittest.skipIf(ALIAS_INTERPRETER, ALIAS_REASON)
    def test_kill_releases_the_native_job_and_process_handles(self):
        get_handle_information = title_run.kernel32.GetHandleInformation
        get_handle_information.argtypes = (title_run.wintypes.HANDLE, ctypes.POINTER(title_run.wintypes.DWORD))
        flags = title_run.wintypes.DWORD()
        for interactive in (False, True):
            with self.subTest(interactive=interactive):
                session = self.start("import time; time.sleep(30)", interactive=interactive)
                self.assertIn(session.process.pid, session.process_ids())
                handles = (session.job, session.handles[session.process.pid])
                for handle in handles:
                    self.assertTrue(get_handle_information(handle, ctypes.byref(flags)))
                session.kill()
                for handle in handles:
                    self.assertFalse(get_handle_information(handle, ctypes.byref(flags)), "native handle remained open")
                    self.assertEqual(ctypes.get_last_error(), 6)
                self.assertFalse(session.alive())
                session.kill()

    @unittest.skipUnless(os.name == "nt", "LoadExec hand-over is Windows-specific")
    @unittest.skipIf(ALIAS_INTERPRETER, ALIAS_REASON)
    def test_exit_code_of_the_last_process(self):
        for status in (0, 7, 259):
            with self.subTest(status=status), tempfile.TemporaryDirectory() as directory:
                parent_status = 7 if status == 0 else 0
                launch, release, child_pid = (Path(directory) / name for name in ("launch", "release", "child-pid"))
                child = (f"import sys, time; from pathlib import Path; release = Path({str(release)!r})\n"
                         f"while not release.exists(): time.sleep(0.01)\nsys.exit({status})")
                parent = (f"import subprocess, sys, time; from pathlib import Path; launch = Path({str(launch)!r})\n"
                          "while not launch.exists(): time.sleep(0.01)\n"
                          f"child = subprocess.Popen([sys.executable, '-c', {child!r}])\n"
                          f"Path({str(child_pid)!r}).write_text(str(child.pid)); sys.exit({parent_status})")
                session = self.start(parent, interactive=True)
                self.assertIn(session.process.pid, session.process_ids())
                launch.touch()
                self.assertTrue(wait_until(lambda: session.process.poll() == parent_status))
                pid = int(child_pid.read_text())
                self.assertIn(pid, session.process_ids())
                self.assertTrue(session.alive())
                active = title_run.wintypes.DWORD()
                self.assertTrue(title_run.kernel32.GetExitCodeProcess(session.handles[pid], ctypes.byref(active)))
                self.assertEqual(active.value, 259)
                self.assertEqual(session.exit_code(), parent_status)
                with patch.object(session, "process_ids", return_value=set()):
                    self.assertEqual(session.exit_code(), parent_status)
                release.touch()
                self.assertTrue(wait_until(lambda: not session.alive()))
                self.assertEqual(session.exit_code(), status)
                self.assertEqual(title_run.classify(True, session.exit_code(), None, False, None), "crashed" if status else "exited")

    @unittest.skipUnless(os.name == "nt", "job process list is Windows-specific")
    @unittest.skipIf(ALIAS_INTERPRETER, ALIAS_REASON)
    def test_exit_code_ignores_processes_outside_owned(self):
        child = "import subprocess, time; time.sleep(1); subprocess.run(['cmd.exe', '/c', 'exit 0']); raise SystemExit(7)"
        session = self.start(f"import subprocess, sys; subprocess.Popen([sys.executable, '-c', {child!r}])", owned=Path(sys.executable).parent)
        self.assertTrue(wait_until(lambda: not session.alive()))
        self.assertEqual(session.exit_code(), 7)

    @unittest.skipUnless(os.name == "nt", "junctions are Windows-specific")
    @unittest.skipIf(ALIAS_INTERPRETER, ALIAS_REASON)
    def test_exit_code_follows_a_junctioned_interpreter(self):
        interpreter = Path(getattr(sys, "_base_executable", sys.executable))
        target = interpreter.parent
        directory = Path(tempfile.mkdtemp(prefix="title-run-junction-"))
        link = directory / "python"
        session = None
        try:
            made = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True, encoding="oem", errors="replace")
            if made.returncode != 0:
                self.skipTest("cannot create a junction: " + made.stderr.strip())
            child = "import subprocess, sys; subprocess.Popen([sys.executable, '-c', 'import time, sys; time.sleep(1); sys.exit(7)'])"
            session = title_run.Session([str(link / interpreter.name), "-c", child], Path.cwd(), dict(os.environ), subprocess.DEVNULL, subprocess.DEVNULL, owned=link)
            self.assertTrue(wait_until(lambda: not session.alive()))
            self.assertEqual(session.exit_code(), 7)
        finally:
            if session is not None:
                session.kill()
            if link.exists():
                try:
                    os.rmdir(link)
                except OSError:
                    pass
            if not link.exists():
                shutil.rmtree(directory, ignore_errors=True)

    @unittest.skipUnless(os.name == "nt", "window placement is Windows-specific")
    def test_new_windows_go_behind_the_others_without_polling(self):
        self.assert_new_windows_go_behind_the_others(self.WINDOW)

    @unittest.skipUnless(os.name == "nt", "window placement is Windows-specific")
    def test_windows_of_later_processes_go_behind_the_others_without_polling(self):
        self.assert_new_windows_go_behind_the_others(f"import subprocess, sys; subprocess.Popen([sys.executable, '-c', {self.WINDOW!r}])")

    def assert_new_windows_go_behind_the_others(self, code):
        user32 = title_run.user32
        if not user32.FindWindowW("Progman", None):
            self.skipTest("no desktop shell in this session")
        session = self.start(code)
        user32.GetWindow.restype = title_run.wintypes.HWND
        user32.GetWindow.argtypes = (title_run.wintypes.HWND, title_run.wintypes.UINT)
        name = title_run.ctypes.create_unicode_buffer(256)

        def below(window):
            classes, window = set(), user32.GetWindow(window, 2)
            while window:
                if user32.IsWindowVisible(window) and user32.GetClassNameW(window, name, 256):
                    classes.add(name.value)
                window = user32.GetWindow(window, 2)
            return classes

        self.assertTrue(wait_until(lambda: session.windows() and all(below(found) <= {"Progman", "WorkerW"} for found in session.windows())))
        rect = title_run.wintypes.RECT()
        user32.GetWindowRect(session.windows()[0], title_run.ctypes.byref(rect))
        self.assertEqual((rect.left, rect.top), (100, 100))

    def test_children_keep_it_alive_and_are_killed(self):
        session = self.start("import subprocess, sys; subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'])")
        self.assertTrue(wait_until(lambda: session.exit_code() == 0))
        self.assertTrue(session.alive())
        session.kill()
        self.assertTrue(wait_until(lambda: not session.alive()))


class ComparisonContextTests(unittest.TestCase):
    def recorded(self, outcome="rendering", fps=60):
        result = summary({"PPSA00001": {"name": "Fixture", "version": "1", "seconds": 60, "missing_content": [],
                                        "runs": [run(outcome, fps=fps), run(outcome, "warm", fps=fps)]}})
        result["driver_cache"] = "isolated"
        return result

    def test_each_recorded_difference_keeps_pairs_without_claiming_an_improvement(self):
        cases = [("contentVersion", "title", "version", "2"), ("os", "machine", "os", "Linux"),
                 ("cpu", "machine", "cpu", "Another CPU"), ("gpu", "machine", "gpu", "Another GPU"),
                 ("driver", "machine", "driver", "Another driver"), ("requestedSeconds", "title", "seconds", 120),
                 ("driverCache", "summary", "driver_cache", "shared (not isolated)"),
                 ("missingContent", "title", "missing_content", ["pak0.pak"])]
        for field, section, key, value in cases:
            with self.subTest(field=field):
                previous, now = self.recorded("blank", 10), self.recorded()
                target = now["titles"]["PPSA00001"] if section == "title" else now[section] if section == "machine" else now
                target[key] = value
                self.assertEqual(title_run.compare(now, previous), ([], []))
                compared = json.loads(title_run.compare_json(now, previous))["titles"]["PPSA00001"]
                self.assertEqual(compared["fps"], {"before": 10, "now": 60})
                self.assertEqual(compared["outcomes"], {"before": "blank", "now": "rendering"})
                self.assertEqual(compared["context"]["status"], "differing")
                self.assertEqual(compared["context"]["differences"], [field])
                self.assertEqual(compared["context"]["now"][field], value)
                self.assertEqual(compared["context"]["unknowns"], {"before": [], "now": []})
                markdown = title_run.render_markdown(now, previous)
                self.assertIn(f"differences: {field}", markdown)
                self.assertIn("exploratory", markdown)
                self.assertNotIn("Improvements", markdown)
                self.assertNotIn("Regressions", title_run.render_markdown(previous, now))

    def test_same_recorded_context_allows_both_outcome_directions(self):
        before, now = self.recorded("blank", 10), self.recorded()
        self.assertEqual(title_run.compare(now, before), ([], [("PPSA00001", "blank", "rendering")]))
        self.assertEqual(title_run.compare(before, now), ([("PPSA00001", "rendering", "blank")], []))
        compared = json.loads(title_run.compare_json(now, before))["titles"]["PPSA00001"]
        self.assertIn("context", compared)
        self.assertEqual(compared["context"]["status"], "matched")
        self.assertEqual(compared["context"]["before"], compared["context"]["now"])
        self.assertIn("Improvements (recorded context matched):", title_run.render_markdown(now, before))
        self.assertEqual(compared["provenance"]["now"]["status"], "unknown")

    def test_all_run_cache_classes_are_compared_even_when_last_runs_match(self):
        before, now = self.recorded("blank", 10), self.recorded()
        now["titles"]["PPSA00001"]["runs"][0]["cache"] = "warm"
        self.assertEqual(title_run.compare(now, before), ([], []))
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        self.assertEqual(compared["context"]["differences"], ["runCaches"])
        self.assertEqual(compared["context"]["before"]["runCaches"], ["cold", "warm"])
        self.assertEqual(compared["context"]["now"]["runCaches"], ["warm", "warm"])
        self.assertEqual(compared["fps"], {"before": 10, "now": 60})

    def test_missing_content_is_a_set_and_absence_is_unknown(self):
        before, now = self.recorded("blank"), self.recorded()
        before["titles"]["PPSA00001"]["missing_content"] = ["b", "a", "a"]
        now["titles"]["PPSA00001"]["missing_content"] = ["a", "b"]
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        self.assertIn("context", compared)
        context = compared["context"]
        self.assertEqual(context["status"], "matched")
        self.assertEqual(context["before"]["missingContent"], ["a", "b"])
        del before["titles"]["PPSA00001"]["missing_content"]
        now["titles"]["PPSA00001"]["missing_content"] = []
        self.assertEqual(title_run.compare(now, before), ([], []))
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        self.assertIn("context", compared)
        context = compared["context"]
        self.assertEqual(context["status"], "unknown")
        self.assertIsNone(context["before"]["missingContent"])
        self.assertEqual(context["now"]["missingContent"], [])
        self.assertEqual(context["unknowns"], {"before": ["missingContent"], "now": []})

    def test_absent_or_empty_cpu_is_unknown_on_each_side(self):
        for side in ("before", "now"):
            for value in (None, ""):
                with self.subTest(side=side, value=value):
                    before, now = self.recorded("blank"), self.recorded()
                    target = before if side == "before" else now
                    if value is None:
                        del target["machine"]["cpu"]
                    else:
                        target["machine"]["cpu"] = value
                    self.assertEqual(title_run.compare(now, before), ([], []))
                    compared = title_run.compare_runs(now, before)["PPSA00001"]
                    self.assertIn("context", compared)
                    context = compared["context"]
                    self.assertEqual(context["status"], "unknown")
                    self.assertEqual(context["unknowns"][side], ["cpu"])
                    self.assertIsNone(context[side]["cpu"])
                    self.assertIn(f"unknown {side}: cpu", title_run.render_markdown(now, before))

    def test_per_title_budget_overrides_global_and_observed_seconds(self):
        before, now = self.recorded("blank"), self.recorded()
        before["seconds"], now["seconds"] = 30, 120
        for item in (before, now):
            item["titles"]["PPSA00001"]["seconds"] = 90
            item["titles"]["PPSA00001"]["runs"][0]["seconds"] = 0.1
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        self.assertIn("context", compared)
        context = compared["context"]
        self.assertEqual(context["status"], "matched")
        self.assertEqual(context["now"]["requestedSeconds"], 90)
        del before["titles"]["PPSA00001"]["seconds"]
        self.assertEqual(title_run.compare(now, before), ([], []))
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        self.assertIn("context", compared)
        context = compared["context"]
        self.assertIsNone(context["before"]["requestedSeconds"])
        self.assertEqual(context["unknowns"]["before"], ["requestedSeconds"])

    def test_legacy_metadata_is_unknown_without_erasing_known_differences(self):
        before, now = self.recorded("blank", 10), self.recorded()
        del before["machine"]
        del before["driver_cache"]
        del before["titles"]["PPSA00001"]["seconds"]
        del before["titles"]["PPSA00001"]["missing_content"]
        del before["titles"]["PPSA00001"]["runs"][0]["cache"]
        now["titles"]["PPSA00001"]["version"] = "2"
        self.assertEqual(title_run.compare(now, before), ([], []))
        compared = title_run.compare_runs(now, before)["PPSA00001"]
        context = compared["context"]
        self.assertEqual(context["status"], "differing")
        self.assertEqual(context["differences"], ["contentVersion"])
        self.assertEqual(set(context["unknowns"]["before"]),
                         {"os", "cpu", "gpu", "driver", "requestedSeconds", "missingContent", "runCaches", "driverCache"})
        self.assertEqual(context["before"]["runCaches"], [None, "warm"])
        self.assertEqual(compared["fps"], {"before": 10, "now": 60})
        self.assertIn("not recorded", title_run.render_markdown(now, before))


class CompareTests(unittest.TestCase):
    def summary(self, **titles):
        return {"titles": {title_id: {"name": f"Game {title_id}", "runs": runs} for title_id, runs in titles.items()}}

    def test_fps_is_compared_on_the_last_run(self):
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0}, {"outcome": "rendering", "fps": 30.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 25.0}, {"outcome": "rendering", "fps": 45.5}])
        compared = feature("compare_runs")(summary, previous)
        self.assertEqual(compared["PPSA00001"]["fps"], {"before": 30.0, "now": 45.5})
        self.assertEqual(compared["PPSA00001"]["name"], "Game PPSA00001")

    def test_a_run_that_did_not_start_has_no_fps(self):
        previous = self.summary(PPSA00001=[{"outcome": "relink-failed", "fps": 0.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 12.0}])
        self.assertEqual(feature("compare_runs")(summary, previous)["PPSA00001"]["fps"], {"before": None, "now": 12.0})

    def test_average_fps_comes_from_the_report(self):
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0, "report": {"averageFps": 58.0}}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 25.0, "report": {"averageFps": 61.5}}])
        self.assertEqual(feature("compare_runs")(summary, previous)["PPSA00001"]["averageFps"], {"before": 58.0, "now": 61.5})

    def test_average_fps_without_a_report_is_not_recorded(self):
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 25.0, "report": None}])
        self.assertEqual(feature("compare_runs")(summary, previous)["PPSA00001"]["averageFps"], {"before": None, "now": None})

    def test_shader_counts_are_paired(self):
        report = {"shaders": {"compiled": 12, "failed": 1, "cacheHits": 40}}
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0, "report": report}])
        changed = {"shaders": {"compiled": 3, "failed": 0, "cacheHits": 50}}
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 25.0, "report": changed}])
        self.assertEqual(feature("compare_runs")(summary, previous)["PPSA00001"]["shaders"],
                         {"compiled": {"before": 12, "now": 3}, "failed": {"before": 1, "now": 0}, "cacheHits": {"before": 40, "now": 50}})

    def test_shader_counts_missing_on_one_side_are_not_recorded(self):
        report = {"shaders": {"compiled": 12, "failed": 1, "cacheHits": None}}
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 25.0, "report": report}])
        shaders = feature("compare_runs")(summary, previous)["PPSA00001"]["shaders"]
        self.assertEqual(shaders["compiled"], {"before": None, "now": 12})
        self.assertEqual(shaders["cacheHits"], {"before": None, "now": None})

    def test_missing_functions_are_diffed_by_library_and_name(self):
        before = {"missing": [{"library": "libSceNet", "name": "a", "calls": 3}, {"library": None, "name": "b", "calls": 1},
                              {"library": "libSceNet", "name": "c", "calls": 2}]}
        now = {"missing": [{"library": "libSceNet", "name": "c", "calls": 5}, {"library": "libSceAudioOut", "name": "d", "calls": 1}]}
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0, "report": before}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0, "report": now}])
        diff = feature("compare_runs")(summary, previous)["PPSA00001"]["missingFunctions"]
        self.assertEqual(diff["onlyBefore"], [{"library": "libSceNet", "name": "a", "calls": 3}, {"library": None, "name": "b", "calls": 1}])
        self.assertEqual(diff["onlyNow"], [{"library": "libSceAudioOut", "name": "d", "calls": 1}])
        self.assertEqual(diff["both"], [{"library": "libSceNet", "name": "c", "before": 2, "now": 5}])

    def test_missing_functions_on_one_side_are_not_recorded(self):
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0, "report": {"missing": []}}])
        compared = feature("compare_runs")(summary, previous)["PPSA00001"]
        self.assertIsNone(compared["missingFunctions"])
        self.assertEqual(compared["missingFunctionsTruncated"], {"before": None, "now": None})

    def test_named_missing_function_without_a_library_still_compares(self):
        before = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0,
                                         "report": {"missing": [{"name": "sceExample", "calls": 2}]}}])
        now = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0,
                                       "report": {"missing": []}}])
        diff = feature("compare_runs")(now, before)["PPSA00001"]["missingFunctions"]
        self.assertEqual(diff["onlyBefore"], [{"library": None, "name": "sceExample", "calls": 2}])

    def test_unsupported_instructions_are_diffed_by_encoding_opcode_and_modifiers(self):
        before = {"unsupported": [{"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": ["clamp"], "count": 2},
                                  {"encoding": None, "opcode": None, "opcodeValue": 9, "modifiers": None, "count": 1}]}
        now = {"unsupported": [{"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": ["clamp"], "count": 7},
                               {"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": None, "count": 1}]}
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0, "report": before}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0, "report": now}])
        diff = feature("compare_runs")(summary, previous)["PPSA00001"]["unsupportedInstructions"]
        self.assertEqual(diff["onlyBefore"], [{"encoding": None, "opcode": None, "opcodeValue": 9, "modifiers": None, "count": 1}])
        self.assertEqual(diff["onlyNow"], [{"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": None, "count": 1}])
        self.assertEqual(diff["both"], [{"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": ["clamp"], "before": 2, "now": 7}])

    def test_table_shows_both_sides_and_not_recorded(self):
        before = {"report": {"averageFps": 58.0, "shaders": {"compiled": 12, "failed": 1, "cacheHits": None},
                             "missing": [{"library": "libSceNet", "name": "a", "calls": 3}], "unsupported": []}, "fps": 20.0}
        now = {"report": {"averageFps": None, "shaders": {"compiled": 3, "failed": 0, "cacheHits": 50},
                          "missing": [{"library": "libSceNet", "name": "b", "calls": 1}], "unsupported": None}, "fps": 25.5, "outcome": "rendering"}
        compared = feature("compare_runs")(self.summary(PPSA00001=[now]), self.summary(PPSA00001=[before]))
        lines = feature("render_compare")(compared)
        self.assertEqual(lines[0], "| Title | ID | Measure | Before | Now |")
        self.assertEqual(compared["PPSA00001"]["outcomes"], {"before": None, "now": "rendering"})
        self.assertIn("| Game PPSA00001 | PPSA00001 | FPS | 20.0 | 25.5 |", lines)
        self.assertIn("| Game PPSA00001 | PPSA00001 | Average FPS (report) | 58.0 | not recorded |", lines)
        self.assertIn("| Game PPSA00001 | PPSA00001 | Shader cache hits | not recorded | 50 |", lines)
        self.assertIn("| Game PPSA00001 | PPSA00001 | Missing functions | 1 | 1 |", lines)
        self.assertIn("| Game PPSA00001 | PPSA00001 | Unsupported instructions | 0 | not recorded |", lines)
        self.assertIn("Game PPSA00001 (PPSA00001), missing functions: only before: libSceNet/a; only now: libSceNet/b; in both: 0", lines)

    def test_json_holds_the_comparison_and_null_for_not_recorded(self):
        before = {"report": {"averageFps": None, "shaders": None, "missing": [{"library": None, "name": "a", "calls": 2}], "unsupported": None,
                             "truncated": {"functions": 0, "unsupported": 0}}, "fps": 20.0, "outcome": "rendering"}
        now = {"report": {"averageFps": 60.0, "shaders": {"compiled": 1, "failed": 0, "cacheHits": None}, "missing": [], "unsupported": [],
                          "truncated": {"functions": 0, "unsupported": 0}}, "fps": 21.0, "outcome": "rendering"}
        document = json.loads(feature("compare_json")(self.summary(PPSA00001=[now]), self.summary(PPSA00001=[before])))
        self.assertEqual(document["format"], "title-run-compare")
        title = document["titles"]["PPSA00001"]
        self.assertEqual(title["fps"], {"before": 20.0, "now": 21.0})
        self.assertEqual(title["averageFps"], {"before": None, "now": 60.0})
        self.assertEqual(title["shaders"]["compiled"], {"before": None, "now": 1})
        self.assertEqual(title["shaders"]["cacheHits"], {"before": None, "now": None})
        self.assertEqual(title["missingFunctions"], {"onlyBefore": [{"library": None, "name": "a", "calls": 2}], "onlyNow": [], "both": []})
        self.assertIsNone(title["unsupportedInstructions"])
        self.assertEqual(title["missingFunctionsCount"], {"before": 1, "now": 0})

    def test_native_report_incompleteness_is_preserved_per_side_without_changing_metrics(self):
        before = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0,
                                         "report": {"incomplete": False}}])
        now = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0,
                                       "report": {"incomplete": True}}])
        document = json.loads(feature("compare_json")(now, before))
        title = document["titles"]["PPSA00001"]
        self.assertEqual(title["reportIncomplete"], {"before": False, "now": True})
        self.assertEqual(title["fps"], {"before": 20.0, "now": 20.0})
        lines = feature("render_compare")(feature("compare_runs")(now, before))
        self.assertIn("| Game PPSA00001 | PPSA00001 | Native report incomplete | no | yes |", lines)
        self.assertIn("Game PPSA00001 (PPSA00001), native report incomplete on candidate; compared metrics may be partial.", lines)

    def test_missing_and_nonboolean_native_incompleteness_remain_unknown(self):
        before = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0, "report": {}}])
        now = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 20.0,
                                       "report": {"incomplete": "false"}}])
        title = json.loads(feature("compare_json")(now, before))["titles"]["PPSA00001"]
        self.assertEqual(title["reportIncomplete"], {"before": None, "now": None})
        lines = feature("render_compare")(feature("compare_runs")(now, before))
        self.assertIn("| Game PPSA00001 | PPSA00001 | Native report incomplete | not recorded | not recorded |", lines)
        self.assertFalse(any("native report incomplete on" in line for line in lines))

    def test_longest_frame_is_compared_in_json_and_markdown(self):
        before = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 60.0,
                                         "report": {"frameMs": {"p50": 8.0}, "longestFrameMs": 61.0}}])
        now = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 60.0,
                                       "report": {"frameMs": {"p50": 8.0}, "longestFrameMs": 320.0}}])
        title = json.loads(feature("compare_json")(now, before))["titles"]["PPSA00001"]
        self.assertEqual(title["longestFrameMs"], {"before": 61.0, "now": 320.0})
        lines = feature("render_compare")(feature("compare_runs")(now, before))
        self.assertIn("| Game PPSA00001 | PPSA00001 | Longest frame (ms) | 61.0 | 320.0 |", lines)

    def test_missing_longest_frame_stays_unavailable(self):
        before = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 60.0, "report": {"frameMs": {"p50": 8.0}}}])
        now = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 60.0,
                                       "report": {"longestFrameMs": 320.0}}])
        title = json.loads(feature("compare_json")(now, before))["titles"]["PPSA00001"]
        self.assertEqual(title["longestFrameMs"], {"before": None, "now": 320.0})
        lines = feature("render_compare")(feature("compare_runs")(now, before))
        self.assertIn("| Game PPSA00001 | PPSA00001 | Longest frame (ms) | not recorded | 320.0 |", lines)

    def test_summaries_from_before_the_report_are_not_recorded_everywhere(self):
        old = {"outcome": "rendering", "fps": 20.0}
        document = json.loads(feature("compare_json")(self.summary(PPSA00001=[old]), self.summary(PPSA00001=[old])))
        title = document["titles"]["PPSA00001"]
        self.assertEqual(title["averageFps"], {"before": None, "now": None})
        self.assertEqual(title["missingFunctionsCount"], {"before": None, "now": None})
        self.assertIsNone(title["missingFunctions"])
        self.assertIsNone(title["unsupportedInstructions"])
        lines = feature("render_compare")(feature("compare_runs")(self.summary(PPSA00001=[old]), self.summary(PPSA00001=[old])))
        self.assertIn("| Game PPSA00001 | PPSA00001 | Shaders compiled | not recorded | not recorded |", lines)

    def test_a_run_that_never_started_records_nothing(self):
        failed = {"outcome": "relink-failed", "fps": 0.0, "report": None}
        compared = feature("compare_runs")(self.summary(PPSA00001=[failed]), self.summary(PPSA00001=[{"outcome": "rendering", "fps": 9.0, "report": None}]))
        self.assertEqual(compared["PPSA00001"]["fps"], {"before": 9.0, "now": None})
        self.assertEqual(compared["PPSA00001"]["shaders"]["compiled"], {"before": None, "now": None})

    def test_json_needs_a_comparison(self):
        result = subprocess.run([sys.executable, str(title_run.ROOT / "tools/title_run.py"), "--games", str(title_run.ROOT), "--json"],
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0, "--json without --compare must exit with an error")
        self.assertIn("--json needs --compare", result.stderr, "--json without --compare must say it needs --compare")

    def test_table_has_no_rows_without_common_titles(self):
        self.assertEqual(feature("compare_runs")(self.summary(PPSA00002=[{"outcome": "rendering", "fps": 1.0}]), self.summary()), {})

    def test_only_titles_in_both_runs_are_compared(self):
        previous = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 1.0}], PPSA00002=[{"outcome": "rendering", "fps": 1.0}])
        summary = self.summary(PPSA00001=[{"outcome": "rendering", "fps": 2.0}], PPSA00003=[{"outcome": "rendering", "fps": 2.0}])
        self.assertEqual(list(feature("compare_runs")(summary, previous)), ["PPSA00001"])


class SavedSmokeComparisonTests(unittest.TestCase):
    def compare(self, baseline, candidate, *arguments):
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / name for name in ("baseline summary.json", "candidate summary.json")]
            for path, document in zip(paths, (baseline, candidate)):
                path.write_text(json.dumps(document), encoding="utf-8-sig")
            before = [path.read_bytes() for path in paths]
            result = subprocess.run([sys.executable, str(title_run.ROOT / "tools/title_run.py"), "compare",
                                     *paths, *arguments], cwd=directory, capture_output=True, encoding="utf-8")
            self.assertEqual(sorted(Path(directory).iterdir()), paths)
            self.assertEqual([path.read_bytes() for path in paths], before)
            return result

    def test_all_outcomes_are_counted_and_only_rendering_fps_is_sampled(self):
        baseline = {"titles": {"PPSA00001": {"name": "Game", "version": "01.000.000", "runs": [
            {"cache": "cold", "outcome": "rendering", "fps": 8.0},
            {"cache": "warm", "outcome": "rendering", "fps": 10.0},
            {"cache": "warm", "outcome": "stalled", "fps": 0.0},
            {"cache": "warm", "outcome": "rendering", "fps": 30.0},
            {"cache": "warm", "outcome": "rendering"},
        ]}}}
        candidate = {"titles": {"PPSA00001": {"name": "Game", "runs": [
            {"cache": "cold", "outcome": "relink-failed", "fps": 0.0},
            {"outcome": "rendering", "fps": 21.0},
        ]}}}
        result = self.compare(baseline, candidate, "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        title = json.loads(result.stdout)["titles"]["PPSA00001"]
        warm = title["baseline"]["groups"]["warm"]
        self.assertEqual(warm["outcomes"], ["rendering", "stalled", "rendering", "rendering"])
        self.assertEqual(warm["fps"], {"count": 2, "min": 10.0, "median": 20.0, "max": 30.0})
        self.assertEqual(title["baseline"]["groups"]["cold"]["fps"]["median"], 8.0)
        self.assertEqual(title["candidate"]["groups"]["cold"]["fps"],
                         {"count": 0, "min": None, "median": None, "max": None})
        self.assertEqual(title["candidate"]["groups"]["unknown"]["fps"]["median"], 21.0)

    def test_markdown_displays_titles_missing_from_one_side(self):
        baseline = {"titles": {"PPSA00001": {"name": "Old | Title", "version": "01.000.000", "runs": [
            {"cache": "cold", "outcome": "rendering", "fps": 7.5},
        ]}}}
        candidate = {"titles": {"PPSA00002": {"name": "Nouveau cinéma", "runs": [
            {"cache": "warm", "outcome": "crashed", "fps": 0.0},
        ]}}}
        result = self.compare(baseline, candidate)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Old \\| Title | PPSA00001 | Baseline | 01.000.000 | cold", result.stdout)
        self.assertIn("Old \\| Title | PPSA00001 | Candidate | - | - | not recorded", result.stdout)
        self.assertIn("Nouveau cinéma | PPSA00002 | Baseline | - | - | not recorded", result.stdout)
        self.assertIn("Nouveau cinéma | PPSA00002 | Candidate | - | warm | crashed 1 | 0/1", result.stdout)

    def test_performance_capture_is_rejected_as_a_smoke_summary(self):
        result = self.compare({"titles": {}}, {"format": "anyps5-performance-capture/1", "titles": {}}, "--json")
        self.assertEqual(result.returncode, 2)
        self.assertIn("candidate summary.json", result.stderr)
        self.assertIn("expected a smoke-run summary", result.stderr)
        self.assertEqual(result.stdout, "")


class DiagnosticComparisonTests(unittest.TestCase):
    def run_summary(self, functions=(), instructions=(), functions_omitted=0, instructions_omitted=0):
        report = {"missing": list(functions), "unsupported": list(instructions),
                  "truncated": {"functions": functions_omitted, "unsupported": instructions_omitted}}
        return {"titles": {"PPSA00001": {"name": "Example", "runs": [
            {"outcome": "rendering", "fps": 60.0, "report": report}]}}}

    def missing(self, name, calls, library="libSceExample"):
        return {"library": library, "name": name, "calls": calls}

    def instruction(self, count):
        return {"encoding": "VOP3", "opcode": "V_EXAMPLE", "opcodeValue": 4, "modifiers": None, "count": count}

    def render(self, before, now):
        return "\n".join(title_run.render_compare(title_run.compare_runs(now, before)))

    def test_changed_calls_are_visible_with_the_same_function_identity(self):
        before = self.run_summary([self.missing("shared", 3)])
        small = self.run_summary([self.missing("shared", 5)])
        large = self.run_summary([self.missing("shared", 3000)])
        first, second = self.render(before, small), self.render(before, large)
        self.assertNotEqual(first, second)
        self.assertIn("libSceExample/shared: 3 -> 5", first)
        self.assertIn("libSceExample/shared: 3 -> 3000", second)

    def test_aggregated_calls_and_each_presence_category_are_preserved(self):
        before = self.run_summary([self.missing("shared", 2), self.missing("shared", 5), self.missing("old", 11)])
        now = self.run_summary([self.missing("shared", 3), self.missing("shared", 6), self.missing("new", 13)])
        text = self.render(before, now)
        self.assertIn("missing functions calls:", text)
        self.assertIn("only before: libSceExample/old: 11", text)
        self.assertIn("only now: libSceExample/new: 13", text)
        self.assertIn("in both: libSceExample/shared: 7 -> 9", text)

    def test_instruction_occurrence_counts_are_preserved(self):
        before = self.run_summary(instructions=[self.instruction(2), self.instruction(5)])
        now = self.run_summary(instructions=[self.instruction(1000)])
        text = self.render(before, now)
        self.assertIn("unsupported instructions occurrences:", text)
        self.assertIn("V_EXAMPLE (VOP3, opcode value 4): 7 -> 1000", text)

    def test_instruction_comparison_keeps_modifiers_visible(self):
        before = self.run_summary(instructions=[dict(self.instruction(2), modifiers=["clamp"])])
        now = self.run_summary(instructions=[dict(self.instruction(2), modifiers=[])])
        text = self.render(before, now)
        self.assertIn('only before: V_EXAMPLE (VOP3, opcode value 4, modifiers ["clamp"]): 2', text)
        self.assertIn("only now: V_EXAMPLE (VOP3, opcode value 4, modifiers []): 2", text)

    def test_partial_function_lists_show_retained_and_omitted_counts(self):
        before = self.run_summary([self.missing("old", 1)], functions_omitted=3)
        now = self.run_summary([self.missing("new", 1)], functions_omitted=7)
        text = self.render(before, now)
        self.assertIn("| Example | PPSA00001 | Missing functions (retained) | 1 | 1 |", text)
        self.assertIn("| Example | PPSA00001 | Missing functions omitted | 3 | 7 |", text)
        self.assertIn("missing functions: lists are partial", text)
        self.assertIn("not proof of absence from the other run", text)

    def test_one_sided_instruction_truncation_preserves_unknown(self):
        before = self.run_summary(instructions=[self.instruction(1)])
        before["titles"]["PPSA00001"]["runs"][0]["report"].pop("truncated")
        now = self.run_summary(instructions=[self.instruction(1)], instructions_omitted=2)
        text = self.render(before, now)
        self.assertIn("| Example | PPSA00001 | Unsupported instructions omitted | not recorded | 2 |", text)
        self.assertIn("unsupported instructions: lists are partial", text)

    def test_complete_and_legacy_empty_lists_keep_the_existing_output(self):
        complete = self.run_summary()
        legacy = copy.deepcopy(complete)
        legacy["titles"]["PPSA00001"]["runs"][0]["report"].pop("truncated")
        for summary in (complete, legacy):
            text = self.render(summary, summary)
            self.assertIn("| Example | PPSA00001 | Missing functions | 0 | 0 |", text)
            self.assertNotIn("omitted", text)
            self.assertNotIn("partial", text)
            self.assertNotIn("missing functions calls:", text)

    def test_rendering_does_not_change_the_json_comparison(self):
        before = self.run_summary([self.missing("shared", 3)], functions_omitted=2)
        now = self.run_summary([self.missing("shared", 5)])
        compared = title_run.compare_runs(now, before)
        saved = copy.deepcopy(compared)
        title_run.render_compare(compared)
        self.assertEqual(compared, saved)
        document = json.loads(title_run.compare_json(now, before))
        self.assertEqual(document["titles"], saved)
        self.assertEqual(saved["PPSA00001"]["missingFunctions"]["both"][0]["before"], 3)
        self.assertEqual(saved["PPSA00001"]["missingFunctionsTruncated"], {"before": 2, "now": 0})


class RunReportTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def report(self, **changes):
        document = {"format": "anyps5-report", "version": 1,
                    "coverage": {"milestones": True, "missing": True, "shaders": True, "unsupported": True, "imageFormats": True, "descriptors": True},
                    "truncated": {"functions": 0, "unsupported": 0, "imageFormats": 0, "descriptors": 0},
                    "run": {"averageFps": 59.9, "fpsWindowSeconds": 12.5, "framesPresented": 750},
                    "missing": {"functions": [{"library": "libSceNet", "name": "sceNetFoo", "calls": 3}]},
                    "shaders": {"compiled": 12, "failed": 1, "cacheHits": 40,
                                "unsupported": [{"encoding": "VOP3", "opcode": "V_FOO", "opcodeValue": 4, "modifiers": ["clamp"], "count": 2}]}}
        document.update(changes)
        return document

    def read(self, document):
        path = self.root / "anyps5-report.json"
        if isinstance(document, str):
            path.write_text(document, encoding="utf-8")
        else:
            path.write_text(json.dumps(document), encoding="utf-8")
        return feature("read_report")(path)

    def test_full_report(self):
        report = self.read(self.report())
        self.assertEqual(report["averageFps"], 59.9)
        self.assertEqual(report["shaders"], {"compiled": 12, "failed": 1, "cacheHits": 40})
        self.assertEqual(report["missing"], [{"library": "libSceNet", "name": "sceNetFoo", "calls": 3}])
        self.assertEqual(report["unsupported"][0]["opcode"], "V_FOO")
        self.assertEqual(report["truncated"], {"functions": 0, "unsupported": 0})

    def test_unidentifiable_covered_function_list_is_unavailable_without_losing_other_metrics(self):
        document = self.report(missing={"functions": [
            {"library": "libSceNet", "name": "sceNetFoo", "calls": 3}, {"calls": 2}]})
        report = self.read(document)
        self.assertIsNone(report["missing"])
        self.assertEqual(report["averageFps"], 59.9)
        self.assertEqual(report["shaders"]["compiled"], 12)

    def test_cache_hits_are_optional(self):
        document = self.report()
        del document["shaders"]["cacheHits"]
        self.assertEqual(self.read(document)["shaders"], {"compiled": 12, "failed": 1, "cacheHits": None})

    def test_coverage_off_is_not_recorded(self):
        document = self.report(coverage={"milestones": True, "missing": False, "shaders": False, "unsupported": False, "imageFormats": True, "descriptors": True})
        report = self.read(document)
        self.assertIsNone(report["shaders"])
        self.assertIsNone(report["missing"])
        self.assertIsNone(report["unsupported"])

    def test_non_boolean_coverage_flags_are_not_collected(self):
        for flag in ("missing", "shaders", "unsupported"):
            for value in ("false", "true", 0, 1, None, []):
                with self.subTest(flag=flag, value=value):
                    coverage = {"milestones": True, "missing": True, "shaders": True, "unsupported": True, "imageFormats": True, "descriptors": True}
                    coverage[flag] = value
                    report = self.read(self.report(coverage=coverage))
                    self.assertIsNone(report[flag], f"coverage.{flag}={value!r} should not be collected")

    def test_null_fps_is_kept_as_null(self):
        document = self.report()
        document["run"]["averageFps"] = None
        self.assertIsNone(self.read(document)["averageFps"])

    def test_frame_percentiles_reach_both_comparison_outputs(self):
        def summary(run):
            report = self.read(self.report(run=run))
            return {"titles": {"PPSA00001": {"name": "Game", "runs": [{"outcome": "rendering", "report": report}]}}}

        before = summary({"frameMs": {"p50": 12.0, "p90": 16.5, "p99": 41.7}})
        now = summary({"frameMs": {"p50": 11.0, "p90": 16.0, "p99": 29.5}})
        lines = title_run.render_compare(title_run.compare_runs(now, before))
        expected = {"p50": {"before": 12.0, "now": 11.0}, "p90": {"before": 16.5, "now": 16.0},
                    "p99": {"before": 41.7, "now": 29.5}}
        self.assertEqual(json.loads(title_run.compare_json(now, before))["titles"]["PPSA00001"]["frameMs"], expected)
        for percentile, values in expected.items():
            self.assertIn(f"| Game | PPSA00001 | Frame time {percentile} (ms) | {values['before']} | {values['now']} |",
                          lines)
        for run in ({}, {"frameMs": None}):
            with self.subTest(run=run):
                unrecorded = summary(run)
                missing = json.loads(title_run.compare_json(now, unrecorded))["titles"]["PPSA00001"]["frameMs"]
                self.assertEqual(missing["p99"], {"before": None, "now": 29.5})
                self.assertIn("| Game | PPSA00001 | Frame time p99 (ms) | not recorded | 29.5 |",
                              title_run.render_compare(title_run.compare_runs(now, unrecorded)))

    def test_unreadable_reports_are_not_recorded(self):
        self.assertIsNone(feature("read_report")(self.root / "missing.json"))
        self.assertIsNone(self.read("{not json"))
        self.assertIsNone(self.read([1, 2]))
        self.assertIsNone(self.read(self.report(format="other")))

    def test_take_report_moves_the_file_into_the_run(self):
        work, run_dir = self.root / "work", self.root / "run1"
        work.mkdir()
        run_dir.mkdir()
        self.assertIsNone(feature("take_report")(work, run_dir))
        (work / "anyps5-report.json").write_text(json.dumps(self.report()), encoding="utf-8")
        self.assertEqual(feature("take_report")(work, run_dir)["averageFps"], 59.9)
        self.assertFalse((work / "anyps5-report.json").exists())
        self.assertTrue((run_dir / "anyps5-report.json").is_file())

    def test_wrong_shapes_are_not_recorded(self):
        report = self.read(self.report(missing={"functions": "many"}, shaders=[1]))
        self.assertIsNone(report["missing"])
        self.assertEqual(report["shaders"], {"compiled": None, "failed": None, "cacheHits": None})
        self.assertIsNone(report["unsupported"])

    def test_unidentifiable_function_entry_makes_the_covered_list_unavailable(self):
        report = self.read(self.report(missing={"functions": [1, {"name": "f", "calls": None}]}))
        self.assertIsNone(report["missing"])

    def test_named_function_without_a_library_is_kept(self):
        report = self.read(self.report(missing={"functions": [{"name": "f", "calls": None}]}))
        self.assertEqual(report["missing"], [{"name": "f", "calls": None}])


class InsideTests(unittest.TestCase):
    def test_inside_rejects_absolute_and_traversing_paths(self):
        import title_run
        self.assertTrue(title_run.inside("a/b"))
        for path in ("/abs/x", "a/../b", "a\\b", "C:x", ""):
            self.assertFalse(title_run.inside(path), path)

    def test_inside_requires_a_listed_root_when_given(self):
        import title_run
        self.assertTrue(title_run.inside("a/b", roots=("a",)))
        self.assertFalse(title_run.inside("a", roots=("a",)))
        self.assertFalse(title_run.inside("b/c", roots=("a",)))


class SectionTests(unittest.TestCase):
    def test_section_returns_dict_or_empty(self):
        import title_run
        self.assertEqual(title_run.section({"x": {"k": 1}}, "x"), {"k": 1})
        self.assertEqual(title_run.section({"x": 5}, "x"), {})
        self.assertEqual(title_run.section({}, "x"), {})


class CheckPadTests(unittest.TestCase):
    def test_check_pad_rejects_missing_events_and_unknown_fields(self):
        import title_run
        with self.assertRaises(ValueError):
            title_run.check_pad({"repeat": 1})
        with self.assertRaises(ValueError):
            title_run.check_pad({"events": [], "not_a_field": 1})
class RunHelperTests(unittest.TestCase):
    def test_fps_of_hides_frame_rate_from_a_failed_relink(self):
        self.assertIsNone(title_run.fps_of({"outcome": "relink-failed", "fps": 60}))
        self.assertEqual(title_run.fps_of({"outcome": "ok", "fps": 60}), 60)

    def test_last_run_returns_the_most_recent_run(self):
        self.assertEqual(title_run.last_run({"runs": [{"n": 1}, {"n": 2}]}), {"n": 2})

    def test_report_fields_read_missing_and_truncated_values_as_none(self):
        run = {"report": {"shaders": {"x": 2}, "missing": ["f"], "truncated": {"functions": 3, "unsupported": 4},
                          "unsupported": ["op"]}}
        self.assertEqual(title_run.shader_count(run, "x"), 2)
        self.assertEqual(title_run.missing_functions(run), ["f"])
        self.assertEqual(title_run.truncated_functions(run), 3)
        self.assertEqual(title_run.truncated_unsupported(run), 4)
        self.assertEqual(title_run.unsupported_instructions(run), ["op"])
        self.assertIsNone(title_run.report_field({}, "missing"))

    def test_distinct_counts_unique_key_combinations(self):
        entries = [{"a": 1, "b": 2}, {"a": 1, "b": 3}, {"a": 2}]
        self.assertEqual(title_run.distinct(entries, ["a"]), 2)
        self.assertEqual(title_run.distinct(entries, ["a", "b"]), 3)
        self.assertIsNone(title_run.distinct(None, ["a"]))

    def test_display_formats_values_for_the_report(self):
        self.assertEqual(title_run.display(None), "not recorded")
        self.assertEqual(title_run.display(12.34), "12.3")
        self.assertEqual(title_run.display(7), "7")

    def test_last_line_skips_trailing_blank_lines(self):
        self.assertEqual(title_run.last_line("a\n\n  b  \n\n"), "b")
        self.assertEqual(title_run.last_line(""), "")
class ReportFileTests(unittest.TestCase):
    def write(self, directory, name, text):
        path = Path(directory) / name
        path.write_text(text, encoding="utf-8")
        return path

    def test_read_report_returns_the_run_average_from_a_well_formed_report(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write(directory, "report.json",
                              json.dumps({"format": "anyps5-report", "run": {"averageFps": 60}}))
            self.assertEqual(title_run.read_report(path)["averageFps"], 60)

    def test_read_report_preserves_only_a_boolean_incomplete_flag(self):
        with tempfile.TemporaryDirectory() as directory:
            for value, expected in ((True, True), (False, False), (None, None), ("false", None), (1, None)):
                with self.subTest(value=value):
                    path = self.write(directory, "report.json",
                                      json.dumps({"format": "anyps5-report", "run": {"incomplete": value}}))
                    self.assertIs(title_run.read_report(path)["incomplete"], expected)

    def test_read_report_preserves_the_longest_frame_measurement(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write(directory, "report.json", json.dumps({
                "format": "anyps5-report", "run": {"longestFrameMs": 61.0}}))
            self.assertEqual(title_run.read_report(path)["longestFrameMs"], 61.0)
            path = self.write(directory, "report.json", json.dumps({
                "format": "anyps5-report", "run": {"longestFrameMs": None}}))
            self.assertIsNone(title_run.read_report(path)["longestFrameMs"])

    def test_read_report_returns_none_for_other_or_unreadable_files(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertIsNone(title_run.read_report(Path(directory) / "missing.json"))
            self.assertIsNone(title_run.read_report(self.write(directory, "a.json", '{"format": "other"}')))
            self.assertIsNone(title_run.read_report(self.write(directory, "b.json", "{not json")))
            self.assertIsNone(title_run.read_report(self.write(directory, "c.json", "[1]")))

    def test_take_report_moves_the_report_and_reads_it(self):
        with tempfile.TemporaryDirectory() as directory:
            work, run_dir = Path(directory) / "work", Path(directory) / "run"
            work.mkdir()
            run_dir.mkdir()
            self.assertIsNone(title_run.take_report(work, run_dir))
            (work / title_run.REPORT_FILE).write_text(
                json.dumps({"format": "anyps5-report", "run": {"averageFps": 30}}), encoding="utf-8")
            report = title_run.take_report(work, run_dir)
            self.assertEqual(report["averageFps"], 30)
            self.assertFalse((work / title_run.REPORT_FILE).exists())
            self.assertTrue((run_dir / title_run.REPORT_FILE).is_file())
class ModuleFileTests(unittest.TestCase):
    def test_is_module_recognises_the_elf_magic_only(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / 'm.prx'
            module.write_bytes(b'\x7fELF' + b'0' * 20)
            text = root / 't.txt'
            text.write_text('hello', encoding='utf-8')
            self.assertTrue(title_run.is_module(module))
            self.assertFalse(title_run.is_module(text))

class PadTextTests(unittest.TestCase):
    def test_repeat_and_gap_default_when_the_pad_omits_them(self):
        with patch.object(title_run.pad_timeline, "compile_timeline", return_value="timeline") as compile_timeline:
            self.assertEqual(title_run.pad_text({"events": [1, 2]}, "seq"), "timeline")
        compile_timeline.assert_called_once_with({"version": 1, "events": [1, 2]}, "seq", 1, 200)

    def test_repeat_and_gap_are_forwarded_from_the_pad(self):
        with patch.object(title_run.pad_timeline, "compile_timeline", return_value="t") as compile_timeline:
            title_run.pad_text({"events": [], "repeat": 3, "gap_ms": 50, "ignored": True}, "seq")
        compile_timeline.assert_called_once_with({"version": 1, "events": []}, "seq", 3, 50)


class CheckFilesTests(unittest.TestCase):
    def test_valid_text_and_content_entries_pass(self):
        title_run.check_files({"app0/a.txt": {"text": "hello"}, "data/b.bin": {"content": "sub/b.bin"}})
        title_run.check_files({"_sd/SaveData1/slot_0.sav": {"content": "save/SaveData1/slot_0.sav"}, "_sd/SaveData1.param": {"content": "save/SaveData1.param"}})
        title_run.check_files({})

    def test_destination_must_be_a_relative_path_under_a_file_root(self):
        for destination in ("a.txt", "other/a.txt", "../app0/a.txt", "/app0/a.txt", "app0\\a.txt"):
            with self.subTest(destination=destination), self.assertRaisesRegex(ValueError, "must be a relative path under"):
                title_run.check_files({destination: {"text": "x"}})

    def test_source_must_be_a_single_text_or_content_string(self):
        for source in ("text", {}, {"text": 1}, {"other": "x"}, {"text": "x", "content": "y"}):
            with self.subTest(source=source), self.assertRaisesRegex(ValueError, "must be"):
                title_run.check_files({"app0/a.txt": source})

    def test_content_must_stay_inside_the_content_directory(self):
        for content in ("../x", "/x", "a\\b", "c:x"):
            with self.subTest(content=content), self.assertRaisesRegex(ValueError, "content must be a relative path inside --content"):
                title_run.check_files({"app0/a.txt": {"content": content}})


class CollectFramesTests(unittest.TestCase):
    def test_keeps_first_middle_and_last_frames_in_numeric_order(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory) / "work"
            work.mkdir()
            for index in (0, 1, 2, 10, 11):
                (work / f"frame_{index}.bmp").write_bytes(b"x")
            (work / "other.txt").write_text("keep")
            destination = Path(directory) / "out" / "frames"
            kept = title_run.collect_frames(work, destination)
            self.assertEqual(kept, ["frame_0.bmp", "frame_2.bmp", "frame_11.bmp"])
            self.assertEqual(sorted(path.name for path in destination.iterdir()), sorted(kept))
            self.assertEqual(sorted(path.name for path in work.iterdir()), ["other.txt"])

    def test_no_frames_still_creates_the_destination(self):
        with tempfile.TemporaryDirectory() as directory:
            destination = Path(directory) / "frames"
            self.assertEqual(title_run.collect_frames(Path(directory), destination), [])
            self.assertTrue(destination.is_dir())

    def test_only_collects_numbered_bitmap_files(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for name in ("frame_005.bmp", "frame_preview.bmp", "frame_5_preview.bmp"):
                (work / name).write_bytes(b"x")
            (work / "frame_006.bmp").mkdir()
            self.assertEqual(title_run.collect_frames(work, work / "out"), ["frame_005.bmp"])
            self.assertEqual(sorted(path.name for path in work.iterdir()),
                             ["frame_006.bmp", "frame_5_preview.bmp", "frame_preview.bmp", "out"])

    def test_single_frame_is_kept(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory) / "work"
            work.mkdir()
            (work / "frame_5.bmp").write_bytes(b"x")
            self.assertEqual(title_run.collect_frames(work, Path(directory) / "out"), ["frame_5.bmp"])


class DiffEntriesTests(unittest.TestCase):
    def test_splits_entries_into_before_only_now_only_and_both(self):
        before = [{"a": 1, "b": 2, "n": 3}, {"a": 1, "b": 2, "n": 4}, {"a": 1, "b": 3, "n": 1}]
        now = [{"a": 1, "b": 2, "n": 5}, {"a": 9, "b": 9, "n": 2}]
        diff = title_run.diff_entries(before, now, ["a", "b"], "n")
        self.assertEqual(diff["onlyBefore"], [{"a": 1, "b": 3, "n": 1}])
        self.assertEqual(diff["onlyNow"], [{"a": 9, "b": 9, "n": 2}])
        self.assertEqual(diff["both"], [{"a": 1, "b": 2, "before": 7, "now": 5}])

    def test_missing_side_gives_no_diff(self):
        self.assertIsNone(title_run.diff_entries(None, [], ["a"], "n"))
        self.assertIsNone(title_run.diff_entries([], None, ["a"], "n"))

    def test_non_integer_counts_add_nothing(self):
        diff = title_run.diff_entries([{"a": 1, "n": "x"}], [{"a": 1, "n": 2.5}], ["a"], "n")
        self.assertEqual(diff["both"], [{"a": 1, "before": 0, "now": 0}])

    def test_boolean_counts_add_nothing(self):
        diff = title_run.diff_entries([{"a": 1, "n": True}], [{"a": 1, "n": False}], ["a"], "n")
        self.assertEqual(diff["both"], [{"a": 1, "before": 0, "now": 0}])

    def test_empty_inputs_give_empty_lists(self):
        self.assertEqual(title_run.diff_entries([], [], ["a"], "n"), {"onlyBefore": [], "onlyNow": [], "both": []})


class HostIsIntelTests(unittest.TestCase):
    def check(self, system, **replaced):
        with patch.object(title_run, "os", system), patch.object(title_run, "sys", SimpleNamespace(platform=replaced.get("platform", "linux"))):
            return title_run.host_is_intel()

    def test_windows_reads_the_processor_identifier(self):
        for identifier, expected in (("Intel64 Family 6", True), ("  INTEL64", True), ("AMD64 Family 25", False), ("", False)):
            with self.subTest(identifier=identifier):
                self.assertIs(self.check(SimpleNamespace(name="nt", environ={"PROCESSOR_IDENTIFIER": identifier})), expected)
        self.assertIs(self.check(SimpleNamespace(name="nt", environ={})), False)

    def test_native_apple_silicon_does_not_need_a_hardware_query(self):
        system = SimpleNamespace(name="posix", uname=lambda: SimpleNamespace(machine="arm64"))
        with patch.object(ctypes, "CDLL") as library:
            self.assertFalse(self.check(system, platform="darwin"))
        library.assert_not_called()

    def test_x86_64_macos_checks_process_translation(self):
        system = SimpleNamespace(name="posix", uname=lambda: SimpleNamespace(machine="x86_64"))

        def query(name, value_ptr, size_ptr, new_value, new_size):
            self.assertEqual(name, b"sysctl.proc_translated")
            self.assertIsNone(new_value)
            self.assertEqual(new_size, 0)
            ctypes.cast(value_ptr, ctypes.POINTER(ctypes.c_int)).contents.value = translated
            ctypes.cast(size_ptr, ctypes.POINTER(ctypes.c_size_t)).contents.value = size
            return result

        size_of_int = ctypes.sizeof(ctypes.c_int)
        cases = ((0, 0, 0, size_of_int, True), (0, 0, 1, size_of_int, False),
                 (0, 0, 2, size_of_int, False), (0, 0, 0, 0, False),
                 (-1, errno.ENOENT, -1, size_of_int, True), (-1, errno.EIO, 0, size_of_int, False))
        for result, error, translated, size, intel in cases:
            with self.subTest(result=result, error=error, translated=translated, size=size), \
                    patch.object(ctypes, "CDLL") as library, patch.object(ctypes, "get_errno", return_value=error):
                library.return_value.sysctlbyname.side_effect = query
                self.assertIs(self.check(system, platform="darwin"), intel)
                library.assert_called_once_with(None, use_errno=True)
                library.return_value.sysctlbyname.assert_called_once()

    def test_linux_reads_proc_cpuinfo(self):
        system = SimpleNamespace(name="posix")
        for text, expected in (("vendor_id\t: GenuineIntel\n", True), ("vendor_id\t: AuthenticAMD\n", False)):
            with self.subTest(text=text), patch.object(title_run, "Path") as path:
                path.return_value.read_text.return_value = text
                self.assertIs(self.check(system), expected)
                path.assert_called_once_with("/proc/cpuinfo")

    def test_unreadable_cpuinfo_is_not_intel(self):
        with patch.object(title_run, "Path") as path:
            path.return_value.read_text.side_effect = OSError("missing")
            self.assertIs(self.check(SimpleNamespace(name="posix")), False)

class LinkedPathTests(unittest.TestCase):
    @unittest.skipIf(os.name == 'nt', 'symbolic links need extra privileges on Windows')
    def test_linked_path_is_true_only_for_a_symbolic_link(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / 'real.bin'
            target.write_bytes(b'x')
            link = root / 'link.bin'
            os.symlink(target, link)
            self.assertFalse(title_run.linked_path(target))
            self.assertTrue(title_run.linked_path(link))


class PositiveArgumentTests(unittest.TestCase):
    def test_positive_accepts_integers_from_one_up(self):
        self.assertEqual(title_run.positive('1'), 1)
        self.assertEqual(title_run.positive('12'), 12)

    def test_positive_refuses_zero_negatives_and_non_integers(self):
        import argparse
        for value in ('0', '-1', '0.5', 'nan', 'x'):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                title_run.positive(value)


class LinkFileTests(unittest.TestCase):
    def test_link_file_gives_the_target_the_source_content(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, target = root / 'a.bin', root / 'b.bin'
            source.write_bytes(b'data')
            title_run.link_file(source, target)
            self.assertEqual(target.read_bytes(), b'data')
            self.assertTrue(source.exists())


class RetryCancellationAndRunTimerTests(unittest.TestCase):
    def test_retry_while_locked_checks_pending_cancellation_before_action(self):
        calls = 0

        def fake_sleep(_seconds):
            title_run.cancellation["pending"] = True

        def action():
            nonlocal calls
            calls += 1
            err = OSError("locked")
            err.winerror = 32
            raise err

        title_run.cancellation["pending"] = False
        try:
            with patch.object(title_run.time, "sleep", side_effect=fake_sleep):
                with self.assertRaises(KeyboardInterrupt):
                    title_run.retry_while_locked(action, "cannot start test")
            self.assertEqual(calls, 1)
            self.assertFalse(title_run.cancellation["pending"])
        finally:
            title_run.cancellation["pending"] = False

    def test_run_title_starts_timer_after_running_enters(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            work = root / "work"
            work.mkdir()
            run_dir = root / "run1"
            exe = work / "PPSA00001"
            exe.write_bytes(b"")

            class FakeSession:
                def __init__(self):
                    self.checks = 0

                def alive(self):
                    self.checks += 1
                    return self.checks <= 2

                def send_new_windows_to_back(self):
                    pass

                def close(self):
                    pass

                def exit_code(self):
                    return 0

            now = {"t": 100.0}

            @contextlib.contextmanager
            def fake_running(*_args, **_kwargs):
                now["t"] += 15.0
                yield FakeSession()

            with patch.object(title_run, "running", side_effect=fake_running), \
                    patch.object(title_run.time, "monotonic", side_effect=lambda: now["t"]), \
                    patch.object(title_run.time, "sleep", side_effect=lambda d: now.__setitem__("t", now["t"] + d)):
                result = title_run.run_title(exe, work, run_dir, 10, {})

            self.assertEqual(result["outcome"], "exited")
            self.assertEqual(result["seconds"], 0.2)


class RedZoneReportingTests(unittest.TestCase):
    def test_relink_args_appends_frame_red_zone_only_on_windows_without_duplicates(self):
        self.assertEqual(title_run.relink_args({}, "windows", frame_red_zone=True), ["--windows", "--frame-red-zone"])
        self.assertEqual(title_run.relink_args({"relink": ["--frame-red-zone"]}, "windows", frame_red_zone=True),
                         ["--windows", "--frame-red-zone"])
        self.assertEqual(title_run.relink_args({"relink": ["--to-intel", "--"]}, "windows", frame_red_zone=True),
                         ["--windows", "--to-intel", "--frame-red-zone", "--"])
        self.assertEqual(title_run.relink_args({}, "linux", frame_red_zone=True), [])
        self.assertEqual(title_run.relink_args({}, "windows", frame_red_zone=False), ["--windows"])

    def test_parse_red_zone_reads_final_pass_skips_and_missing_bounds(self):
        self.assertIsNone(title_run.parse_red_zone("no red zone output\n"))
        log = (
            "Red-zone framing: skipped 9: old reason in eboot.bin\n"
            "Red-zone framing: 9 of 10 red-zone leaves left unframed\n"
            "Relinking with --module-dir extra\n"
            "Red-zone framing: extra.prx has no function bounds in .eh_frame and is not framed\n"
            "Red-zone framing: skipped 2: store with no room for a guard in libfmod.prx\n"
            "Red-zone framing: 2 of 760 red-zone leaves left unframed, 1 images without function bounds\n"
        )
        self.assertEqual(
            title_run.parse_red_zone(log),
            {
                "leaves": 760,
                "unframed": 2,
                "images_without_bounds": 1,
                "skipped": [{"count": 2, "reason": "store with no room for a guard", "image": "libfmod.prx"}],
            },
        )
        self.assertEqual(
            title_run.parse_red_zone("Red-zone framing: 0 of 612 red-zone leaves left unframed\n"),
            {"leaves": 612, "unframed": 0, "images_without_bounds": 0, "skipped": []},
        )
        multi = (
            "Red-zone framing: skipped 1: push or pop in a leaf without pushes in eboot.elf\n"
            "Red-zone framing: 2 of 100 red-zone leaves left unframed\n"
            "Executable: picker/picker.bin\n"
            "Red-zone framing: 0 of 10 red-zone leaves left unframed\n"
        )
        self.assertEqual(
            title_run.parse_red_zone(multi),
            {
                "leaves": 100,
                "unframed": 2,
                "images_without_bounds": 0,
                "skipped": [{"count": 1, "reason": "push or pop in a leaf without pushes", "image": "eboot.elf"}],
                "extra_executables": {
                    "picker/picker.bin": {"leaves": 10, "unframed": 0, "images_without_bounds": 0, "skipped": []},
                },
            },
        )

    def test_render_markdown_and_compare_include_red_zone_coverage(self):
        def make_summary(rz_a, rz_b):
            return {
                "build": {"commit": "abc1234", "dirty": False, "note": ""},
                "machine": {"os": "Windows", "gpu": "RTX", "driver": "1.0", "cpu": "i7"},
                "runs": 1,
                "seconds": 30,
                "titles": {
                    "PPSA00001": {
                        "name": "Clean",
                        "version": "1.0",
                        "red_zone": rz_a,
                        "runs": [{"outcome": "rendering", "cache": "cold", "fps": 60.0, "first_error": "", "report": None}],
                    },
                    "PPSA00002": {
                        "name": "Gap",
                        "version": "1.0",
                        "red_zone": rz_b,
                        "runs": [{"outcome": "rendering", "cache": "cold", "fps": 60.0, "first_error": "", "report": None}],
                    },
                },
            }

        before = make_summary(
            {"leaves": 100, "unframed": 0, "images_without_bounds": 0, "skipped": []},
            {"leaves": 760, "unframed": 6, "images_without_bounds": 1, "skipped": [{"count": 6, "reason": "store with no room for a guard", "image": "eboot.bin"}]},
        )
        now = make_summary(
            {"leaves": 100, "unframed": 0, "images_without_bounds": 0, "skipped": []},
            {"leaves": 760, "unframed": 0, "images_without_bounds": 0, "skipped": []},
        )
        md_before = title_run.render_markdown(before)
        self.assertIn("Red-zone framing: 1/2 titles without coverage gaps (860 leaves).", md_before)
        self.assertIn("- Gap (PPSA00002): 6/760 unframed, 1 images without bounds (store with no room for a guard)", md_before)
        md_compare = title_run.render_markdown(now, before)
        self.assertIn("Red-zone framing: 2/2 titles without coverage gaps (860 leaves).", md_compare)
        self.assertIn("| Gap | PPSA00002 | Red-zone unframed (main conversion) | 6 | 0 |", md_compare)
        compared = json.loads(title_run.compare_json(now, before))["titles"]
        self.assertEqual(compared["PPSA00002"]["redZoneUnframed"], {"before": 6, "now": 0})

    def test_extra_executable_gap_and_incomplete_conversion_rollup(self):
        summary = {
            "build": {"commit": "abc1234", "dirty": False, "note": ""},
            "machine": {"os": "Windows", "gpu": "RTX", "driver": "1.0", "cpu": "i7"},
            "runs": 1,
            "seconds": 30,
            "titles": {
                "PPSA00001": {
                    "name": "ExtraGap",
                    "version": "1.0",
                    "red_zone": {
                        "leaves": 100,
                        "unframed": 0,
                        "images_without_bounds": 0,
                        "skipped": [],
                        "extra_executables": {
                            "picker/picker.bin": {
                                "leaves": 10,
                                "unframed": 3,
                                "images_without_bounds": 0,
                                "skipped": [{"count": 3, "reason": "store with no room for a guard", "image": "picker.bin"}],
                            },
                        },
                    },
                    "runs": [{"outcome": "rendering", "cache": "cold", "fps": 60.0, "first_error": "", "report": None}],
                },
                "PPSA00002": {
                    "name": "BrokenExtra",
                    "version": "1.0",
                    "red_zone": {"leaves": 50, "unframed": 0, "images_without_bounds": 0, "skipped": []},
                    "runs": [{"outcome": "relink-failed", "cache": "cold", "fps": 0.0, "first_error": "boom", "report": None}],
                },
            },
        }
        md = title_run.render_markdown(summary)
        self.assertIn("Red-zone framing: 0/1 titles without coverage gaps (100 leaves, 1 incomplete).", md)
        self.assertIn("- ExtraGap (PPSA00001): 0/100 unframed, picker/picker.bin: 3/10 unframed (store with no room for a guard)", md)
        self.assertIn("- BrokenExtra (PPSA00002): incomplete conversion", md)
        self.assertEqual(title_run.red_zone_unframed(summary["titles"]["PPSA00001"]), 0)
        compared = json.loads(title_run.compare_json(summary, summary))["titles"]
        self.assertEqual(compared["PPSA00001"]["redZoneUnframed"], {"before": 0, "now": 0})
        self.assertIn("| ExtraGap | PPSA00001 | Red-zone unframed (main conversion) | 0 | 0 |", title_run.render_markdown(summary, summary))


TITLE_RUN_TEST_SHARDS = 4


def iter_title_run_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_title_run_cases(test)
        else:
            yield test


def title_run_test_shard(shard, shard_count=TITLE_RUN_TEST_SHARDS):
    if not 0 <= shard < shard_count:
        raise ValueError("shard index must be within the shard count")
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    cases = sorted(iter_title_run_cases(suite), key=lambda test: test.id())
    return unittest.TestSuite(cases[shard::shard_count])


class TitleRunShardTests(unittest.TestCase):
    def test_title_run_shards_cover_every_case_once(self):
        suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
        expected = [case.id() for case in iter_title_run_cases(suite)]
        found = []
        for shard in range(TITLE_RUN_TEST_SHARDS):
            cases = list(title_run_test_shard(shard))
            self.assertTrue(cases)
            found.extend(case.id() for case in cases)
        self.assertCountEqual(found, expected)
        self.assertEqual(len(found), len(set(found)))

    def test_invalid_shard_selection(self):
        for index, count in ((-1, 4), (4, 4), (0, 0), (0, -1)):
            with self.subTest(index=index, count=count), self.assertRaises(ValueError):
                title_run_test_shard(index, count)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--shard"]:
        if len(sys.argv) != 3:
            print("usage: test_title_run.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            index, count = map(int, sys.argv[2].split("/"))
            suite = title_run_test_shard(index, count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
