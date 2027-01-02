import copy
import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

try:
    import probe_catalog
except ModuleNotFoundError as error:
    if error.name != "probe_catalog":
        raise
    probe_catalog = None


def require_probe_catalog(test):
    test.assertIsNotNone(probe_catalog, "probe_catalog.py is required by these regression tests")


class CatalogLoadingTests(unittest.TestCase):
    def setUp(self):
        require_probe_catalog(self)
        self.catalog, self.digest = probe_catalog.read_catalog()

    def test_catalog_has_unique_curated_probes_and_a_content_digest(self):
        identifiers = [probe["id"] for probe in self.catalog["probes"]]
        self.assertEqual(len(identifiers), len(set(identifiers)))
        self.assertEqual(len(self.digest), 64)
        self.assertTrue(all(len(probe["rows"]) > 0 for probe in self.catalog["probes"]))

    def test_hexadecimal_and_decimal_words_are_normalized(self):
        probe = self.catalog["probes"][0]
        self.assertEqual(probe["rows"][0]["input"], [0, 0, 0, 0])
        self.assertEqual(probe["rows"][3]["input"], [0x7f7fffff, 0x7f7fffff, 0, 0])

    def test_extra_words_are_validated_and_normalized_for_the_digest(self):
        original = self.catalog["probes"][0]
        empty = probe_catalog.validate_probe({**original, "extra_words": []}, 1)
        self.assertEqual(probe_catalog.probe_digest(empty), probe_catalog.probe_digest(original))
        hexadecimal = probe_catalog.validate_probe({**original, "extra_words": ["0x12345678", "9"]}, 1)
        integers = probe_catalog.validate_probe({**original, "extra_words": [0x12345678, 9]}, 1)
        self.assertEqual(hexadecimal["extra_words"], [0x12345678, 9])
        self.assertEqual(probe_catalog.probe_digest(hexadecimal), probe_catalog.probe_digest(integers))
        self.assertNotEqual(probe_catalog.probe_digest(integers), probe_catalog.probe_digest(original))
        for invalid in ("9", None, [True], [-1], [0x100000000]):
            with self.subTest(invalid=invalid), self.assertRaisesRegex(ValueError, "extra_words"):
                probe_catalog.validate_probe({**original, "extra_words": invalid}, 1)

    def test_zero_padded_decimal_words_match_integers_in_probe_catalogs(self):
        original = self.catalog["probes"][0]
        padded = probe_catalog.validate_probe({**original, "extra_words": ["008", "010", "0x0a"]}, 1)
        integers = probe_catalog.validate_probe({**original, "extra_words": [8, 10, 10]}, 1)
        self.assertEqual(padded["extra_words"], [8, 10, 10])
        self.assertEqual(probe_catalog.probe_digest(padded), probe_catalog.probe_digest(integers))
        with self.assertRaisesRegex(ValueError, "extra_words"):
            probe_catalog.validate_probe({**original, "extra_words": ["04294967296"]}, 1)

    def test_catalog_reader_reports_invalid_json_and_missing_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            path.write_text("{", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "cannot read probe catalog"):
                probe_catalog.read_catalog(path)
            with self.assertRaisesRegex(ValueError, "cannot read probe catalog"):
                probe_catalog.read_catalog(path.with_name("missing"))

    def test_catalog_rejects_unsupported_versions_and_duplicate_probe_ids(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            unsupported = copy.deepcopy(self.catalog)
            unsupported["schema_version"] = 2
            path.write_text(json.dumps(unsupported), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unsupported schema_version"):
                probe_catalog.read_catalog(path)
            duplicate = copy.deepcopy(self.catalog)
            duplicate["probes"].append(copy.deepcopy(duplicate["probes"][0]))
            path.write_text(json.dumps(duplicate), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "duplicate probe id"):
                probe_catalog.read_catalog(path)

    def test_probe_ids_and_catalog_shape_are_restricted(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            for invalid in ([], {"schema_version": 1, "probes": []},
                            {"schema_version": 1, "probes": self.catalog["probes"], "extra": True}):
                with self.subTest(invalid=type(invalid).__name__):
                    path.write_text(json.dumps(invalid), encoding="utf-8")
                    with self.assertRaises(ValueError):
                        probe_catalog.read_catalog(path)
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["id"] = "not/a/path"
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "id must contain lowercase"):
                probe_catalog.read_catalog(path)

    def test_instruction_body_must_contain_the_declared_form(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["body"] = "v_sub_f32 v10, v4, v5"
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "exactly one uncommented declared instruction"):
                probe_catalog.read_catalog(path)
            malformed["probes"][0]["instruction"] = "bad mnemonic"
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "instruction must be an assembly mnemonic"):
                probe_catalog.read_catalog(path)

    def test_probe_body_accepts_explicit_support_instructions_but_not_terminators_or_expected_results(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            sequence = copy.deepcopy(self.catalog)
            sequence["probes"][0]["body"] = (
                "v_mov_b32 v9, v4\n.Lprobe_loop:\nv_add_f32 v10, v4, v5\n"
                "s_waitcnt vmcnt(0)\ns_cbranch_scc1 .Lprobe_loop"
            )
            path.write_text(json.dumps(sequence), encoding="utf-8")
            loaded, _ = probe_catalog.read_catalog(path)
            self.assertEqual(loaded["probes"][0]["body"], sequence["probes"][0]["body"])
            for suffix in (
                "\ns_endpgm", "\n.Lsecond:\nv_add_f32 v11, v4, v5", "\n# comment",
                "\n.Lbad: v_add_f32 v11, v4, v5", "\nprobe:", "\n.long 0",
            ):
                with self.subTest(suffix=suffix):
                    malformed = copy.deepcopy(self.catalog)
                    malformed["probes"][0]["body"] += suffix
                    path.write_text(json.dumps(malformed), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, "exactly one uncommented declared instruction"):
                        probe_catalog.read_catalog(path)
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["expected"] = [0]
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unknown expected"):
                probe_catalog.read_catalog(path)

    def test_probe_rows_reject_duplicate_names_and_non_four_word_inputs(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["rows"][1]["name"] = malformed["probes"][0]["rows"][0]["name"]
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "duplicate row name"):
                probe_catalog.read_catalog(path)
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["rows"][0]["input"] = [0, 1, 2]
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "four dwords"):
                probe_catalog.read_catalog(path)

    def test_probe_rows_reject_boolean_negative_and_overflow_words(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            for value, message in ((True, "unsigned 32-bit integer or numeric string"),
                                   (-1, "unsigned 32-bit integer"),
                                   (0x100000000, "unsigned 32-bit integer"),
                                   (1.5, "unsigned 32-bit integer or numeric string")):
                with self.subTest(value=value):
                    malformed = copy.deepcopy(self.catalog)
                    malformed["probes"][0]["rows"][0]["input"][0] = value
                    path.write_text(json.dumps(malformed), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, message):
                        probe_catalog.read_catalog(path)

    def test_probe_word_strings_accept_only_decimal_or_hexadecimal(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            for value in ("0b101", "0o17", "+1", "-1", "0x", ""):
                with self.subTest(value=value):
                    malformed = copy.deepcopy(self.catalog)
                    malformed["probes"][0]["rows"][0]["input"][0] = value
                    path.write_text(json.dumps(malformed), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, "numeric string"):
                        probe_catalog.read_catalog(path)

    def test_probe_modes_and_dimensions_are_checked_before_execution(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "catalog"
            cases = (
                ("wave_size", 16, "wave_size must be 32 or 64"),
                ("output_registers", 0, "output_registers must be from 1 to 16"),
                ("lds_bytes", 65537, "lds_bytes must be from 0"),
                ("memory", "shared", "memory must be fine or coarse"),
            )
            for field, value, message in cases:
                with self.subTest(field=field):
                    malformed = copy.deepcopy(self.catalog)
                    malformed["probes"][0][field] = value
                    path.write_text(json.dumps(malformed), encoding="utf-8")
                    with self.assertRaisesRegex(ValueError, message):
                        probe_catalog.read_catalog(path)
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["floating_point_modes"]["ieee"] = True
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "mode ieee must be"):
                probe_catalog.read_catalog(path)
            malformed = copy.deepcopy(self.catalog)
            malformed["probes"][0]["default"] = 1
            path.write_text(json.dumps(malformed), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "default must be boolean"):
                probe_catalog.read_catalog(path)


class ProbeGenerationTests(unittest.TestCase):
    def setUp(self):
        require_probe_catalog(self)
        self.catalog, self.digest = probe_catalog.read_catalog()

    def test_generation_writes_assembly_rows_and_catalog_metadata(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            generated = probe_catalog.generate([probe], self.digest, Path(temporary) / "generated")
            case = generated[0]
            self.assertEqual(case.name, probe["id"])
            self.assertEqual((case / "body.s").read_text(encoding="utf-8"), probe["body"] + "\n")
            rows = (case / "rows.txt").read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(rows), len(probe["rows"]))
            self.assertEqual(rows[0], "0x00000000 0x00000000 0x00000000 0x00000000")
            metadata = json.loads((case / "probe.json").read_text(encoding="utf-8"))
            self.assertEqual(metadata["catalog_sha256"], self.digest)
            self.assertEqual(metadata["probe_sha256"], probe_catalog.probe_digest(probe))
            self.assertEqual(metadata["rows"], probe["rows"])
            self.assertNotIn("extra_words", metadata)
            self.assertFalse((case / "extra.bin").exists())

    def test_generation_writes_little_endian_extra_words(self):
        probe = {**self.catalog["probes"][0], "extra_words": [0x12345678, 0, 0xffffffff]}
        with tempfile.TemporaryDirectory() as temporary:
            case = probe_catalog.generate([probe], self.digest, temporary)[0]
            metadata = json.loads((case / "probe.json").read_text(encoding="utf-8"))
            self.assertEqual(metadata["extra_words"], probe["extra_words"])
            self.assertEqual((case / "extra.bin").read_bytes(), bytes.fromhex("78563412 00000000 ffffffff"))

    def test_every_curated_input_bundle_passes_the_existing_oracle_validator(self):
        with tempfile.TemporaryDirectory() as temporary:
            for probe in self.catalog["probes"]:
                with self.subTest(probe=probe["id"]):
                    case = probe_catalog.generate([probe], self.digest, Path(temporary) / probe["id"])[0]
                    argv = ["hw_oracle.py", str(case / "body.s"), str(case / "rows.txt"),
                            "--validate-only", "--json", "--outs", str(probe["output_registers"])]
                    argv.extend(argument for name, value in probe["floating_point_modes"].items()
                                for argument in ("--" + name.replace("_", "-"), str(value)))
                    if probe["wave_size"] == 64:
                        argv.append("--wave64")
                    if probe["memory"] == "coarse":
                        argv.append("--coarse")
                    argv.extend(("--lds", str(probe["lds_bytes"])))
                    payload = case / "extra.bin"
                    if payload.exists():
                        argv.extend(("--extra", str(payload)))
                    output = io.StringIO()
                    with patch.object(sys, "argv", argv), contextlib.redirect_stdout(output):
                        self.assertEqual(probe_catalog.hw_oracle.main(), 0)
                    report = json.loads(output.getvalue())
                    self.assertEqual(report["rows"], len(probe["rows"]))
                    self.assertEqual(report["wave_size"], probe["wave_size"])
                    self.assertEqual(report["extra_bytes"], 4 * len(probe.get("extra_words", [])))

    def test_selection_rejects_unknown_and_repeated_probe_ids(self):
        with self.assertRaisesRegex(ValueError, "unknown probe id"):
            probe_catalog.select_probes(self.catalog["probes"], ["missing-probe"])
        identifier = self.catalog["probes"][0]["id"]
        with self.assertRaisesRegex(ValueError, "selected more than once"):
            probe_catalog.select_probes(self.catalog["probes"], [identifier, identifier])

    def test_target_specific_probes_require_explicit_selection(self):
        probe = next(item for item in self.catalog["probes"] if item["id"] == "ds-write-src2-b64-unaligned-positive")
        self.assertFalse(probe["default"])
        self.assertNotIn(probe, probe_catalog.select_probes(self.catalog["probes"], None))
        self.assertEqual(probe_catalog.select_probes(self.catalog["probes"], [probe["id"]]), [probe])

    def test_generation_does_not_replace_existing_case_directories(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "generated"
            case = output / probe["id"]
            case.mkdir(parents=True)
            marker = case / "keep.txt"
            marker.write_text("existing", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "refusing to replace generated probe directories"):
                probe_catalog.generate([probe], self.digest, output)
            self.assertEqual(marker.read_text(encoding="utf-8"), "existing")

    def test_failed_promotion_removes_already_promoted_cases(self):
        probes = self.catalog["probes"][:2]
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "generated"
            destinations = [output / probe["id"] for probe in probes]
            original_replace = os.replace
            calls = []

            def replace(source, destination):
                calls.append(destination)
                if len(calls) == 2:
                    raise OSError("second promotion failed")
                return original_replace(source, destination)

            with patch.object(probe_catalog.os, "replace", replace), self.assertRaisesRegex(OSError, "second promotion failed"):
                probe_catalog.generate(probes, self.digest, output)
            self.assertEqual([path.exists() for path in destinations], [False, False])
            self.assertEqual([path for path in output.iterdir() if path.name.startswith(".probe-catalog-")], [])
            generated = probe_catalog.generate(probes, self.digest, output)
            self.assertEqual(generated, destinations)
            self.assertTrue(all((path / "probe.json").is_file() for path in destinations))

    def locked_replace(self, failures):
        original_replace = os.replace
        calls = []

        def replace(source, destination):
            calls.append(destination)
            if len(calls) <= failures:
                raise PermissionError(13, "Access is denied", str(source))
            return original_replace(source, destination)

        return replace, calls

    def test_promotion_retries_a_directory_held_open_on_windows(self):
        probe = self.catalog["probes"][0]
        replace, calls = self.locked_replace(2)
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "generated"
            with patch.object(probe_catalog, "RETRY_LOCKED_REPLACE", True), \
                    patch.object(probe_catalog.os, "replace", replace), \
                    patch.object(probe_catalog.time, "sleep") as sleep:
                generated = probe_catalog.generate([probe], self.digest, output)
            self.assertEqual(generated, [output / probe["id"]])
            self.assertTrue((output / probe["id"] / "probe.json").is_file())
            self.assertEqual(len(calls), 3)
            self.assertEqual([call.args[0] for call in sleep.call_args_list], list(probe_catalog.LOCKED_REPLACE_DELAYS[:2]))

    def test_promotion_gives_up_on_a_directory_that_stays_locked(self):
        probe = self.catalog["probes"][0]
        replace, calls = self.locked_replace(len(probe_catalog.LOCKED_REPLACE_DELAYS) + 1)
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "generated"
            with patch.object(probe_catalog, "RETRY_LOCKED_REPLACE", True), \
                    patch.object(probe_catalog.os, "replace", replace), \
                    patch.object(probe_catalog.time, "sleep"), \
                    self.assertRaises(PermissionError):
                probe_catalog.generate([probe], self.digest, output)
            self.assertEqual(len(calls), len(probe_catalog.LOCKED_REPLACE_DELAYS) + 1)
            self.assertEqual(list(output.iterdir()), [])

    def test_locked_replace_is_not_retried_off_windows(self):
        replace, calls = self.locked_replace(1)
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "report.json"
            with patch.object(probe_catalog, "RETRY_LOCKED_REPLACE", False), \
                    patch.object(probe_catalog.os, "replace", replace), \
                    patch.object(probe_catalog.time, "sleep") as sleep, \
                    self.assertRaises(PermissionError):
                probe_catalog.write_atomic(path, "{}\n")
            self.assertEqual(len(calls), 1)
            sleep.assert_not_called()
            self.assertEqual(list(Path(temporary).iterdir()), [])


class ProbeRunTests(unittest.TestCase):
    def setUp(self):
        require_probe_catalog(self)
        self.catalog, self.digest = probe_catalog.read_catalog()

    def test_run_saves_results_with_oracle_settings_and_device_label(self):
        probe = self.catalog["probes"][0]
        outputs = [(index,) * 16 for index in range(len(probe["rows"]))]
        with tempfile.TemporaryDirectory() as temporary:
            with patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                    patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1036"), \
                    patch.object(probe_catalog.hw_oracle, "run", return_value=outputs) as run:
                paths = probe_catalog.run_probes([probe], self.digest, temporary, "rx-6750-xt")
            run.assert_called_once_with(
                probe["body"], [tuple(row["input"]) for row in probe["rows"]],
                extra=b"", wave64=False, coarse=False, **probe["floating_point_modes"], lds=4096,
            )
            report = probe_catalog.compare_results.read_report(paths[0])
            self.assertEqual(report["probe_id"], probe["id"])
            self.assertEqual(report["device_label"], "rx-6750-xt")
            self.assertEqual(report["assembly_target"], "gfx1036")
            self.assertEqual(report["rows"][0]["output"], [0])

    def test_gfx12_runs_and_checks_the_effective_probe(self):
        probe = next(p for p in self.catalog["probes"] if p["id"] == "v-add-f16-round-up")
        original = copy.deepcopy(probe)
        outputs = [(0,) * 16 for _ in probe["rows"]]
        with tempfile.TemporaryDirectory() as temporary, patch.object(
                probe_catalog.hw_oracle, "run", return_value=outputs) as run:
            path, = probe_catalog.run_probes([probe], self.digest, temporary, "gpu",
                                            runtime_name="hsa", assembly_target="gfx1201")
            report = probe_catalog.compare_results.read_report(path)
            self.assertEqual(run.call_args.args[0], "v_add_f16 v10.l, v4.l, v5.l")
            self.assertEqual(report["body"], run.call_args.args[0])
            modes = dict(original["floating_point_modes"], ieee=None, dx10_clamp=None)
            self.assertEqual(report["floating_point_modes"], modes)
            for name, value in modes.items():
                self.assertEqual(run.call_args.kwargs[name], value)
            self.assertEqual(probe, original)
            self.assertEqual(probe_catalog.read_measurement(path, probe, "gpu", gfx12=True), ("measured", ""))
            changed = dict(probe, gfx12_body=probe["body"])
            self.assertEqual(probe_catalog.read_measurement(path, changed, "gpu")[0], "stale")
            self.assertEqual(probe_catalog.probe_digest(probe), probe_catalog.probe_digest(changed))

    def test_gfx12_rejects_unavailable_or_invalid_bodies_before_dispatch(self):
        probe = self.catalog["probes"][0]
        with self.assertRaisesRegex(ValueError, "gfx12 body"):
            probe_catalog.validate_probe(dict(probe, gfx12_body="s_endpgm"), 1)
        unavailable = next(p for p in self.catalog["probes"] if p["id"] == "v-add-f32-ieee-disabled")
        with tempfile.TemporaryDirectory() as temporary, patch.object(probe_catalog.hw_oracle, "run") as run:
            with self.assertRaisesRegex(ValueError, "no gfx12 body"):
                probe_catalog.run_probes([probe, unavailable], self.digest, temporary, "gpu",
                                         runtime_name="hsa", assembly_target="gfx1201")
            run.assert_not_called()

    def test_run_and_coverage_track_the_dispatched_extra_payload(self):
        probe = {**self.catalog["probes"][0], "extra_words": [0x12345678, 9]}
        payload = bytes.fromhex("78563412 09000000")
        outputs = [(0,) * 16 for _ in probe["rows"]]
        with tempfile.TemporaryDirectory() as temporary, \
                patch.object(probe_catalog.hw_oracle, "run", return_value=outputs) as run:
            path, = probe_catalog.run_probes([probe], self.digest, temporary, "gpu",
                                            runtime_name="hip", assembly_target="gfx1010")
            self.assertEqual(run.call_args.kwargs["extra"], payload)
            report = probe_catalog.compare_results.read_report(path)
            self.assertEqual(report["extra_bytes"], len(payload))
            self.assertEqual(report["extra_sha256"], hashlib.sha256(payload).hexdigest())
            self.assertEqual(probe_catalog.read_measurement(path, probe, "gpu"), ("measured", ""))
            changed = {**probe, "extra_words": [0x12345678, 10]}
            self.assertEqual(probe_catalog.read_measurement(path, changed, "gpu")[0], "stale")
            for field, value in (("extra_bytes", 4), ("extra_sha256", "0" * 64)):
                with self.subTest(field=field):
                    path.write_text(json.dumps({**report, field: value}), encoding="utf-8")
                    self.assertEqual(probe_catalog.read_measurement(path, probe, "gpu"),
                                     ("invalid", f"{field} differs from the curated probe"))

    def test_run_rejects_existing_measurements_instead_of_overwriting(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            destination = Path(temporary) / "rx-6750-xt" / f"{probe['id']}.json"
            destination.parent.mkdir()
            destination.write_text("keep", encoding="utf-8")
            with patch.object(probe_catalog.hw_oracle, "run") as run:
                with self.assertRaisesRegex(ValueError, "refusing to replace existing measurement"):
                    probe_catalog.run_probes([probe], self.digest, temporary, "rx-6750-xt")
                run.assert_not_called()

    def test_run_later_incomplete_gpu_output_does_not_write_earlier_reports(self):
        probes = self.catalog["probes"][:2]
        first_outputs = [(index,) * 16 for index in range(len(probes[0]["rows"]))]
        with tempfile.TemporaryDirectory() as temporary:
            with patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                    patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1036"), \
                    patch.object(probe_catalog.hw_oracle, "run", side_effect=[first_outputs, []]):
                with self.assertRaisesRegex(ValueError, "incomplete result"):
                    probe_catalog.run_probes(probes, self.digest, temporary, "rx-6750-xt")
            self.assertEqual(list((Path(temporary) / "rx-6750-xt").glob("*.json")), [])

    def test_run_rejects_incomplete_gpu_output_without_writing_a_report(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            with patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                    patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1036"), \
                    patch.object(probe_catalog.hw_oracle, "run", return_value=[]):
                with self.assertRaisesRegex(ValueError, "incomplete result"):
                    probe_catalog.run_probes([probe], self.digest, temporary, "rx-6750-xt")
            self.assertEqual(list((Path(temporary) / "rx-6750-xt").glob("*.json")), [])

    def test_run_rejects_non_dword_gpu_results_without_writing_a_report(self):
        probe = self.catalog["probes"][0]
        outputs = [(-1,) * 16 for _ in probe["rows"]]
        with tempfile.TemporaryDirectory() as temporary:
            with patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                    patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1036"), \
                    patch.object(probe_catalog.hw_oracle, "run", return_value=outputs):
                with self.assertRaisesRegex(ValueError, "non-dword result"):
                    probe_catalog.run_probes([probe], self.digest, temporary, "rx-6750-xt")
            self.assertEqual(list((Path(temporary) / "rx-6750-xt").glob("*.json")), [])

    def test_run_rejects_unsafe_device_labels_before_creating_paths(self):
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(ValueError, "device label must contain"):
                probe_catalog.run_probes(self.catalog["probes"][:1], self.digest, temporary, "../gpu")
            self.assertEqual(list(Path(temporary).iterdir()), [])

    @patch.dict(os.environ, {"HSA_OVERRIDE_GFX_VERSION": ""})
    def test_ps5_run_rejects_other_hardware_before_dispatch(self):
        identity = {
            "name": "gfx1013",
            "vendor": "AMD",
            "product": "AMD BC-250",
            "chip_id": 0x13fe,
            "asic_revision": 1,
            "compute_units": 24,
        }
        cases = (
            (identity, "gfx1013", "hsa", "Linux", "PCI device 0x13fc"),
            ({**identity, "chip_id": 0x13fc}, "gfx1030", "hsa", "Linux", "gfx1013 agent"),
            ({**identity, "chip_id": 0x13fc}, "gfx1013", "hip", "Linux", "HSA runtime"),
            ({**identity, "chip_id": 0x13fc}, "gfx1013", "hsa", "Darwin", "Linux on the console"),
        )
        for observed, target, runtime, system, message in cases:
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                probe_catalog.require_ps5_identity(observed, target, runtime, system)
        with patch.object(probe_catalog.platform, "system", return_value="Darwin"), \
                patch.object(probe_catalog.hw_oracle, "oracle", side_effect=AssertionError("oracle built")):
            with self.assertRaisesRegex(ValueError, "Linux on the console"):
                probe_catalog.run_ps5_probes(
                    self.catalog["probes"][:1], self.digest, "/tmp/unused-ps5-run", "ps5-linux")
        with patch.object(probe_catalog.platform, "system", return_value="Linux"), \
                patch.dict(os.environ, {"HSA_OVERRIDE_GFX_VERSION": "10.1.3"}), \
                patch.object(probe_catalog.hw_oracle, "oracle", side_effect=AssertionError("oracle built")):
            with self.assertRaisesRegex(ValueError, "reject HSA_OVERRIDE_GFX_VERSION"):
                probe_catalog.run_ps5_probes(
                    self.catalog["probes"][:1], self.digest, "/tmp/unused-ps5-run", "ps5-linux")
        with tempfile.TemporaryDirectory() as temporary, \
                patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                patch.object(probe_catalog.hw_oracle, "oracle", return_value=Path("oracle")), \
                patch.object(probe_catalog.hw_oracle, "hsa_identity", return_value=identity), \
                patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1013"), \
                patch.object(probe_catalog.hw_oracle, "run") as run, \
                patch.object(probe_catalog.platform, "system", return_value="Linux"):
            with self.assertRaisesRegex(ValueError, "PCI device 0x13fc"):
                probe_catalog.run_ps5_probes(
                    self.catalog["probes"][:1], self.digest, temporary, "ps5-linux")
            run.assert_not_called()
            self.assertEqual(list(Path(temporary).iterdir()), [])

    @patch.dict(os.environ, {"HSA_OVERRIDE_GFX_VERSION": ""})
    def test_ps5_run_records_verified_identity(self):
        probe = self.catalog["probes"][0]
        identity = {
            "name": "gfx1013",
            "vendor": "AMD",
            "product": "PlayStation 5 GPU",
            "chip_id": 0x13fc,
            "asic_revision": 1,
            "compute_units": 36,
        }
        outputs = [(index,) * 16 for index in range(len(probe["rows"]))]
        with tempfile.TemporaryDirectory() as temporary, \
                patch.object(probe_catalog.hw_oracle, "runtime", return_value="hsa"), \
                patch.object(probe_catalog.hw_oracle, "oracle", return_value=Path("oracle")), \
                patch.object(probe_catalog.hw_oracle, "hsa_identity", return_value=identity), \
                patch.object(probe_catalog.hw_oracle, "target", return_value="gfx1013"), \
                patch.object(probe_catalog.hw_oracle, "run", return_value=outputs), \
                patch.object(probe_catalog.platform, "system", return_value="Linux"), \
                patch.object(probe_catalog.platform, "release", return_value="7.2.3-ps5"):
            paths = probe_catalog.run_ps5_probes(
                [probe], self.digest, temporary, "ps5-linux")
            report = probe_catalog.compare_results.read_report(paths[0])
            self.assertEqual(report["runtime"], "hsa")
            self.assertEqual(report["assembly_target"], "gfx1013")
            self.assertEqual(report["hardware_identity"], {
                **identity,
                "kind": "ps5-linux-hsa",
                "operating_system": "Linux",
                "kernel_release": "7.2.3-ps5",
            })


class ProbeCoverageTests(unittest.TestCase):
    def setUp(self):
        require_probe_catalog(self)
        self.catalog, self.digest = probe_catalog.read_catalog()

    def write_report(self, root, probe, digest=None, device_label="rx-6750-xt"):
        destination = Path(root) / device_label / f"{probe['id']}.json"
        report = probe_catalog.make_result(
            probe, self.digest if digest is None else digest, device_label, "gfx1036", "hsa",
            [(0x3f800000,) * 16 for _ in probe["rows"]],
        )
        probe_catalog.write_atomic(destination, json.dumps(report, indent=2) + "\n")
        return destination

    def test_coverage_distinguishes_missing_probe_reports(self):
        with tempfile.TemporaryDirectory() as temporary:
            results = probe_catalog.coverage(self.catalog["probes"], self.digest, temporary, "rx-6750-xt")
            self.assertEqual([item["status"] for item in results], ["missing"] * len(self.catalog["probes"]))

    def test_coverage_fraction_and_probe_filter_report_the_selected_set(self):
        probes = self.catalog["probes"]
        with tempfile.TemporaryDirectory() as temporary:
            self.write_report(temporary, probes[0])
            self.write_report(temporary, probes[1])
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                result = probe_catalog.main([
                    "coverage", "--results-dir", temporary, "--device-label", "rx-6750-xt", "--json",
                    "--probe", probes[0]["id"],
                ])
            report = json.loads(output.getvalue())
            self.assertEqual(result, 0)
            self.assertEqual((report["measured"], report["total"], report["percent"]), (1, 1, 100.0))
            all_results = probe_catalog.coverage(probes, self.digest, temporary, "rx-6750-xt")
            self.assertEqual(sum(item["status"] == "measured" for item in all_results), 2)

    def test_coverage_accepts_a_report_from_the_exact_catalog(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            self.write_report(temporary, probe)
            results = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")
            self.assertEqual(results, [{"id": probe["id"], "status": "measured", "detail": ""}])

    def test_gfx12_coverage_rejects_an_older_target(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            self.write_report(temporary, probe)
            result, = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt", gfx12=True)
            self.assertEqual(result["status"], "invalid")

    def test_coverage_keeps_unchanged_probes_when_catalog_gains_another_entry(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            self.write_report(temporary, probe, digest="0" * 64)
            results = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")
            self.assertEqual(results[0]["status"], "measured")

    def test_coverage_does_not_accept_a_report_moved_under_another_device_label(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            other_path = self.write_report(temporary, probe, device_label="other-gpu")
            selected_path = Path(temporary) / "rx-6750-xt" / other_path.name
            selected_path.parent.mkdir()
            selected_path.write_bytes(other_path.read_bytes())
            result = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")[0]
            self.assertEqual(result["status"], "invalid")
            self.assertIn("device_label differs", result["detail"])

    def test_coverage_marks_changed_probe_definitions_stale(self):
        original = self.catalog["probes"][0]
        changed = copy.deepcopy(original)
        changed["description"] += " Updated definition."
        with tempfile.TemporaryDirectory() as temporary:
            self.write_report(temporary, original)
            results = probe_catalog.coverage([changed], self.digest, temporary, "rx-6750-xt")
            self.assertEqual(results[0]["status"], "stale")
            self.assertIn("probe definition digest", results[0]["detail"])

    def test_coverage_rejects_reports_for_different_inputs_or_settings(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write_report(temporary, probe)
            report = json.loads(path.read_text(encoding="utf-8"))
            report["rows"][0]["input"][0] ^= 1
            path.write_text(json.dumps(report), encoding="utf-8")
            result = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")[0]
            self.assertEqual(result["status"], "invalid")
            self.assertIn("input rows differ", result["detail"])
            report["rows"][0]["input"] = probe["rows"][0]["input"]
            report["wave_size"] = 64
            path.write_text(json.dumps(report), encoding="utf-8")
            result = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")[0]
            self.assertEqual(result["status"], "invalid")
            self.assertIn("wave_size differs", result["detail"])

    def test_coverage_reports_unreadable_json_as_invalid(self):
        probe = self.catalog["probes"][0]
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "rx-6750-xt" / f"{probe['id']}.json"
            path.parent.mkdir()
            path.write_text("{", encoding="utf-8")
            result = probe_catalog.coverage([probe], self.digest, temporary, "rx-6750-xt")[0]
            self.assertEqual(result["status"], "invalid")
            self.assertTrue(result["detail"])


class ProbeCatalogCliTests(unittest.TestCase):
    def setUp(self):
        require_probe_catalog(self)

    def test_list_and_generate_commands_run_without_a_gpu(self):
        listing = io.StringIO()
        with contextlib.redirect_stdout(listing):
            result = probe_catalog.main(["list"])
        self.assertEqual(result, 0)
        self.assertIn("v-add-f32-edge-values", listing.getvalue())
        with tempfile.TemporaryDirectory() as temporary:
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                result = probe_catalog.main([
                    "generate", "--output-dir", temporary,
                    "--probe", "v-add-f32-edge-values",
                ])
            self.assertEqual(result, 0)
            self.assertTrue((Path(temporary) / "v-add-f32-edge-values" / "body.s").is_file())

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        command = [sys.executable, probe_catalog.__file__, "list"]
        plain = subprocess.run(command, capture_output=True, timeout=30)
        self.assertEqual(plain.returncode, 0, plain.stderr)
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        try:
            result = subprocess.run(command, stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
        finally:
            os.close(write_fd)
        self.assertEqual(result.returncode, plain.returncode, result.stderr)
        self.assertEqual(result.stderr, b"")
        self.assertNotIn(b"Traceback", result.stderr)

    def test_generate_reports_a_non_ascii_output_directory_as_utf8(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary) / "界"
            output = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
            with contextlib.redirect_stdout(output):
                result = probe_catalog.main([
                    "generate", "--output-dir", str(directory),
                    "--probe", "v-add-f32-edge-values",
                ])
                output.flush()
            self.assertEqual(result, 0)
            self.assertIn(str(directory / "v-add-f32-edge-values"), output.buffer.getvalue().decode("utf-8"))

    def test_coverage_cli_emits_json_for_missing_measurements(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                result = probe_catalog.main([
                    "coverage", "--results-dir", temporary, "--device-label", "local-rdna2", "--json",
                ])
            report = json.loads(output.getvalue())
            self.assertEqual(result, 1)
            self.assertEqual(report["measured"], 0)
            probes = probe_catalog.read_catalog()[0]["probes"]
            self.assertEqual(report["total"], len(probe_catalog.select_probes(probes, None)))
            self.assertTrue(all(item["status"] == "missing" for item in report["probes"]))

    def test_cli_rejects_unknown_probes_without_running_them(self):
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            with self.assertRaises(SystemExit) as exit:
                probe_catalog.main([
                    "generate", "--output-dir", "/tmp/unused-probe-catalog", "--probe", "unknown",
                ])
        self.assertEqual(exit.exception.code, 2)
        self.assertIn("unknown probe id", stderr.getvalue())

if __name__ == "__main__":
    unittest.main()
