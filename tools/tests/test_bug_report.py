import codecs
import contextlib
import ctypes
import io
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import bug_report
import run_report_summary


class RedactTests(unittest.TestCase):
    def test_home_user_host_and_ipv4_are_replaced(self):
        text = "opened /home/ana/games/title.elf on serverfestivo from 192.168.1.20"
        out = bug_report.redact(text, home="/home/ana", user="ana", host="serverfestivo")
        self.assertEqual(out, "opened ~/games/title.elf on <host> from <ip>")

    def test_home_is_replaced_before_user(self):
        out = bug_report.redact("C:\\Users\\ana\\AppData", home="C:\\Users\\ana", user="ana", host="x1")
        self.assertEqual(out, "~\\AppData")

    def test_user_is_matched_as_a_whole_word(self):
        out = bug_report.redact("banana ana ana.txt ana-dir ANA", home="/home/ana", user="ana", host="")
        self.assertEqual(out, "banana <user> <user>.txt ana-dir ANA")

    def test_windows_home_matches_mixed_case_and_separators(self):
        out = bug_report.redact(
            r"opened c:/PROFILES\Example/games/title.elf and C:\Profiles\Example-backup\title.elf",
            home=r"C:\Profiles\Example", user="", host="")
        self.assertEqual(out, r"opened ~/games/title.elf and C:\Profiles\Example-backup\title.elf")

    def test_windows_home_before_a_period_is_redacted(self):
        out = bug_report.redact(
            r"Home is C:\Profiles\Example. Sibling is C:\Profiles\Example.old.",
            home=r"C:\Profiles\Example", user="", host="")
        self.assertEqual(out, r"Home is ~. Sibling is C:\Profiles\Example.old.")

    def test_windows_unc_home_matches_with_a_trailing_separator(self):
        out = bug_report.redact(
            r"opened //FILEHOST/Share\Example/games/title.elf",
            home="\\\\FileHost\\Share\\Example\\", user="", host="")
        self.assertEqual(out, "opened ~/games/title.elf")

    def test_windows_short_home_is_redacted(self):
        with patch.object(bug_report, "short_path", return_value=r"C:\Users\ANAMAR~1.NOV", create=True):
            out = bug_report.redact(
                r"C:\Users\ANAMAR~1.NOV\AppData\Local\Temp\run.log and C:\Users\anamaria.novak\run.log",
                home=r"C:\Users\anamaria.novak", user="anamaria.novak", host="")
        self.assertEqual(out, r"~\AppData\Local\Temp\run.log and ~\run.log")

    @unittest.skipUnless(sys.platform == "win32", "requires Windows short path names")
    def test_short_name_of_an_existing_windows_home_is_redacted(self):
        with tempfile.TemporaryDirectory() as directory:
            home = Path(directory).resolve() / "anamaria.novak"
            home.mkdir()
            buffer = ctypes.create_unicode_buffer(32768)
            self.assertTrue(ctypes.windll.kernel32.GetShortPathNameW(str(home), buffer, len(buffer)))
            if buffer.value == str(home):
                self.skipTest("the volume has no short path names")
            out = bug_report.redact(buffer.value + r"\run.log", home=str(home), user="anamaria.novak", host="")
        self.assertEqual(out, r"~\run.log")

    def test_posix_home_is_not_replaced_inside_a_sibling_directory(self):
        out = bug_report.redact(
            "opened /home/anabel/title.elf, /home/ana-backup/title.elf, /home/ana.old/title.elf and /home/ana/title.elf",
            home="/home/ana", user="", host="")
        self.assertEqual(out, "opened /home/anabel/title.elf, /home/ana-backup/title.elf, /home/ana.old/title.elf and ~/title.elf")

    def test_posix_home_before_a_period_is_redacted(self):
        out = bug_report.redact("Home is /home/ana. Sibling is /home/ana.old.", home="/home/ana", user="", host="")
        self.assertEqual(out, "Home is ~. Sibling is /home/ana.old.")

    def test_posix_home_matches_with_a_trailing_separator(self):
        out = bug_report.redact("opened /home/ana/title.elf", home="/home/ana/", user="", host="")
        self.assertEqual(out, "opened ~/title.elf")

    def test_short_or_empty_identities_are_not_replaced(self):
        text = "a b /x"
        self.assertEqual(bug_report.redact(text, home="/x", user="a", host="b"), "a b /x")

    def test_a_fully_qualified_host_name_is_replaced_whole(self):
        text = "resolved box.corp.example. and BOX.corp.example, then box and boxer"
        out = bug_report.redact(text, home="/home/ana", user="ana", host="box.corp.example")
        self.assertEqual(out, "resolved <host>. and <host>, then <host> and boxer")

    def test_logged_controller_serials_are_replaced(self):
        prefix = "[PadInput.cpp:162 openController] Pad: SDL controller "
        for serial in ("ABC123", "a4:53:85:01:02:03", "serial with spaces", "<unavailable>1"):
            for end in ("\n", "\r\n", ""):
                with self.subTest(serial=serial, end=end):
                    out = bug_report.redact(f"{prefix}0 serial: {serial}{end}", home="/home/ana", user="ana", host="x1")
                    self.assertEqual(out, f"{prefix}0 serial: <serial>{end}")

    def test_a_controller_without_a_serial_stays_unavailable(self):
        text = "Pad: SDL controller 1 serial: <unavailable>\r\nPad: SDL controller 2 serial: <unavailable>\nPad: connected game controller (slot 0): Pad\n"
        self.assertEqual(bug_report.redact(text, home="/home/ana", user="ana", host="x1"), text)

    def test_text_without_matches_is_unchanged(self):
        text = "frames=120 averageFps=59.9 version 1.2.3"
        self.assertEqual(bug_report.redact(text, home="/home/ana", user="ana", host="box"), "frames=120 averageFps=59.9 version 1.2.3")


class SettingsTests(unittest.TestCase):
    identity = {"home": "/home/ana", "user": "ana", "host": "serverfestivo"}

    def test_only_anyps5_variables_are_listed_in_name_order(self):
        environ = {"PATH": "/usr/bin", "ANYPS5_ZETA": "1", "APS5_NO_LABEL_READ_TRAP": "1", "ANYPS5_ALPHA": "on", "HOME": "/home/ana", "XAPS5_OTHER": "x"}
        self.assertEqual(bug_report.settings_text(environ, self.identity), "ANYPS5_ALPHA=on\nANYPS5_ZETA=1\nAPS5_NO_LABEL_READ_TRAP=1\n")

    def test_values_are_redacted(self):
        environ = {"ANYPS5_INPUT_CONFIG": "/home/ana/cfg/serverfestivo.ini", "ANYPS5_DNS_OVERRIDE": "store.example=192.168.1.20"}
        text = bug_report.settings_text(environ, self.identity)
        self.assertIn("ANYPS5_INPUT_CONFIG=~/cfg/<host>.ini", text)
        self.assertIn("ANYPS5_DNS_OVERRIDE=store.example=<ip>", text)

    def test_controller_serials_are_replaced_and_stay_listed(self):
        environ = {f"ANYPS5_PAD_PLAYER_{player}_SERIAL": f"10a2b3c4d5e{player}" for player in range(1, 4)}
        environ |= {"ANYPS5_PAD_PLAYER_4_SERIAL": "", "ANYPS5_PAD_LOG_CONTROLLER_SERIAL": "1"}
        self.assertEqual(bug_report.settings_text(environ, self.identity),
                         "ANYPS5_PAD_LOG_CONTROLLER_SERIAL=1\n"
                         "ANYPS5_PAD_PLAYER_1_SERIAL=<serial>\n"
                         "ANYPS5_PAD_PLAYER_2_SERIAL=<serial>\n"
                         "ANYPS5_PAD_PLAYER_3_SERIAL=<serial>\n"
                         "ANYPS5_PAD_PLAYER_4_SERIAL=\n")

    def test_no_variables_says_so(self):
        self.assertEqual(bug_report.settings_text({"PATH": "/x"}, self.identity), "No ANYPS5_ or APS5_ variables were set.\n")


class BundleTests(unittest.TestCase):
    def test_host_section_is_redacted_like_the_other_bundle_sections(self):
        with patch.object(bug_report, "host_text", return_value="os: serverfestivo build for ana\n"):
            out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(bundle.read("host.txt"), b"os: <host> build for <user>\n")

    identity = {"home": "/home/ana", "user": "ana", "host": "serverfestivo"}

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.report = self.root / "anyps5-report.json"
        self.report.write_text('{"game": {"name": "title"}, "run": {"path": "/home/ana/games/title.elf", "from": "10.0.0.7"}}', encoding="utf-8")
        self.log = self.root / "run.log"
        self.log.write_text("[sce] opened /home/ana/games/title.elf\nserverfestivo: 192.168.1.20 connected\n", encoding="utf-8")
        self.ini = self.root / "anyps5-input.ini"
        self.ini.write_text("Cross = KEY:F\n", encoding="utf-8")

    def tearDown(self):
        self.directory.cleanup()

    def bundle(self, **kwargs):
        out = self.root / "bundle.zip"
        names = bug_report.make_bundle(self.report, out, log=kwargs.pop("log", self.log), input_config=kwargs.pop("input_config", self.ini), **self.identity)
        return out, names

    def test_settings_file_is_included_and_redacted(self):
        settings = self.root / "anyps5-settings.ini"
        settings.write_text("# /home/ana/games\nANYPS5_FULLSCREEN=1\n", encoding="utf-8")
        out = self.root / "bundle.zip"
        names = bug_report.make_bundle(self.report, out, settings_file=settings, **self.identity)
        self.assertIn("anyps5-settings.ini", names)
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(bundle.read("anyps5-settings.ini"), b"# ~/games\nANYPS5_FULLSCREEN=1\n")

    def test_utf16_settings_file_is_redacted(self):
        settings = self.root / "anyps5-settings.ini"
        for bom, encoding in ((codecs.BOM_UTF16_LE, "utf-16-le"), (codecs.BOM_UTF16_BE, "utf-16-be")):
            with self.subTest(encoding=encoding):
                settings.write_bytes(bom + "# /home/ana/games on serverfestivo\r\nANYPS5_FULLSCREEN=1\r\n".encode(encoding))
                out = self.root / f"{encoding}.zip"
                bug_report.make_bundle(self.report, out, settings_file=settings, **self.identity)
                with zipfile.ZipFile(out) as bundle:
                    self.assertEqual(bundle.read("anyps5-settings.ini"), b"# ~/games on <host>\nANYPS5_FULLSCREEN=1\n")

    def test_missing_settings_file_is_left_out(self):
        names = bug_report.make_bundle(self.report, self.root / "bundle.zip", settings_file=self.root / "absent.ini", **self.identity)
        self.assertNotIn("anyps5-settings.ini", names)

    def test_ambiguous_or_nonfinite_report_does_not_create_bundle(self):
        cases = (
            ('{"run":{},"run":{"frames":5}}', "duplicate JSON"),
            ('{"run":{"frames":0,"frames":5}}', "duplicate JSON"),
            ('{"run":{"averageFps":NaN}}', "Out of range float"),
            ('{"run":{"averageFps":1e999}}', "Out of range float"),
        )
        for index, (text, error) in enumerate(cases):
            with self.subTest(text=text):
                out = self.root / f"invalid-{index}.zip"
                self.report.write_text(text, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, error):
                    bug_report.make_bundle(self.report, out, **self.identity)
                self.assertFalse(out.exists())

    def test_members_are_redacted_and_no_identity_text_remains(self):
        out, names = self.bundle()
        self.assertEqual(names, ["README.txt", "anyps5-input.ini", "anyps5-report.json", "anyps5.log", "host.txt"])
        with zipfile.ZipFile(out) as bundle:
            contents = {name: bundle.read(name).decode("utf-8") for name in bundle.namelist()}
        self.assertIn('"path": "~/games/title.elf"', contents["anyps5-report.json"])
        self.assertIn('"from": "<ip>"', contents["anyps5-report.json"])
        self.assertIn("[sce] opened ~/games/title.elf", contents["anyps5.log"])
        self.assertIn("<host>: <ip> connected", contents["anyps5.log"])
        for name, text in contents.items():
            for secret in ("/home/ana", "serverfestivo", "192.168.1.20", "10.0.0.7"):
                self.assertNotIn(secret, text, f"{secret} leaked into {name}")

    def test_bundle_keeps_an_unpaired_character_in_runtime_settings(self):
        out = self.root / "runtime-settings.zip"
        names = bug_report.make_bundle(self.report, out, environ={"APS5_TRACE_DIR": "capture\udcff"},
                                       **self.identity)
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(sorted(bundle.namelist()), names)
            self.assertEqual(bundle.read("anyps5-settings.txt").decode("utf-8"),
                             "APS5_TRACE_DIR=capture\\udcff\n")

    def test_escaped_home_paths_are_redacted_in_nested_json(self):
        cases = (
            ("windows", r"C:\Profiles\example", r"\games\title.elf"),
            ("unicode-linux", "/home/профиль", "/games/title.elf"),
        )
        for label, home, suffix in cases:
            with self.subTest(label=label):
                details = {"path": f"opened {home}{suffix}", "recovered": False, "frames": 3, "extra": None}
                report = {"run": {"details": [details]}}
                self.report.write_text(json.dumps(report, ensure_ascii=True), encoding="utf-8")
                out = self.root / f"{label}.zip"
                bug_report.make_bundle(self.report, out, **{**self.identity, "home": home})
                with zipfile.ZipFile(out) as bundle:
                    archived = json.loads(bundle.read("anyps5-report.json"))
                details["path"] = f"opened ~{suffix}"
                self.assertEqual(archived, report)

    def test_windows_username_case_is_redacted_in_report_and_log(self):
        identity = {"home": r"C:\Profiles\Example", "user": "Example", "host": ""}
        self.report.write_text(json.dumps({"run": {"note": "opened by EXAMPLE"}}), encoding="utf-8")
        self.log.write_text("account eXaMpLe; sibling EXAMPLE-backup\n", encoding="utf-8")
        out = self.root / "bundle.zip"
        bug_report.make_bundle(self.report, out, log=self.log, **identity)
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(json.loads(bundle.read("anyps5-report.json")), {"run": {"note": "opened by <user>"}})
            self.assertEqual(bundle.read("anyps5.log").decode("utf-8"), "account <user>; sibling EXAMPLE-backup\n")

    def test_bundle_preserves_report_keys_matching_hostname(self):
        fixture = Path(__file__).resolve().parents[2] / "docs/run-report-fixtures/stop-none.json"
        report = json.loads(fixture.read_text(encoding="utf-8"))
        expected = run_report_summary.triage_record(report)
        for host in ("game.local", "run", "system", "recovered", "count"):
            with self.subTest(host=host), patch.object(bug_report, "host_text", return_value="synthetic"):
                report["stop"]["message"] = f"Stopped on {host}"
                self.report.write_text(json.dumps(report), encoding="utf-8")
                out = self.root / f"{host}.zip"
                bug_report.make_bundle(self.report, out, home="/home/player", user="player", host=host)
                with zipfile.ZipFile(out) as bundle:
                    redacted = json.loads(bundle.read("anyps5-report.json"))
                self.assertEqual(run_report_summary.triage_record(redacted), expected)
                self.assertEqual(redacted["stop"]["message"], "Stopped on <host>")
                self.assertEqual(redacted["shaders"], report["shaders"])

        identity = dict(self.identity, host="game.local")
        report["extra"] = [{"game": "game.local"}]
        self.assertEqual(bug_report.redact_report(report, identity)["extra"], [{"<host>": "<host>"}])
        report["extra"][0]["game.local"] = "duplicate"
        with self.assertRaisesRegex(ValueError, "duplicate JSON object keys after redaction"):
            bug_report.redact_report(report, identity)

    def test_json_object_keys_are_redacted(self):
        report = {
            "/home/ana/games/title.elf": {
                "ana": "opened by ana",
                "serverfestivo": {"10.0.0.7": "/home/ana/save.bin"},
            }
        }
        self.report.write_text(json.dumps(report), encoding="utf-8")
        out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            raw = bundle.read("anyps5-report.json").decode("utf-8")
            archived = json.loads(raw)
        self.assertEqual(
            archived,
            {
                "~/games/title.elf": {
                    "<user>": "opened by <user>",
                    "<host>": {"<ip>": "~/save.bin"},
                }
            },
        )
        for secret in ("/home/ana", "ana", "serverfestivo", "10.0.0.7"):
            self.assertNotIn(secret, raw)

    def test_utf8_bom_report_is_redacted(self):
        self.report.write_text('{"path": "/home/ana/title.elf"}', encoding="utf-8-sig")
        out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(json.loads(bundle.read("anyps5-report.json")), {"path": "~/title.elf"})

    def test_bundles_and_redacts_a_powershell_log(self):
        text = "[sce] opened /home/ana/games/title.elf\r\nserverfestivo: 192.168.1.20 connected\r\n"
        self.log.write_bytes(codecs.BOM_UTF16_LE + text.encode("utf-16-le"))
        out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(bundle.read("anyps5.log"),
                             b"[sce] opened ~/games/title.elf\n<host>: <ip> connected\n")

    def test_bundles_utf16_log_with_code_units_that_match_the_append_prefix(self):
        prefix = b"[log] ANYPS5_LOG_FILE: appending to this file, process "
        title_text = (prefix + b" ").decode("utf-16-le")
        self.log.write_text(f"{title_text}\n", encoding="utf-16")
        out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(bundle.read("anyps5.log"), f"{title_text}\n".encode("utf-8"))

    def test_refuses_mixed_powershell_and_utf8_logs_without_writing_bundle(self):
        saved = "[sce] opened /home/ana/title.elf\r\n"
        append = b"[log] ANYPS5_LOG_FILE: appending to this file, process 123\ncontinued\n"
        for bom, encoding in (
            (codecs.BOM_UTF16_LE, "utf-16-le"),
            (codecs.BOM_UTF16_BE, "utf-16-be"),
            (codecs.BOM_UTF32_LE, "utf-32-le"),
            (codecs.BOM_UTF32_BE, "utf-32-be"),
        ):
            with self.subTest(encoding=encoding):
                self.log.write_bytes(bom + saved.encode(encoding) + append)
                out = self.root / "bundle.zip"
                with self.assertRaisesRegex(ValueError, "log has ambiguous encoding"):
                    bug_report.make_bundle(self.report, out, log=self.log, **self.identity)
                self.assertFalse(out.exists())

    def test_missing_log_and_input_are_left_out(self):
        _, names = self.bundle(log=self.root / "absent.log", input_config=None)
        self.assertEqual(names, ["README.txt", "anyps5-report.json", "host.txt"])

    def test_log_keeps_driver_versions_and_redacts_ipv4_endpoints(self):
        self.log.write_text(
            "[gpu]\ndriver_version: 621.14.0.0\ndriver_version: 580.95.5.1\n"
            "peer http://192.168.1.20:8080/ from ::ffff:127.000.0.001\n"
            "route 0.0.0.0 to 255.255.255.255\n"
            "host 999.192.168.1.20\n", encoding="utf-8")
        out, _ = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(bundle.read("anyps5.log"),
                             b"[gpu]\ndriver_version: 621.14.0.0\ndriver_version: 580.95.5.1\n"
                             b"peer http://<ip>:8080/ from ::ffff:<ip>\nroute <ip> to <ip>\nhost 999.<ip>\n")

    def test_report_that_is_not_json_is_refused(self):
        self.report.write_text("not json", encoding="utf-8")
        with self.assertRaises(ValueError):
            self.bundle()
        self.assertFalse((self.root / "bundle.zip").exists())

    def test_failed_bundle_write_can_be_retried(self):
        out = self.root / "bundle.zip"
        with patch.object(zipfile.ZipFile, "writestr", side_effect=OSError("injected write failure")):
            with self.assertRaisesRegex(OSError, "injected write failure"):
                self.bundle()
        self.assertFalse(out.exists())
        _, names = self.bundle()
        with zipfile.ZipFile(out) as bundle:
            self.assertEqual(sorted(bundle.namelist()), names)

    def test_existing_bundle_is_not_overwritten(self):
        (self.root / "bundle.zip").write_bytes(b"keep")
        with self.assertRaises(FileExistsError):
            self.bundle()
        self.assertEqual((self.root / "bundle.zip").read_bytes(), b"keep")

    def test_bundle_created_after_absence_check_is_not_overwritten(self):
        target = self.root / "bundle.zip"
        target.write_bytes(b"keep")
        with patch.object(Path, "exists", return_value=False):
            with self.assertRaises(FileExistsError):
                self.bundle()
        self.assertEqual(target.read_bytes(), b"keep")


class MainTests(unittest.TestCase):
    identity = {"home": "/home/ana", "user": "ana", "host": "serverfestivo"}

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.report = self.root / "anyps5-report.json"
        self.report.write_text('{"game": {"name": "title"}}', encoding="utf-8")
        self.log = self.root / "run.log"
        self.log.write_text("opened /home/ana/title.elf on serverfestivo\n", encoding="utf-8")
        self.patch = patch.object(bug_report, "identities", return_value=self.identity)
        self.patch.start()

    def tearDown(self):
        self.patch.stop()
        self.directory.cleanup()

    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = bug_report.main(["--settings-file", "", *argv])
        return code, out.getvalue(), err.getvalue()

    def test_preview_lists_the_settings_file(self):
        settings = self.root / "display.ini"
        settings.write_text("ANYPS5_FULLSCREEN=1\n", encoding="utf-8")
        code, out, err = self.run_main(["--report", str(self.report), "--log", "", "--input-config", "",
                                        "--settings-file", str(settings), "--preview"])
        self.assertEqual(code, 0, err)
        self.assertIn("anyps5-settings.ini (20 bytes)", out.splitlines())

    def test_preview_matches_archive_members_and_uncompressed_sizes(self):
        self.report.write_text(json.dumps({"game": {"titleId": "PPSA00001", "name": "Mon titre"},
                                           "path": "/home/ana/title.elf"}), encoding="utf-8")
        ini = self.root / "controls.ini"
        ini.write_text("Cross = KEY:F\n", encoding="utf-8")
        (self.root / "anyps5-input.PPSA00001.ini").write_text("# cinéma on serverfestivo\nCross = KEY:G\n", encoding="utf-8")
        target = self.root / "serverfestivo-ana.zip"
        arguments = ["--report", str(self.report), "--log", str(self.log), "--input-config", str(ini), "--out", str(target)]
        with patch.dict(os.environ, {"APS5_SETTINGS_TEST": "/home/ana/192.0.2.1"}, clear=True):
            code, preview, err = self.run_main([*arguments, "--preview"])
            self.assertEqual(code, 0, err)
            self.assertEqual(err, "")
            self.assertFalse(target.exists())
            code, _, err = self.run_main(arguments)
            self.assertEqual(code, 0, err)
            archive = target.read_bytes()
            code, second, err = self.run_main([*arguments, "--preview"])
            self.assertEqual(code, 0, err)
            self.assertEqual(second, preview)
            self.assertEqual(target.read_bytes(), archive)
        with zipfile.ZipFile(target) as bundle:
            entries = {info.filename: info.file_size for info in bundle.infolist()}
        self.assertEqual(set(entries), {"README.txt", "anyps5-input-profile.ini", "anyps5-input.ini", "anyps5-report.json",
                                        "anyps5-settings.txt", "anyps5.log", "host.txt"})
        self.assertEqual(preview.splitlines(), [f"{name} ({size} bytes)" for name, size in sorted(entries.items())])
        for private in (*self.identity.values(), "192.0.2.1", "Mon titre", "cinéma"):
            self.assertNotIn(private, preview)

    def test_preview_gives_recapture_guidance_for_mixed_log(self):
        private_log = self.root / "serverfestivo-ana.log"
        private_log.write_bytes(
            codecs.BOM_UTF16_LE + "opened /home/ana/title.elf".encode("utf-16-le")
            + b"[log] ANYPS5_LOG_FILE: appending to this file, process 123\n"
        )
        target = self.root / "bundle.zip"
        code, out, err = self.run_main(
            ["--report", str(self.report), "--log", str(private_log), "--out", str(target), "--preview"]
        )
        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertIn("capture a fresh log using a single encoding", err)
        self.assertNotIn(private_log.name, err)
        self.assertFalse(target.exists())

    def test_preview_failure_does_not_echo_private_input_names_or_keys(self):
        invalid = self.root / "serverfestivo-ana.json"
        invalid.write_text('{"serverfestivo": 1, "serverfestivo": 2}', encoding="utf-8")
        target = self.root / "bundle.zip"
        for report in (invalid, self.root / "ana-missing.json"):
            with self.subTest(report=report.name):
                code, out, err = self.run_main(["--report", str(report), "--out", str(target), "--preview"])
                self.assertEqual(code, 1)
                self.assertEqual(out, "")
                self.assertIn("could not prepare the preview", err)
                for private in self.identity.values():
                    self.assertNotIn(private, err)
                self.assertFalse(target.exists())

    def test_hostname_case_is_redacted_in_network_paths(self):
        self.log.write_text(
            "opened //SERVERFESTIVO/share/title.elf via serverfestivo.local\n"
            "opened //serverfestivo-backup/share/title.elf\n", encoding="utf-8")
        target = self.root / "bundle.zip"
        code, _, error = self.run_main(["--report", str(self.report), "--log", str(self.log),
                                        "--input-config", "", "--out", str(target)])
        self.assertEqual(code, 0, error)
        with zipfile.ZipFile(target) as bundle:
            self.assertEqual(bundle.read("anyps5.log").decode("utf-8"),
                             "opened //<host>/share/title.elf via <host>.local\n"
                             "opened //serverfestivo-backup/share/title.elf\n")

    def test_writes_the_bundle_with_identities_redacted(self):
        target = self.root / "bundle.zip"
        code, out, _ = self.run_main(["--report", str(self.report), "--log", str(self.log), "--input-config", str(self.root / "none.ini"), "--out", str(target)])
        self.assertEqual(code, 0)
        self.assertIn("wrote", out)
        with zipfile.ZipFile(target) as bundle:
            self.assertEqual(sorted(bundle.namelist()), ["README.txt", "anyps5-report.json", "anyps5-settings.txt", "anyps5.log", "host.txt"])
            self.assertEqual(bundle.read("anyps5.log").decode("utf-8"), "opened ~/title.elf on <host>\n")

    def test_bundle_redacts_environment_settings_once(self):
        target = self.root / "bundle.zip"
        identity = {"home": "C:/Users/user", "user": "user", "host": "host"}
        environ = {"ANYPS5_INPUT_CONFIG": "C:/Users/user/host.ini", "APS5_TEST": "user@192.0.2.1"}
        with patch.object(bug_report, "identities", return_value=identity), patch.dict(os.environ, environ, clear=True):
            code, _, err = self.run_main(["--report", str(self.report), "--log", "", "--input-config", "", "--out", str(target)])
        self.assertEqual(code, 0, err)
        with zipfile.ZipFile(target) as bundle:
            self.assertEqual(bundle.read("anyps5-settings.txt"), b"ANYPS5_INPUT_CONFIG=~/<host>.ini\nAPS5_TEST=<user>@<ip>\n")

    def test_bundle_holds_no_controller_serial(self):
        target = self.root / "bundle.zip"
        self.log.write_text("[PadInput.cpp:162 openController] Pad: SDL controller 0 serial: 10a2b3c4d5e6\n"
                            "[PadInput.cpp:162 openController] Pad: SDL controller 1 serial: a4:53:85:01:02:03\n", encoding="utf-8")
        environ = {"ANYPS5_PAD_PLAYER_1_SERIAL": "10a2b3c4d5e6", "ANYPS5_PAD_LOG_CONTROLLER_SERIAL": "1"}
        with patch.dict(os.environ, environ):
            code, _, err = self.run_main(["--report", str(self.report), "--log", str(self.log), "--input-config", "", "--out", str(target)])
        self.assertEqual(code, 0, err)
        with zipfile.ZipFile(target) as bundle:
            contents = {name: bundle.read(name).decode("utf-8") for name in bundle.namelist()}
        self.assertIn("ANYPS5_PAD_PLAYER_1_SERIAL=<serial>\n", contents["anyps5-settings.txt"])
        self.assertEqual(contents["anyps5.log"].count("serial: <serial>\n"), 2)
        for name, text in contents.items():
            for serial in ("10a2b3c4d5e6", "a4:53:85:01:02:03"):
                self.assertNotIn(serial, text, f"{serial} leaked into {name}")

    def test_colliding_redacted_keys_refuse_the_bundle(self):
        first, second = "192.0.2.1", "192.0.2.2"
        self.report.write_text(json.dumps({"addresses": [{first: 1, second: 2}]}), encoding="utf-8")
        target = self.root / "bundle.zip"
        code, out, err = self.run_main(["--report", str(self.report), "--out", str(target)])
        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertIn("duplicate JSON object keys after redaction", err)
        self.assertNotIn(first, err)
        self.assertNotIn(second, err)
        self.assertFalse(target.exists())

    def test_missing_report_is_an_error(self):
        code, _, err = self.run_main(["--report", str(self.root / "absent.json"), "--out", str(self.root / "b.zip")])
        self.assertEqual(code, 1)
        self.assertIn("no run report", err)
        self.assertFalse((self.root / "b.zip").exists())

    def test_existing_bundle_is_refused(self):
        target = self.root / "bundle.zip"
        target.write_bytes(b"keep")
        code, _, err = self.run_main(["--report", str(self.report), "--log", "", "--input-config", "", "--out", str(target)])
        self.assertEqual(code, 1)
        self.assertIn("already exists", err)
        self.assertEqual(target.read_bytes(), b"keep")

    def test_log_defaults_to_the_environment_variable(self):
        target = self.root / "bundle.zip"
        with patch.dict(os.environ, {"ANYPS5_LOG_FILE": str(self.log)}):
            code, _, _ = self.run_main(["--report", str(self.report), "--input-config", "", "--out", str(target)])
        self.assertEqual(code, 0)
        with zipfile.ZipFile(target) as bundle:
            self.assertIn("anyps5.log", bundle.namelist())

    def test_input_config_defaults_to_the_environment_variable(self):
        ini = self.root / "map.ini"
        ini.write_text("Cross = KEY:/home/ana/F\n", encoding="utf-8")
        target = self.root / "bundle.zip"
        with patch.dict(os.environ, {"ANYPS5_INPUT_CONFIG": str(ini)}):
            code, _, _ = self.run_main(["--report", str(self.report), "--log", "", "--out", str(target)])
        self.assertEqual(code, 0)
        with zipfile.ZipFile(target) as bundle:
            self.assertEqual(bundle.read("anyps5-input.ini").decode("utf-8"), "Cross = KEY:~/F\n")

    def test_bundle_includes_the_profile_next_to_the_configured_input_mapping(self):
        self.report.write_text('{"game": {"titleId": "PPSA00001"}}', encoding="utf-8")
        config = self.root / "config"
        config.mkdir()
        ini = config / "controls.ini"
        ini.write_text("Cross = KEY:F\n", encoding="utf-8")
        (config / "anyps5-input.PPSA00001.ini").write_text(
            "# /home/ana/controls on serverfestivo\nCross = KEY:G\n", encoding="utf-8")
        (config / "anyps5-input.PPSA00002.ini").write_text("Cross = KEY:H\n", encoding="utf-8")
        target = self.root / "bundle.zip"
        with patch.dict(os.environ, {"ANYPS5_INPUT_CONFIG": str(ini)}):
            code, _, err = self.run_main(["--report", str(self.report), "--log", "", "--out", str(target)])
        self.assertEqual(code, 0, err)
        with zipfile.ZipFile(target) as bundle:
            self.assertEqual(sorted(name for name in bundle.namelist() if name.endswith(".ini")),
                             ["anyps5-input-profile.ini", "anyps5-input.ini"])
            self.assertEqual(bundle.read("anyps5-input.ini").decode("utf-8"), "Cross = KEY:F\n")
            self.assertEqual(bundle.read("anyps5-input-profile.ini").decode("utf-8"),
                             "# ~/controls on <host>\nCross = KEY:G\n")

    def test_bundle_includes_the_title_profile_without_a_default_shared_mapping(self):
        self.report.write_text('{"game": {"titleId": "PPSA00001"}}', encoding="utf-8")
        (self.root / "anyps5-input.PPSA00001.ini").write_text("Cross = KEY:G\n", encoding="utf-8")
        env = {name: value for name, value in os.environ.items() if name != "ANYPS5_INPUT_CONFIG"}
        result = subprocess.run([sys.executable, bug_report.__file__, "--log", ""], cwd=self.root, env=env,
                                capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)
        with zipfile.ZipFile(self.root / "bug-report.zip") as bundle:
            self.assertNotIn("anyps5-input.ini", bundle.namelist())
            self.assertIn("anyps5-input-profile.ini", bundle.namelist())
            self.assertEqual(bundle.read("anyps5-input-profile.ini").decode("utf-8"), "Cross = KEY:G\n")

    def test_valid_json_without_a_report_object_is_rejected(self):
        for index, document in enumerate(("[]", "null", "42")):
            out = self.root / f"non-object-{index}.zip"
            self.report.write_text(document, encoding="utf-8")
            for preview in ([], ["--preview"]):
                with self.subTest(document=document, preview=preview):
                    code, stdout, stderr = self.run_main(["--report", str(self.report), "--out", str(out), *preview])
                    self.assertEqual(code, 1)
                    self.assertEqual(stdout, "")
                    message = "could not prepare the preview" if preview else "run report must be a JSON object"
                    self.assertIn(message, stderr)
                    self.assertFalse(out.exists())

    def test_invalid_report_json_is_an_error(self):
        self.report.write_text("not json", encoding="utf-8")
        code, _, err = self.run_main(["--report", str(self.report), "--log", "", "--input-config", "", "--out", str(self.root / "b.zip")])
        self.assertEqual(code, 1)
        self.assertIn("bug_report:", err)
        self.assertFalse((self.root / "b.zip").exists())

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        target = self.root / "closed-pipe.zip"
        command = [sys.executable, bug_report.__file__, "--report", str(self.report), "--log", "",
                   "--input-config", "", "--out", str(target)]
        for options in ([], ["--preview"]):
            with self.subTest(options=options):
                if target.exists():
                    target.unlink()
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([*command, *options], stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")

    def test_report_errors_name_the_rejected_report(self):
        for document in ("not json", "[]"):
            with self.subTest(document=document):
                self.report.write_text(document, encoding="utf-8")
                code, out, err = self.run_main(["--report", str(self.report), "--log", "", "--input-config", "",
                                                "--out", str(self.root / "b.zip")])
                self.assertEqual(code, 1)
                self.assertEqual(out, "")
                self.assertIn(self.report.name, err)
                self.assertFalse((self.root / "b.zip").exists())

    def test_non_ascii_paths_with_cp1252_stdio_are_reported_as_utf8(self):
        env = dict(os.environ, PYTHONIOENCODING="cp1252", PYTHONUTF8="0")
        out = self.root / "bundle-\u2603.zip"
        success = subprocess.run(
            [sys.executable, bug_report.__file__, "--report", str(self.report), "--log", "", "--input-config", "", "--out", str(out)],
            env=env, capture_output=True, timeout=5)
        self.assertEqual(success.returncode, 0, success.stderr.decode("utf-8", errors="replace"))
        self.assertTrue(out.is_file())
        self.assertIn(out.name, success.stdout.decode("utf-8"))

        missing = self.root / "missing-\u2603.json"
        failure = subprocess.run(
            [sys.executable, bug_report.__file__, "--report", str(missing), "--log", "", "--input-config", "", "--out", str(self.root / "unused.zip")],
            env=env, capture_output=True, timeout=5)
        self.assertEqual(failure.returncode, 1)
        self.assertIn(missing.name, failure.stderr.decode("utf-8"))


class IdentityTests(unittest.TestCase):
    def test_host_keeps_its_domain_so_both_forms_are_redacted(self):
        with patch.object(bug_report.getpass, "getuser", return_value="ana"), patch.object(bug_report.socket, "gethostname", return_value="box.example.org"):
            identity = bug_report.identities()
        self.assertEqual(identity["user"], "ana")
        self.assertEqual(identity["host"], "box.example.org")
        self.assertEqual(identity["home"], str(Path.home()))
        self.assertEqual(bug_report.redact("box.example.org box", **identity), "<host> <host>")

    def test_user_is_empty_when_it_cannot_be_determined(self):
        with patch.object(bug_report.getpass, "getuser", side_effect=OSError("no user")), patch.object(bug_report.socket, "gethostname", return_value="box"):
            self.assertEqual(bug_report.identities()["user"], "")


class RedactReportContainerTests(unittest.TestCase):
    def test_non_string_scalars_pass_through_and_containers_are_walked(self):
        identity = {"home": "/home/ana", "user": "ana", "host": "box1"}
        value = {"n": 3, "ok": True, "none": None, "list": ["/home/ana/x", 1.5, {"h": "box1"}]}
        self.assertEqual(bug_report.redact_report(value, identity), {"n": 3, "ok": True, "none": None, "list": ["~/x", 1.5, {"h": "<host>"}]})

class RedactReportTests(unittest.TestCase):
    IDENTITY = {"home": "/home/alice", "user": "alice", "host": "box"}

    def test_redacts_strings_in_lists_dict_keys_and_values(self):
        report = {"/home/alice/a": ["/home/alice/b", {"k": "alice"}], "n": 3, "flag": True, "none": None}
        expected = {
            bug_report.redact("/home/alice/a", **self.IDENTITY): [
                bug_report.redact("/home/alice/b", **self.IDENTITY),
                {"k": bug_report.redact("alice", **self.IDENTITY)},
            ],
            "n": 3,
            "flag": True,
            "none": None,
        }
        self.assertEqual(bug_report.redact_report(report, self.IDENTITY), expected)

    def test_leaves_non_string_scalars_and_does_not_mutate_input(self):
        report = [1, 2.5, None, ["/home/alice"]]
        self.assertEqual(bug_report.redact_report(report, self.IDENTITY)[:3], [1, 2.5, None])
        self.assertEqual(report[3], ["/home/alice"])


class HostTextTests(unittest.TestCase):
    def test_host_text_names_the_system_processor_cpus_and_python(self):
        with patch.object(bug_report.platform, "system", return_value="Linux"), \
                patch.object(bug_report.platform, "release", return_value="6.1.0"), \
                patch.object(bug_report.platform, "machine", return_value="x86_64"), \
                patch.object(bug_report.platform, "processor", return_value=""), \
                patch.object(bug_report.os, "cpu_count", return_value=8):
            text = bug_report.host_text()
        self.assertEqual(text.splitlines(), ["os: Linux 6.1.0", "machine: x86_64", "processor: unknown", "logical cpus: 8", f"python: {bug_report.platform.python_version()}"])


class WriteStdoutTests(unittest.TestCase):
    def test_write_stdout_ignores_absent_stdout(self):
        original = bug_report.sys.stdout
        try:
            bug_report.sys.stdout = None
            bug_report.write_stdout("output")
        finally:
            bug_report.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = bug_report.sys.stdout
        try:
            broken = BrokenPipe()
            bug_report.sys.stdout = broken
            with patch.object(bug_report.os, "open", side_effect=OSError(24, "too many open files")):
                bug_report.write_stdout("output")
            self.assertIsNot(bug_report.sys.stdout, broken)
            bug_report.sys.stdout.flush()
        finally:
            bug_report.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = bug_report.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            bug_report.sys.stdout = broken
            with patch.object(bug_report.os, "open", return_value=devnull), \
                    patch.object(bug_report.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                bug_report.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(bug_report.sys.stdout, broken)
            bug_report.sys.stdout.flush()
        finally:
            bug_report.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
