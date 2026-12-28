import contextlib
import ctypes
import hashlib
import io
import json
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
import unittest.mock
from unittest.mock import patch

import hw_oracle


MODES = dict(ieee=0, denorm32=0, denorm16=3, dx10_clamp=1, round32=0, round16=0, fp16_overflow=0)


def setUpModule():
    os.environ["HW_ORACLE_RUNTIME"] = "hsa"


class OracleCacheTests(unittest.TestCase):
    def test_failed_build_is_not_cached_and_can_be_retried(self):
        for previous in (None, b"old executable"):
            with self.subTest(previous=previous), tempfile.TemporaryDirectory() as tmp:
                cache = Path(tmp) / "cache"
                cache.mkdir()
                binary = cache / "oracle"
                if previous is not None:
                    binary.write_bytes(previous)
                    os.utime(binary, (0, 0))

                def fail(command, *, check, stdout):
                    self.assertTrue(check)
                    Path(command[command.index("-o") + 1]).write_bytes(b"partial executable")
                    raise subprocess.CalledProcessError(1, command)

                def succeed(command, *, check, stdout):
                    self.assertTrue(check)
                    Path(command[command.index("-o") + 1]).write_bytes(b"complete executable")

                with patch.object(hw_oracle, "CACHE", cache), patch.object(hw_oracle, "rocm_root", return_value=None), \
                        patch.object(hw_oracle.subprocess, "run", side_effect=fail) as compiler:
                    with self.assertRaises(subprocess.CalledProcessError):
                        hw_oracle.oracle()
                    self.assertEqual(binary.read_bytes() if binary.exists() else None, previous)
                    self.assertEqual([file for file in cache.rglob("*") if file.is_file()], [binary] if previous is not None else [])
                    compiler.side_effect = succeed
                    built = hw_oracle.oracle()
                    self.assertEqual(built.read_bytes(), b"complete executable")
                    self.assertEqual(hw_oracle.oracle(), built)
                    self.assertEqual(compiler.call_count, 2)
                    self.assertEqual(set(file for file in cache.rglob("*") if file.is_file()), {built, binary} if previous is not None else {built})
                    if previous is not None:
                        self.assertEqual(binary.read_bytes(), previous)

    def test_overlapping_builds_do_not_expose_partial_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp) / "cache"
            outputs = []

            def compile(command, *, check, stdout):
                self.assertTrue(check)
                output = Path(command[command.index("-o") + 1])
                outputs.append(output)
                binary = output.parent.parent / "oracle"
                output.write_bytes(b"partial executable")
                if len(outputs) == 1:
                    self.assertFalse(binary.exists())
                    self.assertEqual(hw_oracle.oracle().read_bytes(), b"complete executable")
                output.write_bytes(b"complete executable")

            with patch.object(hw_oracle, "CACHE", cache), patch.object(hw_oracle, "rocm_root", return_value=None), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=compile) as compiler:
                binary = hw_oracle.oracle()
                self.assertEqual(binary.read_bytes(), b"complete executable")
                self.assertEqual(compiler.call_count, 2)
                self.assertNotEqual(outputs[0], outputs[1])
                self.assertEqual([file for file in cache.rglob("*") if file.is_file()], [binary])


class CacheDirectoryTests(unittest.TestCase):
    def test_xdg_cache_home_is_used_only_when_absolute(self):
        home = Path.home() / ".cache" / "anyps5-hw-oracle"
        absolute = Path(tempfile.gettempdir()).resolve()
        cases = (
            ({}, home),
            ({"XDG_CACHE_HOME": ""}, home),
            ({"XDG_CACHE_HOME": "relative/cache"}, home),
            ({"XDG_CACHE_HOME": "."}, home),
            ({"XDG_CACHE_HOME": str(absolute)}, absolute / "anyps5-hw-oracle"),
            ({"XDG_CACHE_HOME": "relative/cache", "HW_ORACLE_CACHE": "chosen"}, Path("chosen")),
            ({"XDG_CACHE_HOME": str(absolute), "HW_ORACLE_CACHE": ""}, absolute / "anyps5-hw-oracle"),
        )
        for environment, expected in cases:
            with self.subTest(environment=environment):
                self.assertEqual(hw_oracle.cache_directory(environment), expected)

    def test_module_cache_follows_the_environment_at_import(self):
        environment = {key: value for key, value in os.environ.items() if key not in ("HW_ORACLE_CACHE", "XDG_CACHE_HOME")}
        environment["XDG_CACHE_HOME"] = "relative/cache"
        result = subprocess.run([sys.executable, "-c", "import hw_oracle; print(hw_oracle.CACHE)"],
                                cwd=Path(hw_oracle.__file__).parent, env=environment, check=True,
                                stdout=subprocess.PIPE, text=True)
        self.assertEqual(Path(result.stdout.strip()), Path.home() / ".cache" / "anyps5-hw-oracle")


class InputRowsTests(unittest.TestCase):
    def test_cli_reports_invalid_input_before_tool_lookup(self):
        with tempfile.TemporaryDirectory() as tmp:
            body, rows = Path(tmp) / "body.s", Path(tmp) / "rows.txt"
            body.write_text("s_nop 0", encoding="utf-8")
            argv = ["hw_oracle.py", str(body), str(rows)]
            argv += [part for name, value in MODES.items()
                     for part in ["--" + name.replace("_", "-"), str(value)]]
            for contents in (None, b"not a number\n", b"1 2 3\n", b"-1 0 0 0\n", b"4294967296 0 0 0\n", b"\xff"):
                with self.subTest(contents=contents):
                    rows.unlink(missing_ok=True)
                    if contents is not None:
                        rows.write_bytes(contents)
                    with patch("sys.argv", argv), patch.object(hw_oracle, "assemble") as assemble, \
                            patch.object(hw_oracle, "oracle") as oracle, \
                            contextlib.redirect_stdout(io.StringIO()) as output, \
                            contextlib.redirect_stderr(io.StringIO()) as errors, \
                            self.assertRaises(SystemExit) as exited:
                        hw_oracle.main()
                    self.assertEqual(exited.exception.code, 2)
                    self.assertIn("error:", errors.getvalue())
                    self.assertEqual(output.getvalue(), "")
                    assemble.assert_not_called()
                    oracle.assert_not_called()

    def test_cli_accepts_utf8_bom_in_body_and_rows(self):
        with tempfile.TemporaryDirectory() as directory:
            body, rows = (Path(directory) / name for name in ("body.s", "rows.txt"))
            argv = ["hw_oracle.py", str(body), str(rows)]
            argv += [item for name, value in MODES.items()
                     for item in ["--" + name.replace("_", "-"), str(value)]]
            for bom in ("body", "rows"):
                with self.subTest(bom=bom):
                    body.write_text("s_nop 0", encoding="utf-8-sig" if bom == "body" else "utf-8")
                    rows.write_text("1 2 3 4\n", encoding="utf-8-sig" if bom == "rows" else "utf-8")
                    with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[]) as run:
                        hw_oracle.main()
                    run.assert_called_once_with("s_nop 0", [(1, 2, 3, 4)], b"", False, False, **MODES, lds=4096)

    def test_successful_dispatch_without_output_cannot_reuse_previous_results(self):
        with tempfile.TemporaryDirectory() as directory:
            runner = Path(directory) / "runner.py"
            runner.write_text(
                "import sys\nfrom pathlib import Path\n"
                "output = Path(sys.argv[3])\n"
                "marker = output.with_suffix('.seen')\n"
                "if not marker.exists():\n"
                "    output.write_bytes(bytes(int(sys.argv[1]) * 64))\n"
                "    marker.touch()\n", encoding="utf-8")
            for wave64 in (False, True):
                with self.subTest(wave64=wave64), patch.object(hw_oracle, "assemble", return_value=runner), \
                        patch.object(hw_oracle, "oracle", return_value=sys.executable):
                    with self.assertRaises(FileNotFoundError):
                        hw_oracle.run("s_nop 0", [(0, 0, 0, 0)] * 1025, wave64=wave64, **MODES)


    def test_oracle_output_must_match_the_padded_dispatch_size(self):
        for delta in (-1, 1, 64):
            def dispatch(command, **kwargs):
                Path(command[4]).write_bytes(bytes(int(command[2]) * 64 + delta))

            with self.subTest(delta=delta), patch.object(hw_oracle, "assemble", return_value="kernel.co"), \
                    patch.object(hw_oracle, "oracle", return_value="oracle"), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
                with self.assertRaisesRegex(ValueError, "Oracle output size"):
                    hw_oracle.run("s_nop 0", [(0, 0, 0, 0)], **MODES)


    def test_invalid_rows_fail_before_assembler_or_gpu_lookup(self):
        for row in ((1, 2, 3), (1, 2, 3, 4, 5), (-1, 0, 0, 0),
                    (0x100000000, 0, 0, 0), (1.5, 0, 0, 0), ("1", 0, 0, 0)):
            with self.subTest(row=row), patch.object(hw_oracle, "assemble", side_effect=AssertionError("assembler called")) as assemble:
                with self.assertRaisesRegex(ValueError, "row 1"):
                    hw_oracle.run("s_nop 0", [row], **MODES)
                assemble.assert_not_called()

    def test_cli_rejects_empty_rows_before_running_tools(self):
        with tempfile.TemporaryDirectory() as tmp:
            body, rows = Path(tmp) / "body.s", Path(tmp) / "rows.txt"
            body.write_text("s_nop 0", encoding="utf-8")
            argv = ["hw_oracle.py", str(body), str(rows), "--json"]
            argv += [part for name, value in MODES.items()
                     for part in ["--" + name.replace("_", "-"), str(value)]]
            for contents in ("", "\n \t\n"):
                with self.subTest(contents=contents):
                    rows.write_text(contents, encoding="utf-8")
                    with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[]) as run, \
                            patch.object(hw_oracle, "target", return_value="gfx1030") as target, \
                            contextlib.redirect_stdout(io.StringIO()) as output, \
                            contextlib.redirect_stderr(io.StringIO()) as errors, \
                            self.assertRaises(SystemExit) as exited:
                        hw_oracle.main()
                    self.assertEqual(exited.exception.code, 2)
                    self.assertIn("at least one input row", errors.getvalue())
                    self.assertEqual(output.getvalue(), "")
                    run.assert_not_called()
                    target.assert_not_called()

    def test_unsigned_bits_and_indexable_values_are_preserved(self):
        class Indexable:
            def __index__(self):
                return 0xffffffff

        def dispatch(command, **kwargs):
            data = Path(command[3]).read_bytes()
            self.assertEqual(data[:16], hw_oracle.struct.pack("<4I", 0, 0xffffffff, 0x80000000, 1))
            self.assertEqual(data[16:32 * 16], bytes(31 * 16))
            self.assertEqual(data[32 * 16:], b"extra")
            Path(command[4]).write_bytes(bytes(32 * 64))

        with patch.object(hw_oracle, "assemble", return_value="kernel.co"), \
                patch.object(hw_oracle, "oracle", return_value="oracle"), \
                patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
            results = hw_oracle.run("s_nop 0", [(0, Indexable(), 0x80000000, True)], b"extra", **MODES)
        self.assertEqual(results, [tuple([0] * 16)])

    def test_extra_stays_at_same_offset_across_dispatches(self):
        for wave64, expected_dispatches in ((False, [1024, 32]), (True, [512, 512, 64])):
            calls = []

            def dispatch(command, **kwargs):
                threads = int(command[2])
                calls.append((threads, Path(command[3]).read_bytes()))
                Path(command[4]).write_bytes(bytes(threads * 64))

            with self.subTest(wave64=wave64), patch.object(hw_oracle, "assemble", return_value="kernel.co"), \
                    patch.object(hw_oracle, "oracle", return_value="oracle"), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
                hw_oracle.run("s_nop 0", [(0, 0, 0, 0)] * 1025, b"extra", wave64=wave64, **MODES)
            rows_per_dispatch = 512 if wave64 else 1024
            self.assertEqual([threads for threads, _ in calls], expected_dispatches)
            for threads, data in calls:
                self.assertEqual(data[threads * 16:rows_per_dispatch * 16], bytes((rows_per_dispatch - threads) * 16))
                self.assertEqual(data[rows_per_dispatch * 16:], b"extra")

    def test_cli_accepts_zero_padded_decimal_rows(self):
        with tempfile.TemporaryDirectory() as tmp:
            body, rows = Path(tmp) / "body.s", Path(tmp) / "rows.txt"
            body.write_text("s_nop 0")
            rows.write_text("0001 08 0xFFFFFFFF 0b10\n")
            argv = ["hw_oracle.py", str(body), str(rows)]
            argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[]) as run:
                hw_oracle.main()
            self.assertEqual(run.call_args.args[1], [(1, 8, 0xffffffff, 2)])

    def test_validation_only_reports_dispatch_shape_without_running_tools(self):
        with tempfile.TemporaryDirectory() as directory:
            body, rows, extra = (Path(directory) / name for name in ("body.s", "rows.txt", "extra.bin"))
            body.write_text("v_mov_b32 v10, v4", encoding="utf-8")
            extra.write_bytes(b"abc")
            options = [part for name, value in MODES.items() for part in ["--" + name.replace("_", "-"), str(value)]]
            for count in (1, 33, 513, 1025):
                rows.write_text("1 2 3 4\n" * count, encoding="utf-8")
                for wave64 in (False, True):
                    argv = ["hw_oracle.py", str(body), str(rows), *options, "--validate-only", "--json", "--extra", str(extra)]
                    if wave64:
                        argv.append("--wave64")
                    with self.subTest(count=count, wave64=wave64), patch("sys.argv", argv), \
                            patch.object(hw_oracle, "run", side_effect=AssertionError("GPU run")), \
                            patch.object(hw_oracle, "target", side_effect=AssertionError("target lookup")), \
                            contextlib.redirect_stdout(io.StringIO()) as output:
                        self.assertEqual(hw_oracle.main(), 0)
                    report = json.loads(output.getvalue())
                    wave = 64 if wave64 else 32
                    padded = (count + wave - 1) // wave * wave
                    dispatch = 512 if wave64 else 1024
                    self.assertTrue(report["validation_only"])
                    self.assertEqual((report["rows"], report["padded_rows"], report["dispatches"]),
                                     (count, padded, (padded + dispatch - 1) // dispatch))
                    self.assertEqual(report["extra_bytes"], 3)
                    self.assertEqual(report["floating_point_modes"], MODES)
                    self.assertNotIn("assembly_target", report)
            for lds in (-1, 65537):
                with self.subTest(lds=lds), patch("sys.argv", [*argv, "--lds", str(lds)]), \
                        contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as exited:
                    hw_oracle.main()
                self.assertEqual(exited.exception.code, 2)



class JsonReportTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.body = self.root / "body.s"
        self.body.write_text("v_mov_b32 v10, v4\n", encoding="utf-8")
        self.rows = self.root / "rows.txt"
        self.rows.write_text("0xffffffff 0x80000000 08 0\n1 2 3 4\n", encoding="utf-8")
        self.extra = self.root / "extra.bin"
        self.extra.write_bytes(b"\x00\xff\x01")
        self.runner = self.root / "runner.py"
        self.runner.write_text(
            "import sys\nfrom pathlib import Path\n"
            "count = int(sys.argv[1])\n"
            "data = Path(sys.argv[2]).read_bytes()\n"
            "Path(sys.argv[3]).write_bytes(b''.join(data[i*16:i*16+16] * 4 for i in range(count)))\n"
            "print('fixture tool diagnostic')\n", encoding="utf-8")

    def cli(self, *options, output=None):
        argv = ["hw_oracle.py", str(self.body), str(self.rows), *options]
        argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
        if output is None:
            output = io.StringIO()
        with patch("sys.argv", argv), patch.object(hw_oracle, "assemble", return_value=self.runner), \
                patch.object(hw_oracle, "oracle", return_value=sys.executable), \
                patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1030"}), \
                contextlib.redirect_stdout(output), tempfile.TemporaryFile(mode="w+", encoding="utf-8") as errors:
            with contextlib.redirect_stderr(errors):
                hw_oracle.main()
            errors.seek(0)
            return output.getvalue(), errors.read()

    def test_json_preserves_unsigned_words_and_explicit_run_settings(self):
        output, errors = self.cli("--json", "--wave64", "--coarse", "--lds", "8192", "--outs", "3", "--extra", str(self.extra))
        report = json.loads(output)
        self.assertEqual(report["schema_version"], 1)
        self.assertEqual(report["assembly_target"], "gfx1030")
        self.assertEqual(report["wave_size"], 64)
        self.assertEqual(report["floating_point_modes"], MODES)
        self.assertEqual(report["lds_bytes"], 8192)
        self.assertEqual(report["memory"], "coarse")
        self.assertEqual(report["output_registers"], ["v10", "v11", "v12"])
        self.assertEqual(report["body"], "v_mov_b32 v10, v4\n")
        self.assertEqual(report["extra_bytes"], 3)
        self.assertEqual(report["extra_sha256"], hashlib.sha256(b"\x00\xff\x01").hexdigest())
        self.assertEqual(report["rows"], [
            {"input": [0xffffffff, 0x80000000, 8, 0], "output": [0xffffffff, 0x80000000, 8]},
            {"input": [1, 2, 3, 4], "output": [1, 2, 3]},
        ])
        self.assertIn("fixture tool diagnostic", errors)

    def test_defaults_include_all_registers_and_empty_extra_identity(self):
        output, _ = self.cli("--json")
        report = json.loads(output)
        self.assertEqual(report["wave_size"], 32)
        self.assertEqual(report["memory"], "fine")
        self.assertEqual(report["lds_bytes"], 4096)
        self.assertEqual(report["extra_bytes"], 0)
        self.assertEqual(report["extra_sha256"], hashlib.sha256(b"").hexdigest())
        self.assertEqual(report["output_registers"], [f"v{index}" for index in range(10, 26)])
        self.assertEqual(report["rows"][1]["output"], [1, 2, 3, 4] * 4)

    def test_json_keeps_input_order_across_dispatches_and_omits_padding(self):
        self.rows.write_text("\n".join(f"{index} 0 0 0" for index in range(1025)), encoding="utf-8")
        for options, dispatches in (([], 2), (["--wave64"], 3)):
            with self.subTest(options=options):
                output, errors = self.cli("--json", "--outs", "1", *options)
                report = json.loads(output)
                self.assertEqual(report["rows"], [{"input": [index, 0, 0, 0], "output": [index]} for index in range(1025)])
                self.assertEqual(errors.count("fixture tool diagnostic"), dispatches)

    def test_plain_hex_output_remains_unchanged(self):
        output, errors = self.cli("--outs", "2")
        self.assertEqual(output, "ffffffff 80000000\n00000001 00000002\n")
        self.assertIn("fixture tool diagnostic", errors)

    def test_failed_dispatch_emits_no_json_report(self):
        self.runner.write_text("import sys\nprint('fixture dispatch failed')\nsys.exit(7)\n", encoding="utf-8")
        output = io.StringIO()
        with self.assertRaises(subprocess.CalledProcessError) as error:
            self.cli("--json", output=output)
        self.assertEqual(error.exception.returncode, 7)
        self.assertEqual(output.getvalue(), "")

    def test_invalid_json_input_fails_before_tool_lookup(self):
        self.rows.write_text("0x100000000 0 0 0\n", encoding="utf-8")
        output = io.StringIO()
        with patch.object(hw_oracle, "target", side_effect=AssertionError("target lookup")) as target:
            with self.assertRaises(SystemExit) as exited:
                self.cli("--json", output=output)
            self.assertEqual(exited.exception.code, 2)
            target.assert_not_called()
        self.assertEqual(output.getvalue(), "")


class FloatModeTests(unittest.TestCase):
    def test_python_requires_each_mode(self):
        for name in MODES:
            with self.subTest(name=name):
                modes = {key: value for key, value in MODES.items() if key != name}
                with self.assertRaises(TypeError), patch.object(hw_oracle, "assemble") as assemble:
                    hw_oracle.run("s_nop 0", [], **modes)
                assemble.assert_not_called()

    def test_invalid_modes_fail_before_tool_lookup(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target") as target:
            for name in MODES:
                limit = 4 if name in ("denorm32", "denorm16", "round32", "round16") else 2
                for value in (-1, limit, 0.5, "0"):
                    with self.subTest(name=name, value=value):
                        with self.assertRaisesRegex(ValueError, name):
                            hw_oracle.assemble("s_nop 0", Path(tmp), False, **(MODES | {name: value}))
            target.assert_not_called()

    def test_cli_requires_each_mode(self):
        flags = {name: ["--" + name.replace("_", "-"), str(value)] for name, value in MODES.items()}
        for name in MODES:
            argv = ["hw_oracle.py", "missing.s", "missing.txt"]
            argv += [item for key, flag in flags.items() if key != name for item in flag]
            with self.subTest(name=name), patch("sys.argv", argv), contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as error:
                    hw_oracle.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn(flags[name][0], errors.getvalue())

    def test_cli_forwards_explicit_modes(self):
        with tempfile.TemporaryDirectory() as tmp:
            body = Path(tmp) / "body.s"
            rows = Path(tmp) / "rows.txt"
            body.write_text("s_nop 0")
            rows.write_text("1 2 3 4\n")
            modes = dict(ieee=1, denorm32=2, denorm16=1, dx10_clamp=0, round32=3, round16=2, fp16_overflow=1)
            argv = ["hw_oracle.py", str(body), str(rows), "--wave64", "--coarse"]
            argv += [item for name, value in modes.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[]) as run:
                hw_oracle.main()
            run.assert_called_once_with("s_nop 0", [(1, 2, 3, 4)], b"", True, True, **modes, lds=4096)

    def test_run_forwards_modes_to_assembler(self):
        with patch.object(hw_oracle, "assemble") as assemble:
            hw_oracle.run("s_nop 0", [], wave64=True, **MODES)
        self.assertEqual(assemble.call_args.args[0], "s_nop 0")
        self.assertTrue(assemble.call_args.args[2])
        self.assertEqual(assemble.call_args.kwargs, MODES | {"lds": 4096})

    def assembled(self, assembly_target, **modes):
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target", return_value=assembly_target),                 patch.object(hw_oracle.subprocess, "run") as run, patch.object(hw_oracle, "tool", return_value="clang"):
            hw_oracle.assemble("s_nop 0", Path(tmp), False, **(MODES | modes))
            self.assertIn(f"-mcpu={assembly_target}", run.call_args_list[0].args[0])
            return (Path(tmp) / "k.s").read_text()

    def test_template_keeps_kernel_modes_and_counters_before_gfx12(self):
        for assembly_target in ("gfx1013", "gfx1036", "gfx1100", "gfx1151"):
            with self.subTest(target=assembly_target):
                text = self.assembled(assembly_target, ieee=1, dx10_clamp=0)
                self.assertIn(".amdhsa_ieee_mode 1\n", text)
                self.assertIn(".amdhsa_dx10_clamp 0\n", text)
                self.assertIn("s_waitcnt lgkmcnt(0)\n", text)
                self.assertIn("s_waitcnt vmcnt(0)\n", text)
                self.assertNotIn("s_wait_", text)
                self.assertNotRegex(text.replace("@function", ""), "@[A-Z0-9_]+@")

    def test_template_omits_removed_kernel_modes_on_gfx12(self):
        for assembly_target in ("gfx1200", "gfx1201", "gfx12-generic"):
            with self.subTest(target=assembly_target):
                text = self.assembled(assembly_target, ieee=None, dx10_clamp=None)
                self.assertIn(f'.amdgcn_target "amdgcn-amd-amdhsa--{assembly_target}"', text)
                self.assertNotIn("ieee_mode", text)
                self.assertNotIn("dx10_clamp", text)
                self.assertNotIn("s_waitcnt", text)
                self.assertIn("s_wait_kmcnt 0\n", text)
                self.assertIn("s_wait_loadcnt 0\n", text)
                self.assertIn(".amdhsa_float_denorm_mode_16_64 3\n", text)
                self.assertNotRegex(text.replace("@function", ""), "@[A-Z0-9_]+@")

    def test_removed_kernel_modes_must_match_the_target(self):
        cases = (("gfx1201", dict(ieee=0, dx10_clamp=None), "ieee must be None on gfx1201"),
                 ("gfx1201", dict(ieee=None, dx10_clamp=1), "dx10_clamp must be None on gfx1201"),
                 ("gfx1036", dict(ieee=None), "ieee must be an integer from 0 to 1 on gfx1036"),
                 ("gfx1100", dict(dx10_clamp=None), "dx10_clamp must be an integer from 0 to 1 on gfx1100"))
        for assembly_target, modes, message in cases:
            with self.subTest(target=assembly_target, modes=modes), tempfile.TemporaryDirectory() as tmp,                     patch.object(hw_oracle, "target", return_value=assembly_target),                     patch.object(hw_oracle.subprocess, "run") as run, self.assertRaisesRegex(ValueError, message):
                hw_oracle.assemble("s_nop 0", Path(tmp), False, **(MODES | modes))
            run.assert_not_called()

    def test_only_removed_kernel_modes_take_none(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target") as target:
            for name in MODES.keys() - {"ieee", "dx10_clamp"}:
                with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"{name} must be an integer from 0 to [13]$"):
                    hw_oracle.assemble("s_nop 0", Path(tmp), False, **(MODES | {name: None}))
            target.assert_not_called()

    def test_cli_forwards_none_for_removed_kernel_modes(self):
        with tempfile.TemporaryDirectory() as tmp:
            body = Path(tmp) / "body.s"
            rows = Path(tmp) / "rows.txt"
            body.write_text("s_nop 0")
            rows.write_text("1 2 3 4\n")
            argv = ["hw_oracle.py", str(body), str(rows), "--json"]
            argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            argv[argv.index("--ieee") + 1] = "none"
            argv[argv.index("--dx10-clamp") + 1] = "none"
            with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[(0,) * 16]) as run,                     patch.object(hw_oracle, "target", return_value="gfx1201"),                     contextlib.redirect_stdout(io.StringIO()) as output:
                hw_oracle.main()
            modes = MODES | {"ieee": None, "dx10_clamp": None}
            run.assert_called_once_with("s_nop 0", [(1, 2, 3, 4)], b"", False, False, **modes, lds=4096)
            self.assertEqual(json.loads(output.getvalue())["floating_point_modes"], modes)

    def test_cli_rejects_other_values_for_removed_kernel_modes(self):
        flags = [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
        for flag in ("--ieee", "--dx10-clamp"):
            for value in ("2", "None", "", "-1"):
                argv = ["hw_oracle.py", "missing.s", "missing.txt", *flags]
                argv[argv.index(flag) + 1] = value
                with self.subTest(flag=flag, value=value), patch("sys.argv", argv),                         contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as error:
                    hw_oracle.main()
                self.assertEqual(error.exception.code, 2)
                self.assertIn(flag, errors.getvalue())
                self.assertIn("choose from 0, 1, none", errors.getvalue())


class TargetOverrideTests(unittest.TestCase):
    def setUp(self):
        detector = getattr(hw_oracle, "detected_target", hw_oracle.target)
        detector.cache_clear()

    def tearDown(self):
        detector = getattr(hw_oracle, "detected_target", hw_oracle.target)
        detector.cache_clear()

    def test_override_is_read_for_each_call_without_a_gpu_probe(self):
        with patch.object(hw_oracle, "oracle", side_effect=AssertionError("GPU probe")):
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1030"}):
                self.assertEqual(hw_oracle.target(), "gfx1030")
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1100"}):
                self.assertEqual(hw_oracle.target(), "gfx1100")

    def test_device_selection_uses_its_own_cached_target(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runner = root / "probe.py"
            runner.write_text(
                "import os\nfrom pathlib import Path\n"
                "visible = os.environ.get('ROCR_VISIBLE_DEVICES', 'unset')\n"
                "with Path(__file__).with_name('probes.txt').open('a', encoding='utf-8') as log:\n"
                "    log.write(visible + '\\n')\n"
                "print({'0': 'gfx1030', '1': 'gfx1100', 'unset': 'gfx900'}[visible])\n",
                encoding="utf-8")
            binary = root / ("oracle.cmd" if os.name == "nt" else "oracle")
            if os.name == "nt":
                binary.write_text('@"%HW_ORACLE_TEST_PYTHON%" "%~dp0probe.py" %*\n', encoding="ascii")
            else:
                binary.write_text(f'#!/bin/sh\nexec {shlex.quote(sys.executable)} {shlex.quote(str(runner))} "$@"\n',
                                  encoding="utf-8")
                binary.chmod(0o755)
            with patch.object(hw_oracle, "oracle", return_value=binary), \
                    patch.dict(os.environ, {"HW_ORACLE_TARGET": "", "HW_ORACLE_TEST_PYTHON": sys.executable}):
                os.environ["ROCR_VISIBLE_DEVICES"] = "0"
                self.assertEqual(hw_oracle.detected_target(binary, "1"), "gfx1100")
                for visible, expected in (("0", "gfx1030"), ("0", "gfx1030"),
                                          ("1", "gfx1100"), ("1", "gfx1100"),
                                          ("0", "gfx1030"), (None, "gfx900"), (None, "gfx900")):
                    if visible is None:
                        os.environ.pop("ROCR_VISIBLE_DEVICES", None)
                    else:
                        os.environ["ROCR_VISIBLE_DEVICES"] = visible
                    self.assertEqual(hw_oracle.target(), expected)
            self.assertEqual((root / "probes.txt").read_text(encoding="utf-8").splitlines(),
                             ["1", "0", "unset"])

    def test_removing_override_restores_cached_detection_for_that_binary(self):
        reply = subprocess.CompletedProcess([], 0, "gfx1030\n", "")
        with patch.object(hw_oracle, "oracle", return_value=Path("oracle-a")), \
                patch.object(hw_oracle.subprocess, "run", return_value=reply) as probe:
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": ""}):
                self.assertEqual(hw_oracle.target(), "gfx1030")
                self.assertEqual(hw_oracle.target(), "gfx1030")
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1100"}):
                self.assertEqual(hw_oracle.target(), "gfx1100")
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": ""}):
                self.assertEqual(hw_oracle.target(), "gfx1030")
            self.assertEqual(probe.call_count, 1)
            with patch.object(hw_oracle, "oracle", return_value=Path("oracle-b")), \
                    patch.dict(os.environ, {"HW_ORACLE_TARGET": ""}):
                probe.return_value = subprocess.CompletedProcess([], 0, "gfx1200\n", "")
                self.assertEqual(hw_oracle.target(), "gfx1200")
            self.assertEqual(probe.call_count, 2)


class HsaIdentityTests(unittest.TestCase):
    def test_hsa_identity_parses_selected_agent(self):
        hw_oracle.hsa_identity.cache_clear()
        output = ("name\tgfx1013\nvendor\tAMD\nproduct\tPlayStation 5 GPU\n"
                  "chip_id\t5116\nasic_revision\t1\ncompute_units\t36\n")
        reply = subprocess.CompletedProcess([], 0, output, "")
        with patch.object(hw_oracle.subprocess, "run", return_value=reply) as run, \
                patch.dict(os.environ, {"ROCR_VISIBLE_DEVICES": "0"}):
            identity = hw_oracle.hsa_identity(Path("oracle"), "1")
        self.assertEqual(identity, {
            "name": "gfx1013",
            "vendor": "AMD",
            "product": "PlayStation 5 GPU",
            "chip_id": 0x13fc,
            "asic_revision": 1,
            "compute_units": 36,
        })
        self.assertEqual(run.call_args.args[0], [Path("oracle"), "--identity"])
        self.assertEqual(run.call_args.kwargs["env"]["ROCR_VISIBLE_DEVICES"], "1")
        hw_oracle.hsa_identity.cache_clear()

    def test_hsa_identity_rejects_malformed_output(self):
        valid = ("name\tgfx1013\nvendor\tAMD\nproduct\tPlayStation 5 GPU\n"
                 "chip_id\t5116\nasic_revision\t1\ncompute_units\t36\n")
        malformed = (
            valid.replace("compute_units\t36\n", ""),
            valid + "name\tgfx1013\n",
            valid.replace("vendor\tAMD", "maker\tAMD"),
            valid.replace("chip_id\t5116", "chip_id\tnot-a-number"),
            valid.replace("compute_units\t36", "compute_units\t-1"),
        )
        for index, output in enumerate(malformed):
            reply = subprocess.CompletedProcess([], 0, output, "")
            with self.subTest(index=index), patch.object(hw_oracle.subprocess, "run", return_value=reply), \
                    self.assertRaisesRegex(ValueError, "HSA identity"):
                hw_oracle.hsa_identity(Path(f"oracle-{index}"), None)


class OracleConfigurationTests(unittest.TestCase):
    @unittest.skipIf(os.name == "nt", "POSIX executable compiler fixture")
    def test_path_selecting_another_compiler_invalidates_the_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("first", "second"):
                compiler = root / name / "fixture-cc"
                compiler.parent.mkdir()
                compiler.write_text(
                    "#!" + sys.executable + "\nimport sys\nfrom pathlib import Path\n"
                    "Path(sys.argv[sys.argv.index('-o') + 1]).write_bytes(" + repr(name.encode()) + ")\n",
                    encoding="utf-8")
                compiler.chmod(0o755)
            with patch.object(hw_oracle, "CACHE", root / "cache"), \
                    patch.object(hw_oracle, "rocm_root", return_value=None):
                with patch.dict(os.environ, {"CC": "fixture-cc", "PATH": str(root / "first")}):
                    first = hw_oracle.oracle()
                    self.assertEqual(first.read_bytes(), b"first")
                    self.assertEqual(hw_oracle.oracle(), first)
                with patch.dict(os.environ, {"CC": "fixture-cc", "PATH": str(root / "second")}):
                    second = hw_oracle.oracle()
                    self.assertEqual(second.read_bytes(), b"second")
                    self.assertNotEqual(first, second)

    @unittest.skipIf(os.name == "nt", "POSIX executable compiler fixture")
    def test_replacing_selected_compiler_invalidates_the_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            compiler = root / "fixture-cc"

            def install(value, timestamp):
                compiler.write_text(
                    "#!" + sys.executable + "\nimport sys\nfrom pathlib import Path\n"
                    "Path(sys.argv[sys.argv.index('-o') + 1]).write_bytes(" + repr(value) + ")\n",
                    encoding="utf-8")
                compiler.chmod(0o755)
                os.utime(compiler, ns=(timestamp, timestamp))

            with patch.object(hw_oracle, "CACHE", root / "cache"), \
                    patch.object(hw_oracle, "rocm_root", return_value=None), \
                    patch.dict(os.environ, {"CC": "fixture-cc", "PATH": str(root)}):
                install(b"first", 1_000_000_000)
                first = hw_oracle.oracle()
                self.assertEqual(first.read_bytes(), b"first")
                self.assertEqual(hw_oracle.oracle(), first)
                install(b"other", 2_000_000_000)
                second = hw_oracle.oracle()
                self.assertEqual(second.read_bytes(), b"other")
                self.assertNotEqual(first, second)


    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux compiler and shared-library fixture")
    def test_cache_and_compiler_command_with_host_toolchain(self):
        compiler = shutil.which("cc")
        if compiler is None:
            self.skipTest("C compiler not found")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            runtime = root / "runtime"
            (runtime / "lib").mkdir(parents=True)
            stub = root / "runtime.c"
            stub.write_text("void runtime_stub(void) {}\n", encoding="utf-8")
            subprocess.run([compiler, "-shared", "-fPIC", str(stub), "-o", str(runtime / "lib/libhsa-runtime64.so")], check=True)
            source = root / "source"
            source.mkdir()
            source_file = source / "oracle.c"
            source_file.write_text('#include <stdio.h>\nint main(void) { printf("%d", VALUE); }\n', encoding="utf-8")
            os.utime(source_file, (0, 0))
            wrapper = root / "compiler wrapper"
            wrapper.write_text("#!/bin/sh\nexec " + shlex.quote(compiler) + ' "$@"\n', encoding="utf-8")
            wrapper.chmod(0o755)
            with patch.object(hw_oracle, "HERE", source), patch.object(hw_oracle, "CACHE", root / "cache"), \
                    patch.object(hw_oracle, "rocm_root", return_value=runtime):
                with patch.dict(os.environ, {"CC": shlex.quote(str(wrapper)) + " -DVALUE=7"}):
                    first = hw_oracle.oracle()
                    self.assertEqual(subprocess.check_output([first]), b"7")
                    self.assertEqual(hw_oracle.oracle(), first)
                with patch.dict(os.environ, {"CC": shlex.quote(str(wrapper)) + " -DVALUE=8"}):
                    second = hw_oracle.oracle()
                    self.assertNotEqual(second, first)
                    self.assertEqual(subprocess.check_output([second]), b"8")
                    source_file.write_text('#include <stdio.h>\nint main(void) { printf("%d", VALUE + 1); }\n', encoding="utf-8")
                    os.utime(source_file, (0, 0))
                    third = hw_oracle.oracle()
                    self.assertNotEqual(third, second)
                    self.assertEqual(subprocess.check_output([third]), b"9")

    def test_compiler_command_supports_wrapper_and_flags(self):
        with tempfile.TemporaryDirectory() as tmp:
            def compile(command, *, check, stdout):
                self.assertEqual(command[:3], ["ccache", "cc", "-fno-omit-frame-pointer"])
                Path(command[command.index("-o") + 1]).write_bytes(b"executable")

            with patch.object(hw_oracle, "CACHE", Path(tmp)), patch.object(hw_oracle, "rocm_root", return_value=None), \
                    patch.dict(os.environ, {"CC": "ccache cc -fno-omit-frame-pointer"}), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=compile):
                self.assertEqual(hw_oracle.oracle().read_bytes(), b"executable")

    def test_source_change_with_preserved_timestamp_invalidates_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            source.mkdir()
            source_file = source / "oracle.c"
            source_file.write_text("first", encoding="utf-8")
            os.utime(source_file, (0, 0))

            def compile(command, *, check, stdout):
                Path(command[command.index("-o") + 1]).write_bytes(source_file.read_bytes())

            with patch.object(hw_oracle, "HERE", source), patch.object(hw_oracle, "CACHE", root / "cache"), \
                    patch.object(hw_oracle, "rocm_root", return_value=None), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=compile) as compiler:
                self.assertEqual(hw_oracle.oracle().read_bytes(), b"first")
                source_file.write_text("second", encoding="utf-8")
                os.utime(source_file, (0, 0))
                self.assertEqual(hw_oracle.oracle().read_bytes(), b"second")
                self.assertEqual(compiler.call_count, 2)

    def test_compiler_change_invalidates_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            def compile(command, *, check, stdout):
                Path(command[command.index("-o") + 1]).write_bytes(command[0].encode())

            with patch.object(hw_oracle, "CACHE", Path(tmp)), patch.object(hw_oracle, "rocm_root", return_value=None), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=compile) as compiler:
                with patch.dict(os.environ, {"CC": "cc"}):
                    self.assertEqual(hw_oracle.oracle().read_bytes(), b"cc")
                with patch.dict(os.environ, {"CC": "clang"}):
                    self.assertEqual(hw_oracle.oracle().read_bytes(), b"clang")
                self.assertEqual(compiler.call_count, 2)

    def test_runtime_path_change_invalidates_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def compile(command, *, check, stdout):
                library_path = next(option for option in command if option.startswith("-L"))
                Path(command[command.index("-o") + 1]).write_bytes(library_path.encode())

            with patch.object(hw_oracle, "CACHE", root / "cache"), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=compile) as compiler:
                with patch.object(hw_oracle, "rocm_root", return_value=root / "one"):
                    first = hw_oracle.oracle()
                    self.assertEqual(first.read_bytes(), ("-L" + str((root / "one").resolve() / "lib")).encode())
                with patch.object(hw_oracle, "rocm_root", return_value=root / "two"):
                    second = hw_oracle.oracle()
                    self.assertNotEqual(second, first)
                    self.assertEqual(second.read_bytes(), ("-L" + str((root / "two").resolve() / "lib")).encode())
                self.assertEqual(compiler.call_count, 2)


class GroupSegmentTests(unittest.TestCase):
    def test_wave64_dispatches_at_most_512_rows(self):
        rows = [(index, 0, 0, 0) for index in range(1025)]
        for wave64, expected in ((False, [1024, 32]), (True, [512, 512, 64])):
            with self.subTest(wave64=wave64), tempfile.TemporaryDirectory() as tmp:
                dispatch_sizes = []

                def dispatch(command, *, check, env, stdout):
                    self.assertTrue(check)
                    dispatch_sizes.append(int(command[2]))
                    Path(command[4]).write_bytes(bytes(int(command[2]) * 64))

                with patch.object(hw_oracle, "assemble", return_value=Path(tmp) / "kernel.co"), \
                        patch.object(hw_oracle, "oracle", return_value="oracle"), \
                        patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
                    result = hw_oracle.run("s_nop 0", rows, wave64=wave64, **MODES)

                self.assertEqual(dispatch_sizes, expected)
                self.assertEqual(len(result), len(rows))

    def test_cli_forwards_lds(self):
        with tempfile.TemporaryDirectory() as tmp:
            body = Path(tmp) / "body.s"
            rows = Path(tmp) / "rows.txt"
            body.write_text("s_nop 0")
            rows.write_text("1 2 3 4\n")
            argv = ["hw_oracle.py", str(body), str(rows), "--lds", "8192"]
            argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            with patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[]) as run:
                hw_oracle.main()
            self.assertEqual(run.call_args.kwargs["lds"], 8192)

    def test_run_forwards_lds_to_assembler(self):
        with patch.object(hw_oracle, "assemble") as assemble:
            hw_oracle.run("s_nop 0", [], lds=65536, **MODES)
        self.assertEqual(assemble.call_args.kwargs["lds"], 65536)

    def test_invalid_lds_fails_before_tool_lookup(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target") as target:
            for value in (-1, 65537, 0.5, "4096"):
                with self.subTest(value=value), self.assertRaisesRegex(ValueError, "lds"):
                    hw_oracle.assemble("s_nop 0", Path(tmp), False, lds=value, **MODES)
            target.assert_not_called()

    def test_template_takes_lds(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target", return_value="gfx1036"), \
                patch.object(hw_oracle.subprocess, "run"), patch.object(hw_oracle, "tool", return_value="clang"):
            hw_oracle.assemble("s_nop 0", Path(tmp), False, lds=8192, **MODES)
            text = (Path(tmp) / "k.s").read_text()
        self.assertIn(".amdhsa_group_segment_fixed_size 8192", text)
        self.assertIn(".group_segment_fixed_size: 8192", text)
        self.assertNotIn("@LDS@", text)


class SourceEncodingTests(unittest.TestCase):
    def test_assembly_source_is_utf8(self):
        body = "  s_nop 0  ; v0 \u2192 v10, caf\u00e9"
        with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target", return_value="gfx1036"), \
                patch.object(hw_oracle, "runtime", return_value="hsa"), patch.object(hw_oracle.subprocess, "run"), \
                patch.object(hw_oracle, "tool", return_value="clang"):
            hw_oracle.assemble(body, Path(tmp), False, **MODES)
            text = (Path(tmp) / "k.s").read_bytes().decode("utf-8")
        self.assertIn(body, text)


class AssemblyTests(unittest.TestCase):
    def test_condition_operands_match_wave_size(self):
        for name in ("clang", "ld.lld"):
            try:
                hw_oracle.tool(name)
            except SystemExit as error:
                self.skipTest(str(error))
        targets = subprocess.run([hw_oracle.tool("clang"), "--print-targets"], capture_output=True, text=True).stdout
        if "amdgcn" not in targets:
            self.skipTest("clang has no AMDGPU target")
        probe = subprocess.run([hw_oracle.tool("ld.lld"), "-m", "elf64_amdgpu"], capture_output=True, text=True)
        if "unknown emulation" in probe.stderr:
            self.skipTest("ld.lld has no elf64_amdgpu emulation")
        for wave64, vcc, sgpr in ((False, "vcc_lo", "s8"), (True, "vcc", "s[8:9]")):
            body = (f"  v_cmp_lt_f32 {vcc}, v4, v5\n"
                    f"  v_cndmask_b32 v10, v6, v7, {vcc}\n"
                    f"  v_cmp_lt_f32 {sgpr}, v4, v5\n"
                    f"  v_cndmask_b32 v11, v6, v7, {sgpr}\n")
            with self.subTest(wave64=wave64), tempfile.TemporaryDirectory() as tmp:
                with patch.object(hw_oracle, "target", return_value="gfx1036"):
                    code = hw_oracle.assemble(body, Path(tmp), wave64, **MODES)
                self.assertTrue(code.is_file())


class HsaRunnerTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform.startswith("linux"), "HSA runner is built on Linux")
    def test_invalid_dispatch_sizes_fail_before_hsa_or_file_access(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(hw_oracle, "CACHE", Path(directory)):
            try:
                runner = hw_oracle.oracle()
            except (OSError, subprocess.CalledProcessError, SystemExit) as error:
                self.skipTest(f"HSA runner cannot be built: {error}")
            cases = (
                (["missing.co", "not-an-int", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", "1x", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", "0", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", "1025", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", "-18446744073709551615", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", " -18446744073709551615", "missing.in", "missing.out", "16"], "THREADS"),
                (["missing.co", "1", "missing.in", "missing.out", "not-an-int"], "OUT_DWORDS"),
                (["missing.co", "1", "missing.in", "missing.out", "1x"], "OUT_DWORDS"),
                (["missing.co", "1", "missing.in", "missing.out", "0"], "OUT_DWORDS"),
                (["missing.co", "1", "missing.in", "missing.out", "17"], "OUT_DWORDS"),
                (["missing.co", "1", "missing.in", "missing.out", "-18446744073709551600"], "OUT_DWORDS"),
                (["missing.co", "1", "missing.in", "missing.out", " -18446744073709551600"], "OUT_DWORDS"),
            )
            for arguments, name in cases:
                with self.subTest(arguments=arguments):
                    result = subprocess.run([runner, *arguments], capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                    self.assertIn(f"{name} must be", result.stderr)
                    self.assertNotIn("hsa_", result.stderr)
                    self.assertNotIn("missing.co", result.stderr)
            for threads, out_dwords in (("1", "1"), ("1024", "16")):
                with self.subTest(threads=threads, out_dwords=out_dwords):
                    result = subprocess.run(
                        [runner, "missing.co", threads, "missing.in", "missing.out", out_dwords],
                        capture_output=True, text=True, timeout=10)
                    self.assertNotEqual(result.returncode, 2, result.stdout + result.stderr)
                    self.assertNotIn("must be", result.stderr)


class HipRuntimeTests(unittest.TestCase):
    def test_runtime_defaults_to_hip_on_windows_only(self):
        environment = {key: value for key, value in os.environ.items() if key != "HW_ORACLE_RUNTIME"}
        with patch.dict(os.environ, environment, clear=True):
            self.assertEqual(hw_oracle.runtime(), "hip" if os.name == "nt" else "hsa")
        for selected in hw_oracle.RUNTIMES:
            with patch.dict(os.environ, {"HW_ORACLE_RUNTIME": selected}):
                self.assertEqual(hw_oracle.runtime(), selected)
        with patch.dict(os.environ, {"HW_ORACLE_RUNTIME": "rocm"}), self.assertRaises(ValueError):
            hw_oracle.runtime()

    def test_hip_run_assembles_and_dispatches_in_process(self):
        calls = []

        class Runtime:
            @staticmethod
            def target():
                calls.append(("target",))
                return "gfx1010"

            @staticmethod
            def assemble(source, isa_target, wave64):
                calls.append(("assemble", isa_target, wave64, b"v_mov_b32 v10, v4" in source))
                return b"code"

            @staticmethod
            def dispatch(code, threads, payload, out_dwords, coarse):
                calls.append(("dispatch", code, threads, len(payload), out_dwords, coarse))
                return bytes(threads * out_dwords * 4)

        environment = {key: value for key, value in os.environ.items() if key != "HW_ORACLE_TARGET"}
        for wave64, coarse in ((False, False), (True, True)):
            calls.clear()
            with self.subTest(wave64=wave64), patch.dict(os.environ, {**environment, "HW_ORACLE_RUNTIME": "hip"}, clear=True),                     patch.object(hw_oracle, "hip_runtime", return_value=Runtime),                     patch.object(hw_oracle.subprocess, "run", side_effect=AssertionError("subprocess called")),                     patch.object(hw_oracle, "oracle", side_effect=AssertionError("oracle built")):
                results = hw_oracle.run("  v_mov_b32 v10, v4", [(1, 2, 3, 4)], b"xy", wave64, coarse, **MODES)
            wave = 64 if wave64 else 32
            self.assertEqual(results, [(0,) * 16])
            self.assertIn(("target",), calls)
            self.assertEqual([call for call in calls if call != ("target",)],
                             [("assemble", "gfx1010", wave64, True), ("dispatch", b"code", wave, wave * 16 + 2, 16, coarse)])

    def test_hip_output_must_match_the_padded_dispatch_size(self):
        class Runtime:
            @staticmethod
            def assemble(source, isa_target, wave64):
                return b"code"

            @staticmethod
            def dispatch(code, threads, payload, out_dwords, coarse):
                return bytes(threads * out_dwords * 4 - 4)

        with patch.dict(os.environ, {"HW_ORACLE_RUNTIME": "hip", "HW_ORACLE_TARGET": "gfx1010"}),                 patch.object(hw_oracle, "hip_runtime", return_value=Runtime), self.assertRaises(ValueError):
            hw_oracle.run("  s_nop 0", [(0, 0, 0, 0)], **MODES)

    def test_hip_runtime_loads_the_script_next_to_the_tool(self):
        self.assertEqual(Path(hw_oracle.hip_runtime().__file__), hw_oracle.HERE / "oracle_hip.py")


class VulkanRuntimeTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.runner = self.root / "agc_oracle_runner"
        self.runner.write_bytes(b"runner")
        environment = {key: value for key, value in os.environ.items()
                       if key not in ("HW_ORACLE_VULKAN_RUNNER", "HW_ORACLE_TARGET")}
        environment["HW_ORACLE_RUNTIME"] = "vulkan"
        patcher = patch.dict(os.environ, environment, clear=True)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_runtime_is_selected_only_explicitly(self):
        self.assertIn("vulkan", hw_oracle.RUNTIMES)
        self.assertEqual(hw_oracle.runtime(), "vulkan")
        with patch.dict(os.environ, {"HW_ORACLE_RUNTIME": ""}):
            self.assertNotEqual(hw_oracle.runtime(), "vulkan")

    def test_missing_runner_fails_before_assembly(self):
        for value in (None, "", str(self.root / "missing")):
            with self.subTest(value=value), patch.object(hw_oracle, "assemble", side_effect=AssertionError("assembler called")) as assemble, \
                    patch.object(hw_oracle, "target", side_effect=AssertionError("target lookup")) as target:
                if value is None:
                    os.environ.pop("HW_ORACLE_VULKAN_RUNNER", None)
                else:
                    os.environ["HW_ORACLE_VULKAN_RUNNER"] = value
                with self.assertRaises(SystemExit) as exited:
                    hw_oracle.run("s_nop 0", [(0, 0, 0, 0)], **MODES)
                self.assertIn("HW_ORACLE_VULKAN_RUNNER", str(exited.exception))
                assemble.assert_not_called()
                target.assert_not_called()

    def test_run_dispatches_through_the_runner_with_the_oracle_convention(self):
        os.environ["HW_ORACLE_VULKAN_RUNNER"] = str(self.runner)
        calls = []

        def dispatch(command, **kwargs):
            calls.append((command, kwargs))
            data = Path(command[3]).read_bytes()
            self.assertEqual(data[:16], hw_oracle.struct.pack("<4I", 1, 2, 3, 4))
            self.assertEqual(data[-5:], b"extra")
            Path(command[4]).write_bytes(bytes(int(command[2]) * 64))

        with patch.object(hw_oracle, "assemble", return_value=self.root / "kernel.co"), \
                patch.object(hw_oracle, "oracle", side_effect=AssertionError("oracle built")), \
                patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
            results = hw_oracle.run("s_nop 0", [(1, 2, 3, 4)], b"extra", **MODES)
        self.assertEqual(results, [(0,) * 16])
        self.assertEqual(len(calls), 1)
        command, kwargs = calls[0]
        self.assertEqual([command[0], command[1], command[2], command[5]],
                         [str(self.runner), str(self.root / "kernel.co"), "32", "16"])
        self.assertEqual(Path(command[3]).name, "in.bin")
        self.assertEqual(Path(command[4]).name, "out.bin")
        self.assertTrue(kwargs["check"])
        self.assertIs(kwargs["stdout"], sys.stderr)

    def test_rows_are_padded_to_whole_waves_and_chunked(self):
        os.environ["HW_ORACLE_VULKAN_RUNNER"] = str(self.runner)
        for wave64, expected in ((False, [1024, 32]), (True, [512, 512, 64])):
            sizes = []

            def dispatch(command, **kwargs):
                sizes.append(int(command[2]))
                Path(command[4]).write_bytes(bytes(int(command[2]) * 64))

            with self.subTest(wave64=wave64), patch.object(hw_oracle, "assemble", return_value=self.root / "kernel.co"), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=dispatch):
                results = hw_oracle.run("s_nop 0", [(index, 0, 0, 0) for index in range(1025)], wave64=wave64, **MODES)
            self.assertEqual(sizes, expected)
            self.assertEqual(len(results), 1025)

    def test_output_size_is_checked(self):
        os.environ["HW_ORACLE_VULKAN_RUNNER"] = str(self.runner)

        def dispatch(command, **kwargs):
            Path(command[4]).write_bytes(bytes(int(command[2]) * 64 - 4))

        with patch.object(hw_oracle, "assemble", return_value=self.root / "kernel.co"), \
                patch.object(hw_oracle.subprocess, "run", side_effect=dispatch), \
                self.assertRaisesRegex(ValueError, "Oracle output size"):
            hw_oracle.run("s_nop 0", [(0, 0, 0, 0)], **MODES)

    def test_coarse_is_rejected(self):
        os.environ["HW_ORACLE_VULKAN_RUNNER"] = str(self.runner)
        with patch.object(hw_oracle, "assemble", side_effect=AssertionError("assembler called")), \
                self.assertRaisesRegex(ValueError, "coarse"):
            hw_oracle.run("s_nop 0", [(0, 0, 0, 0)], coarse=True, **MODES)

    def test_cli_reports_rejected_runtime_settings_as_usage_errors(self):
        os.environ["HW_ORACLE_VULKAN_RUNNER"] = str(self.runner)
        body, rows = self.root / "body.s", self.root / "rows.txt"
        body.write_text("s_nop 0", encoding="utf-8")
        rows.write_text("1 2 3 4\n", encoding="utf-8")
        argv = ["hw_oracle.py", str(body), str(rows)]
        argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
        for selected, options, message in (("vulkan", ["--coarse"], "coarse has no meaning for the vulkan runtime"),
                                           ("rocm", [], "HW_ORACLE_RUNTIME must be one of hsa, hip, vulkan")):
            with self.subTest(runtime=selected):
                with patch.dict(os.environ, {"HW_ORACLE_RUNTIME": selected}), patch("sys.argv", argv + options), \
                        patch.object(hw_oracle, "assemble", side_effect=AssertionError("assembler called")), \
                        contextlib.redirect_stdout(io.StringIO()) as output, \
                        contextlib.redirect_stderr(io.StringIO()) as errors, \
                        self.assertRaises(SystemExit) as exited:
                    hw_oracle.main()
                self.assertEqual(exited.exception.code, 2)
                self.assertIn(f"error: {message}", errors.getvalue())
                self.assertEqual(output.getvalue(), "")

    def test_target_needs_override_off_windows_and_probes_hip_on_windows(self):
        with patch.object(hw_oracle.os, "name", "posix"), \
                patch.object(hw_oracle, "hip_runtime", side_effect=AssertionError("HIP probe")), \
                patch.object(hw_oracle, "oracle", side_effect=AssertionError("GPU probe")):
            with self.assertRaises(SystemExit) as exited:
                hw_oracle.target()
            self.assertIn("HW_ORACLE_TARGET", str(exited.exception))
            with patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1036"}):
                self.assertEqual(hw_oracle.target(), "gfx1036")

        class Runtime:
            @staticmethod
            def target():
                return "gfx1010"

        with patch.object(hw_oracle.os, "name", "nt"), patch.object(hw_oracle, "hip_runtime", return_value=Runtime):
            self.assertEqual(hw_oracle.target(), "gfx1010")

    def test_assembly_backend_follows_the_host(self):
        class Runtime:
            @staticmethod
            def assemble(source, isa_target, wave64):
                return b"comgr code"

        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, {"HW_ORACLE_TARGET": "gfx1036"}):
            work = Path(tmp)
            with patch.object(hw_oracle.os, "name", "nt"), patch.object(hw_oracle, "hip_runtime", return_value=Runtime), \
                    patch.object(hw_oracle.subprocess, "run", side_effect=AssertionError("clang called")):
                self.assertEqual(hw_oracle.assemble("s_nop 0", work, False, **MODES).read_bytes(), b"comgr code")
            with patch.object(hw_oracle.os, "name", "posix"), patch.object(hw_oracle, "hip_runtime", side_effect=AssertionError("comgr called")), \
                    patch.object(hw_oracle, "tool", side_effect=lambda name: name), \
                    patch.object(hw_oracle.subprocess, "run") as run:
                hw_oracle.assemble("s_nop 0", work, True, **MODES)
            commands = [call.args[0] for call in run.call_args_list]
            self.assertEqual([command[0] for command in commands], ["clang", "ld.lld"])
            self.assertIn("-mcpu=gfx1036", commands[0])
            self.assertIn("-mwavefrontsize64", commands[0])

    def test_validate_only_does_not_touch_the_runner(self):
        with tempfile.TemporaryDirectory() as directory:
            body, rows = Path(directory) / "body.s", Path(directory) / "rows.txt"
            body.write_text("s_nop 0", encoding="utf-8")
            rows.write_text("1 2 3 4\n", encoding="utf-8")
            argv = ["hw_oracle.py", str(body), str(rows), "--validate-only", "--json"]
            argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            with patch("sys.argv", argv), patch.object(hw_oracle, "vulkan_runner", side_effect=AssertionError("runner lookup")), \
                    patch.object(hw_oracle, "run", side_effect=AssertionError("run")), \
                    patch.object(hw_oracle, "target", side_effect=AssertionError("target lookup")), \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(hw_oracle.main(), 0)
        self.assertTrue(json.loads(output.getvalue())["validation_only"])

    def test_mixed_ieee_and_dx10_clamp_pairs_are_refused_offline(self):
        with tempfile.TemporaryDirectory() as directory:
            body, rows = Path(directory) / "body.s", Path(directory) / "rows.txt"
            body.write_text("s_nop 0", encoding="utf-8")
            rows.write_text("1 2 3 4\n", encoding="utf-8")
            base = {name: str(value) for name, value in MODES.items() if name not in ("ieee", "dx10_clamp")}
            cases = (({"ieee": "none", "dx10_clamp": "1"}, 2), ({"ieee": "0", "dx10_clamp": "none"}, 2),
                     ({"ieee": "none", "dx10_clamp": "none"}, 0), ({"ieee": "0", "dx10_clamp": "1"}, 0))
            for pair, expected in cases:
                options = [part for name, value in {**base, **pair}.items() for part in ["--" + name.replace("_", "-"), value]]
                argv = ["hw_oracle.py", str(body), str(rows), *options, "--validate-only", "--json"]
                with self.subTest(pair=pair), patch("sys.argv", argv), \
                        patch.object(hw_oracle, "run", side_effect=AssertionError("run")), \
                        patch.object(hw_oracle, "target", side_effect=AssertionError("target lookup")), \
                        patch.object(hw_oracle, "vulkan_runner", side_effect=AssertionError("runner lookup")), \
                        contextlib.redirect_stderr(io.StringIO()) as errors, contextlib.redirect_stdout(io.StringIO()) as output:
                    if expected:
                        with self.assertRaises(SystemExit) as exited:
                            hw_oracle.main()
                        self.assertEqual(exited.exception.code, expected)
                        self.assertEqual(output.getvalue(), "")
                        self.assertIn("ieee and dx10_clamp must both be none", errors.getvalue())
                    else:
                        self.assertEqual(hw_oracle.main(), 0)

    def test_json_report_names_the_runtime(self):
        os.environ["HW_ORACLE_TARGET"] = "gfx1036"
        with tempfile.TemporaryDirectory() as directory:
            body, rows = Path(directory) / "body.s", Path(directory) / "rows.txt"
            body.write_text("s_nop 0", encoding="utf-8")
            rows.write_text("1 2 3 4\n", encoding="utf-8")
            argv = ["hw_oracle.py", str(body), str(rows), "--json"]
            argv += [item for name, value in MODES.items() for item in ["--" + name.replace("_", "-"), str(value)]]
            for selected in ("vulkan", "hsa"):
                with self.subTest(runtime=selected), patch.dict(os.environ, {"HW_ORACLE_RUNTIME": selected}), \
                        patch("sys.argv", argv), patch.object(hw_oracle, "run", return_value=[(0,) * 16]), \
                        contextlib.redirect_stdout(io.StringIO()) as output:
                    hw_oracle.main()
                report = json.loads(output.getvalue())
                self.assertEqual(report["runtime"], selected)
                self.assertEqual(report["assembly_target"], "gfx1036")


class HipOracleTests(unittest.TestCase):
    def setUp(self):
        import oracle_hip
        self.oracle_hip = oracle_hip

    def test_library_loader_reports_unsupported_platform_cleanly(self):
        for variable, names in (("HW_ORACLE_HIP", self.oracle_hip.HIP_LIBRARIES),
                                ("HW_ORACLE_COMGR", self.oracle_hip.COMGR_LIBRARIES)):
            with self.subTest(variable=variable), patch.object(self.oracle_hip.ctypes, "WinDLL", None, create=True), \
                    self.assertRaisesRegex(self.oracle_hip.OracleError, "Windows DLL loading is unavailable on this platform"):
                self.oracle_hip.load(variable, names)

    def test_library_loader_preserves_fallback_and_override_selection(self):
        fallback = unittest.mock.MagicMock(side_effect=[OSError("missing first"), object()])
        environment = {key: value for key, value in os.environ.items() if key != "HW_ORACLE_HIP"}
        with patch.object(self.oracle_hip.ctypes, "WinDLL", fallback, create=True), \
                patch.dict(os.environ, environment, clear=True):
            self.oracle_hip.load("HW_ORACLE_HIP", self.oracle_hip.HIP_LIBRARIES)
        self.assertEqual([call.args[0] for call in fallback.call_args_list], list(self.oracle_hip.HIP_LIBRARIES[:2]))

        selected = object()
        override = unittest.mock.MagicMock(return_value=selected)
        with patch.object(self.oracle_hip.ctypes, "WinDLL", override, create=True), \
                patch.dict(os.environ, {"HW_ORACLE_HIP": "custom-hip.dll"}, clear=True):
            self.assertIs(self.oracle_hip.load("HW_ORACLE_HIP", self.oracle_hip.HIP_LIBRARIES), selected)
        override.assert_called_once_with("custom-hip.dll")

    def test_cli_rejects_mixed_or_incomplete_requests(self):
        for argv in ([], ["--target", "code", "32", "in", "out", "16"], ["--wave64", "code", "32", "in", "out", "16"],
                     ["code", "32", "in", "out"], ["code", "0", "in", "out", "16"], ["code", "1025", "in", "out", "16"],
                     ["code", "32", "in", "out", "17"]):
            with self.subTest(argv=argv), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as exit:
                self.oracle_hip.main(argv)
            self.assertEqual(exit.exception.code, 2)

    def test_cli_rejects_noninteger_dispatch_sizes_before_oracle_work(self):
        for index, name in ((1, "THREADS"), (4, "OUT_DWORDS")):
            argv = ["code", "1", "in", "out", "1"]
            argv[index] = "not-an-int"
            with self.subTest(argument=name), patch.object(Path, "read_bytes", side_effect=AssertionError("input read")) as read, \
                    patch.object(self.oracle_hip, "dispatch", side_effect=AssertionError("dispatch called")) as dispatch, \
                    contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as exited:
                self.oracle_hip.main(argv)
            self.assertEqual(exited.exception.code, 2)
            self.assertIn(f"{name} must be an integer", errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())
            read.assert_not_called()
            dispatch.assert_not_called()

    def test_cli_rejects_short_dispatch_input_before_oracle_work(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code, inputs, output = (root / name for name in ("code.co", "input.bin", "output.bin"))
            code.write_bytes(b"code")
            for threads, size in ((1, 0), (1, 15), (2, 31)):
                with self.subTest(threads=threads, size=size):
                    inputs.write_bytes(bytes(size))
                    output.unlink(missing_ok=True)
                    with patch.object(self.oracle_hip, "dispatch", side_effect=AssertionError("dispatch called")) as dispatch, \
                            contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as exited:
                        self.oracle_hip.main([str(code), str(threads), str(inputs), str(output), "1"])
                    self.assertEqual(exited.exception.code, 2)
                    self.assertIn(f"input file must contain at least {threads * 16} bytes", errors.getvalue())
                    self.assertFalse(output.exists())
                    dispatch.assert_not_called()

            for size in (32, 35):
                with self.subTest(threads=2, accepted_size=size):
                    payload = bytes(range(size))
                    inputs.write_bytes(payload)
                    output.unlink(missing_ok=True)
                    with patch.object(self.oracle_hip, "dispatch", return_value=bytes(8)) as dispatch:
                        self.assertEqual(self.oracle_hip.main([str(code), "2", str(inputs), str(output), "1"]), 0)
                    dispatch.assert_called_once_with(b"code", 2, payload, 1, False)
                    self.assertEqual(output.read_bytes(), bytes(8))

    def test_cli_rejects_output_aliases_before_oracle_work(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for alias in ("same", "hardlink"):
                with self.subTest(mode="assemble", alias=alias):
                    source = root / f"source-{alias}.s"
                    source.write_bytes(b"assembly source")
                    output = source
                    if alias == "hardlink":
                        output = root / "assembled-output"
                        os.link(source, output)
                    before = source.read_bytes()
                    with patch.object(self.oracle_hip, "assemble", side_effect=AssertionError("assemble called")), \
                            contextlib.redirect_stderr(io.StringIO()) as error, self.assertRaises(SystemExit) as exited:
                        self.oracle_hip.main(["--assemble", str(source), str(output), "gfx1010"])
                    self.assertEqual(exited.exception.code, 2)
                    self.assertIn("--assemble output must not overwrite the source", error.getvalue())
                    self.assertEqual(source.read_bytes(), before)
                    if alias == "hardlink":
                        output.unlink()

            for input_name in ("code", "input"):
                for alias in ("same", "hardlink"):
                    with self.subTest(mode="dispatch", input=input_name, alias=alias):
                        code = root / f"code-{input_name}-{alias}.co"
                        inputs = root / f"input-{input_name}-{alias}.bin"
                        code.write_bytes(b"code")
                        inputs.write_bytes(b"input evidence")
                        target = code if input_name == "code" else inputs
                        output = target
                        if alias == "hardlink":
                            output = root / "dispatch-output"
                            os.link(target, output)
                        before = (code.read_bytes(), inputs.read_bytes())
                        with patch.object(self.oracle_hip, "dispatch", side_effect=AssertionError("dispatch called")), \
                                contextlib.redirect_stderr(io.StringIO()) as error, self.assertRaises(SystemExit) as exited:
                            self.oracle_hip.main([str(code), "1", str(inputs), str(output), "1"])
                        self.assertEqual(exited.exception.code, 2)
                        self.assertIn("dispatch output must not overwrite an input file", error.getvalue())
                        self.assertEqual((code.read_bytes(), inputs.read_bytes()), before)
                        if alias == "hardlink":
                            output.unlink()

    def test_case_distinct_existing_paths_use_filesystem_identity(self):
        source = Path("kernel.s")
        output = Path("KERNEL.S")
        self.assertEqual(source, output) if os.name == "nt" else self.assertNotEqual(source, output)
        with patch.object(Path, "read_bytes", return_value=b"source"), \
                patch.object(Path, "exists", return_value=True), \
                patch.object(Path, "samefile", return_value=False) as samefile, \
                patch.object(Path, "write_bytes") as write, \
                patch.object(self.oracle_hip, "assemble", return_value=b"assembled"):
            self.assertEqual(self.oracle_hip.main(["--assemble", str(source), str(output), "gfx1010"]), 0)
        samefile.assert_called_once_with(output)
        write.assert_called_once_with(b"assembled")

    def test_comgr_step_tries_each_action_until_one_produces_output(self):
        library = unittest.mock.MagicMock()
        for name in ("amd_comgr_create_action_info", "amd_comgr_create_data_set", "amd_comgr_action_info_set_isa_name",
                     "amd_comgr_action_info_set_logging", "amd_comgr_action_info_set_option_list"):
            getattr(library, name).return_value = 0
        outputs = {0x8: [], 0xA: [b"object"]}
        actions = []
        library.amd_comgr_do_action.side_effect = lambda action, *args: actions.append(action) or (0 if action == 0xA else 1)

        def data_bytes(data_set, kind):
            return [b"log"] if kind == self.oracle_hip.DATA_LOG else outputs[actions[-1]]

        isa = "amdgcn-amd-amdhsa--gfx1010"
        with patch.object(self.oracle_hip, "comgr", return_value=library), patch.object(self.oracle_hip, "data_bytes", side_effect=data_bytes):
            self.assertEqual(self.oracle_hip.comgr_step((0x8, 0xA), isa, [b"-mwavefrontsize64"], self.oracle_hip.Handle(),
                                                        self.oracle_hip.DATA_RELOCATABLE), b"object")
            self.assertEqual(actions, [0x8, 0xA])
            outputs[0xA] = []
            with self.assertRaises(self.oracle_hip.OracleError) as error:
                self.oracle_hip.comgr_step((0x8, 0xA), isa, [], self.oracle_hip.Handle(), self.oracle_hip.DATA_RELOCATABLE)
        self.assertIn("action 0x8 status 1: log", str(error.exception))
        self.assertIn("action 0xa status 0: log", str(error.exception))

    def test_comgr_data_is_released_when_reading_it_fails(self):
        for failure in ("size", "payload"):
            library = unittest.mock.MagicMock()
            library.amd_comgr_action_data_count.side_effect = lambda _set, _kind, count: setattr(count._obj, "value", 1) or 0

            def get_data(_set, _kind, _index, data):
                data._obj.value = 0x1234
                return 0

            def read_data(_data, size, buffer):
                if buffer is None:
                    size._obj.value = 4
                    return 91 if failure == "size" else 0
                return 92

            library.amd_comgr_action_data_get_data.side_effect = get_data
            library.amd_comgr_get_data.side_effect = read_data
            with self.subTest(failure=failure), patch.object(self.oracle_hip, "comgr", return_value=library), \
                    self.assertRaises(self.oracle_hip.OracleError):
                self.oracle_hip.data_bytes(self.oracle_hip.Handle(1), self.oracle_hip.DATA_RELOCATABLE)
            library.amd_comgr_release_data.assert_called_once()

    def test_comgr_input_data_is_released_when_populating_it_fails(self):
        for failed_call in ("amd_comgr_set_data", "amd_comgr_set_data_name", "amd_comgr_create_data_set"):
            library = unittest.mock.MagicMock()
            for name in ("amd_comgr_set_data", "amd_comgr_set_data_name", "amd_comgr_create_data_set"):
                getattr(library, name).return_value = 0

            def create_data(_kind, data):
                data._obj.value = 0x1234
                return 0

            library.amd_comgr_create_data.side_effect = create_data
            getattr(library, failed_call).return_value = 92
            with self.subTest(failed_call=failed_call), patch.object(self.oracle_hip, "comgr", return_value=library), \
                    self.assertRaises(self.oracle_hip.OracleError):
                self.oracle_hip.data_set(self.oracle_hip.DATA_SOURCE, b"k.s", b"source")
            library.amd_comgr_release_data.assert_called_once()
            library.amd_comgr_destroy_data_set.assert_not_called()

    def test_comgr_data_set_is_destroyed_when_adding_data_fails(self):
        library = unittest.mock.MagicMock()
        for name in ("amd_comgr_create_data", "amd_comgr_set_data", "amd_comgr_set_data_name", "amd_comgr_create_data_set"):
            getattr(library, name).return_value = 0
        library.amd_comgr_data_set_add.return_value = 93
        with patch.object(self.oracle_hip, "comgr", return_value=library), self.assertRaises(self.oracle_hip.OracleError):
            self.oracle_hip.data_set(self.oracle_hip.DATA_SOURCE, b"k.s", b"source")
        library.amd_comgr_release_data.assert_called_once()
        library.amd_comgr_destroy_data_set.assert_called_once()

    def test_comgr_step_destroys_output_set_when_reading_output_fails(self):
        library = unittest.mock.MagicMock()
        for name in ("amd_comgr_create_action_info", "amd_comgr_action_info_set_isa_name", "amd_comgr_action_info_set_logging",
                     "amd_comgr_create_data_set"):
            getattr(library, name).return_value = 0
        library.amd_comgr_do_action.return_value = 0
        with patch.object(self.oracle_hip, "comgr", return_value=library), \
                patch.object(self.oracle_hip, "data_bytes", side_effect=self.oracle_hip.OracleError("read output failed")), \
                self.assertRaises(self.oracle_hip.OracleError):
            self.oracle_hip.comgr_step((0x8,), "amdgcn-amd-amdhsa--gfx1010", [], self.oracle_hip.Handle(1),
                                       self.oracle_hip.DATA_RELOCATABLE)
        library.amd_comgr_destroy_data_set.assert_called_once()
        library.amd_comgr_destroy_action_info.assert_called_once()

    def test_comgr_data_is_released_once_after_successful_reads(self):
        library = unittest.mock.MagicMock()
        payloads = {0x11: b"first", 0x12: b"second!"}
        library.amd_comgr_action_data_count.side_effect = \
            lambda _set, _kind, count: setattr(count._obj, "value", 2) or 0
        library.amd_comgr_action_data_get_data.side_effect = \
            lambda _set, _kind, index, data: setattr(data._obj, "value", 0x11 + index) or 0

        def read_data(data, size, buffer):
            payload = payloads[data.value]
            size._obj.value = len(payload)
            if buffer is not None:
                self.oracle_hip.ctypes.memmove(buffer, payload, len(payload))
            return 0

        library.amd_comgr_get_data.side_effect = read_data
        with patch.object(self.oracle_hip, "comgr", return_value=library):
            chunks = self.oracle_hip.data_bytes(self.oracle_hip.Handle(1), self.oracle_hip.DATA_RELOCATABLE)
        self.assertEqual(chunks, [b"first", b"second!"])
        self.assertEqual([call.args[0].value for call in library.amd_comgr_release_data.call_args_list], [0x11, 0x12])

    def test_comgr_data_set_success_transfers_ownership_and_releases_input(self):
        library = unittest.mock.MagicMock()
        library.amd_comgr_create_data.side_effect = lambda _kind, data: setattr(data._obj, "value", 0x21) or 0
        library.amd_comgr_create_data_set.side_effect = lambda data_set: setattr(data_set._obj, "value", 0x22) or 0
        for name in ("amd_comgr_set_data", "amd_comgr_set_data_name", "amd_comgr_data_set_add"):
            getattr(library, name).return_value = 0
        with patch.object(self.oracle_hip, "comgr", return_value=library):
            result = self.oracle_hip.data_set(self.oracle_hip.DATA_SOURCE, b"k.s", b"source")
        self.assertEqual(result.value, 0x22)
        self.assertEqual([call.args[0].value for call in library.amd_comgr_release_data.call_args_list], [0x21])
        library.amd_comgr_destroy_data_set.assert_not_called()

    def test_comgr_step_destroys_created_output_set_on_success(self):
        library = unittest.mock.MagicMock()
        for name in ("amd_comgr_create_action_info", "amd_comgr_action_info_set_isa_name", "amd_comgr_action_info_set_logging",
                     "amd_comgr_create_data_set"):
            getattr(library, name).return_value = 0
        library.amd_comgr_do_action.return_value = 0
        with patch.object(self.oracle_hip, "comgr", return_value=library), \
                patch.object(self.oracle_hip, "data_bytes", return_value=[b"object"]):
            self.assertEqual(self.oracle_hip.comgr_step((0x8,), "amdgcn-amd-amdhsa--gfx1010", [], self.oracle_hip.Handle(1),
                                                        self.oracle_hip.DATA_RELOCATABLE), b"object")
        library.amd_comgr_destroy_data_set.assert_called_once()
        library.amd_comgr_destroy_action_info.assert_called_once()

    def test_comgr_step_does_not_destroy_output_set_when_creation_fails(self):
        library = unittest.mock.MagicMock()
        for name in ("amd_comgr_create_action_info", "amd_comgr_action_info_set_isa_name", "amd_comgr_action_info_set_logging"):
            getattr(library, name).return_value = 0
        library.amd_comgr_create_data_set.return_value = 94
        with patch.object(self.oracle_hip, "comgr", return_value=library), self.assertRaises(self.oracle_hip.OracleError):
            self.oracle_hip.comgr_step((0x8,), "amdgcn-amd-amdhsa--gfx1010", [], self.oracle_hip.Handle(1),
                                       self.oracle_hip.DATA_RELOCATABLE)
        library.amd_comgr_destroy_data_set.assert_not_called()
        library.amd_comgr_destroy_action_info.assert_called_once()

    def test_device_selection_follows_rocr_visible_devices(self):
        library = unittest.mock.MagicMock()
        library.hipInit.return_value = 0

        def count(pointer):
            pointer._obj.value = 1
            return 0

        library.hipGetDeviceCount.side_effect = count
        base = {key: value for key, value in os.environ.items() if key not in ("ROCR_VISIBLE_DEVICES", "HIP_VISIBLE_DEVICES")}
        for environment, expected in (({"ROCR_VISIBLE_DEVICES": "1"}, "1"), ({"ROCR_VISIBLE_DEVICES": "1", "HIP_VISIBLE_DEVICES": "0"}, "0")):
            self.oracle_hip.hip.cache_clear()
            with self.subTest(environment=environment), patch.dict(os.environ, {**base, **environment}, clear=True), \
                    patch.object(self.oracle_hip, "load", return_value=library):
                self.oracle_hip.hip()
                self.assertEqual(os.environ["HIP_VISIBLE_DEVICES"], expected)
        self.oracle_hip.hip.cache_clear()

    def driver_targets(self):
        library = self.oracle_hip.comgr()
        count = ctypes.c_size_t()
        self.oracle_hip.check(library.amd_comgr_get_isa_count(ctypes.byref(count)), "amd_comgr_get_isa_count")
        targets = set()
        for index in range(count.value):
            name = ctypes.c_char_p()
            self.oracle_hip.check(library.amd_comgr_get_isa_name(ctypes.c_size_t(index), ctypes.byref(name)), "amd_comgr_get_isa_name")
            targets.add(name.value.decode("ascii").removeprefix("amdgcn-amd-amdhsa--"))
        return targets

    def test_assembles_both_wave_sizes_with_the_driver_comgr(self):
        if os.name != "nt":
            self.skipTest("comgr from AMD's Windows driver")
        try:
            self.oracle_hip.comgr()
        except self.oracle_hip.OracleError as error:
            self.skipTest(str(error))
        targets = self.driver_targets()
        self.assertIn("gfx1010", targets)
        for assembly_target, modes in (("gfx1010", MODES), ("gfx1201", MODES | {"ieee": None, "dx10_clamp": None})):
            for wave64, mask in ((False, "s8"), (True, "s[8:9]")):
                body = f"  v_cmp_lt_f32 {mask}, v4, v5\n  v_cndmask_b32 v10, v6, v7, {mask}\n"
                with tempfile.TemporaryDirectory() as tmp, patch.object(hw_oracle, "target", return_value=assembly_target), \
                        patch.object(hw_oracle, "runtime", return_value="hsa"), patch.object(hw_oracle.subprocess, "run"), \
                        patch.object(hw_oracle, "tool", return_value="clang"):
                    hw_oracle.assemble(body, Path(tmp), wave64, **modes)
                    text = (Path(tmp) / "k.s").read_text()
                with self.subTest(target=assembly_target, wave64=wave64):
                    if assembly_target not in targets:
                        self.skipTest(f"the driver's comgr has no {assembly_target} target")
                    self.assertEqual(self.oracle_hip.assemble(text.encode(), assembly_target, wave64)[:4], b"\x7fELF")


if __name__ == "__main__":
    unittest.main()
