from pathlib import Path
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

from test_guest_intel_trampolines import main_fixture as fixture


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def png(width, height):
    rows = b"".join(b"\0" + bytes((15, 65, 200, 255)) * width for _ in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def unescape(value):
    result, index = "", 0
    while index < len(value):
        if value[index] == "\\" and index + 1 < len(value):
            result += {"s": " ", "n": "\n", "t": "\t", "r": "\r", "\\": "\\"}[value[index + 1]]
            index += 2
        else:
            result += value[index]
            index += 1
    return result


def unquote(value):
    assert value.startswith('"') and value.endswith('"'), value
    result, index = "", 1
    while index < len(value) - 1:
        if value[index] == "\\":
            assert value[index + 1] in '"`$\\', value
            index += 1
        elif value[index] == "%":
            assert value[index + 1] == "%", value
            index += 1
        result += value[index]
        index += 1
    return result


def entry(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    assert lines[0] == "[Desktop Entry]", lines
    return {key: value.lstrip(" \t") for key, value in (line.split("=", 1) for line in lines[1:])}


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-desktop-") as directory:
        work = Path(directory)
        app = work / "app with spaces"
        (app / "sce_sys").mkdir(parents=True)
        source = app / "eboot.bin"
        source.write_bytes(fixture())

        def relink(name, *options):
            output = work / name
            result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)],
                                    cwd=work, capture_output=True, text=True, timeout=20)
            desktop, icon = Path(f"{output}.desktop"), Path(f"{output}.png")
            return result, output, desktop, icon

        result, output, desktop, icon = relink("no-icon")
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert output.exists() and not desktop.exists() and not icon.exists()

        image = png(64, 64)
        (app / "sce_sys" / "icon0.png").write_bytes(image)
        (app / "sce_sys" / "param.json").write_text(json.dumps(
            {"titleId": "PPSA00000", "defaultLanguage": "en-US",
             "localizedParameters": {"en-US": {"titleName": "Sample Title"}}}))

        result, output, desktop, icon = relink("linux")
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert icon.read_bytes() == image
        fields = entry(desktop)
        assert fields["Name"] == "Sample Title", fields
        assert unquote(unescape(fields["Exec"])) == str(output), fields
        assert unescape(fields["Path"]) == str(work) and unescape(fields["Icon"]) == str(icon), fields
        assert os.name == "nt" or desktop.stat().st_mode & 0o111
        validator = shutil.which("desktop-file-validate")
        if validator:
            checked = subprocess.run([validator, str(desktop)], capture_output=True, text=True)
            assert checked.returncode == 0 and not checked.stdout.strip(), checked.stdout

        if os.name != "nt":
            backups = []
            for sidecar in (icon, desktop):
                backup = sidecar.with_name(sidecar.name + ".backup")
                os.link(sidecar, backup)
                backups.append((sidecar, backup, sidecar.read_bytes()))

            new_image = png(32, 32)
            (app / "sce_sys" / "icon0.png").write_bytes(new_image)
            (app / "sce_sys" / "param.json").write_text(json.dumps(
                {"titleId": "PPSA00000", "defaultLanguage": "en-US",
                 "localizedParameters": {"en-US": {"titleName": "Updated Title"}}}))
            result, output, desktop, icon = relink("linux")
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert icon.read_bytes() == new_image
            assert entry(desktop)["Name"] == "Updated Title"
            assert desktop.stat().st_mode & 0o111
            for sidecar, backup, previous in backups:
                assert backup.read_bytes() == previous, f"Previous {sidecar.suffix} output was overwritten"
                assert not os.path.samefile(sidecar, backup)

        (app / "sce_sys" / "param.json").unlink()
        result, output, desktop, icon = relink("  leading space")
        assert result.returncode == 0, (result.stdout, result.stderr)
        fields = entry(desktop)
        assert unescape(fields["Name"]) == output.stem, fields
        assert unquote(unescape(fields["Exec"])) == str(output), fields

        if sys.platform.startswith("linux"):
            result, output, desktop, icon = relink('special % =$HOME "quote" `tick` \\slash')
            assert result.returncode == 0, (result.stdout, result.stderr)
            fields = entry(desktop)
            prefix = 'sh -c "exec \\\\"\\\\$1\\\\\"" sh '
            assert fields["Exec"].startswith(prefix), fields
            assert unquote(unescape(fields["Exec"][len(prefix):])) == str(output), fields
            if validator:
                checked = subprocess.run([validator, str(desktop)], capture_output=True, text=True)
                assert checked.returncode == 0, (checked.stdout, checked.stderr)
            gio, shell = shutil.which("gio"), shutil.which("sh")
            if gio and shell:
                bin_dir = work / "bin"
                bin_dir.mkdir()
                (bin_dir / "sh").symlink_to(shell)
                marker = work / "launched"
                output.write_text('#!/bin/sh\nprintf "%s\\n%s\\n%s\\n" "$0" "$#" "$PWD" > "$LAUNCH_TEST_OUTPUT"\n')
                output.chmod(0o755)
                environment = dict(os.environ, PATH=str(bin_dir), LAUNCH_TEST_OUTPUT=str(marker))
                launched = subprocess.run([gio, "launch", str(desktop)], env=environment,
                                          capture_output=True, text=True, timeout=10)
                assert launched.returncode == 0, (launched.stdout, launched.stderr)
                deadline = time.monotonic() + 5
                expected = [str(output), "0", str(work)]
                while time.monotonic() < deadline:
                    if marker.exists() and marker.read_text().splitlines() == expected:
                        break
                    time.sleep(0.01)
                assert marker.exists(), "desktop entry did not launch the output"
                assert marker.read_text().splitlines() == expected

        for name, option in (("macos", "--macos"), ("windows.exe", "--windows")):
            result, output, desktop, icon = relink(name, option)
            assert result.returncode == 0, (name, result.stdout, result.stderr)
            assert output.exists() and not desktop.exists() and not icon.exists(), name

        (app / "sce_sys" / "icon0.png").write_bytes(b"not a PNG")
        result, output, desktop, icon = relink("bad-icon")
        assert result.returncode != 0, (result.stdout, result.stderr)
        assert not output.exists() and not desktop.exists() and not icon.exists()
        assert "Invalid icon PNG" in result.stderr, result.stderr


if __name__ == "__main__":
    main()
