from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile

from test_windows_import_modules import consumer

from test_guest_intel_trampolines import PLAIN_SITE, guest_fixture, main_fixture
from test_guest_module_directories import module_with_soname, module_with_symbol, needed_libraries
from test_macos_output import MachO


NEEDED = b"needed.prx"


def executable_with_needed(needed=NEEDED, repeats=1):
    image = main_fixture()
    strings = b"\0" + needed + b"\0"
    image[0x4800:0x4800 + len(strings)] = strings
    tags = []
    for position in range(0x4600, 0x4600 + 0x200, 16):
        tag, value = struct.unpack_from("<qQ", image, position)
        if tag == 0:
            break
        tags.append((tag, value))
    tags = [(5, 0x4800) if tag == 5 else (10, len(strings)) if tag == 10 else (tag, value) for tag, value in tags]
    tags += [(1, 1)] * repeats + [(0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x4600 + index * 16, *tag)
    struct.pack_into("<QQ", image, 120 + 32, len(tags) * 16, len(tags) * 16)
    return image


def module_with_needed(names, entries):
    image = guest_fixture(PLAIN_SITE)
    strings = bytearray(b"\0")
    offsets = []
    for name in names:
        offsets.append(len(strings))
        strings += name + b"\0"
    assert len(strings) <= 0x100
    image[0x900:0x900 + len(strings)] = strings
    tags = [(5, 0x2300), (10, len(strings)), (6, 0x2220), (11, 24),
            (4, 0x2240), (7, 0x2300), (8, 0), (9, 24)]
    tags += [(1, offsets[index]) for index in entries] + [(0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x600 + index * 16, *tag)
    struct.pack_into("<QQ", image, 176 + 32, len(tags) * 16, len(tags) * 16)
    return image


def check_guest_needed(relinker, work):
    first, second = b"libkernel.prx", b"libSceVideoOut.prx"
    cases = (("single", (first,), (0,), [first.decode()]),
             ("adjacent", (first,), (0, 0), [first.decode()]),
             ("separated", (first, second), (0, 1, 0), [first.decode(), second.decode()]),
             ("distinct-offsets", (first, second, first), (0, 1, 2), [first.decode(), second.decode()]))
    for windows in (False, True):
        for label, names, entries, expected in cases:
            case = work / f"guest-{windows}-{label}"
            (case / "prx").mkdir(parents=True)
            source = case / "input.elf"
            source.write_bytes(main_fixture())
            (case / "prx" / "consumer.prx").write_bytes(module_with_needed(names, entries))
            output = case / ("output.exe" if windows else "output.elf")
            result = subprocess.run([str(relinker), *(["--windows"] if windows else []), str(source), str(output)],
                                    capture_output=True, text=True, encoding="utf-8", timeout=30)
            assert result.returncode == 0, (label, windows, result.stdout, result.stderr)
            artifact = case / "app0" / "prx" / "consumer.prx.guest.prx"
            assert artifact.read_bytes().startswith(b"MZ" if windows else b"\x7fELF"), artifact
            if not windows:
                needed = needed_libraries(artifact.read_bytes())
                assert needed == expected, (label, needed)
                needed = needed_libraries(output.read_bytes())
                assert needed == ["$ORIGIN/app0/prx/consumer.prx.guest.prx", *expected], (label, needed)
        for label, invalid in (("empty", b""), ("dollar", b"bad$name.prx")):
            case = work / f"guest-{windows}-{label}"
            (case / "prx").mkdir(parents=True)
            source = case / "input.elf"
            source.write_bytes(main_fixture())
            module = case / "prx" / "consumer.prx"
            module.write_bytes(module_with_needed((first, invalid), (0, 0, 1)))
            output = case / ("output.exe" if windows else "output.elf")
            result = subprocess.run([str(relinker), *(["--windows"] if windows else []), str(source), str(output)],
                                    capture_output=True, text=True, encoding="utf-8", timeout=30)
            assert result.returncode == 2 and f"{module}: Invalid dependency: {invalid.decode()}\n" in result.stderr, result.stderr
            assert not output.exists() and not (case / "app0").exists(), output


def check_needed_outside(relinker, work):
    self_container = bytes.fromhex("4f153d1d") + b"\0" * 60
    sce_module = module_with_symbol(True)
    struct.pack_into("<H", sce_module, 16, 0xFE18)
    message = "Needed module not converted: "

    def convert(case, options=(), needed=NEEDED):
        source = case / "input.elf"
        source.write_bytes(executable_with_needed(needed))
        result = subprocess.run([str(relinker), *options, str(source), str(case / "output.elf")],
                                capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, (case.name, result.stdout, result.stderr)
        return [line for line in result.stdout.splitlines() if line.startswith(message)]

    case = work / "outside-self-root"
    (case / "sce_module").mkdir(parents=True)
    (case / "sce_module" / "wrapped.prx").write_bytes(self_container)
    (case / "needed.prx").write_bytes(self_container)
    assert convert(case) == [message + "needed.prx at needed.prx; add --module-dir ."]

    case = work / "outside-alias-nested"
    (case / "sce_module").mkdir(parents=True)
    (case / "Media" / "Modules").mkdir(parents=True)
    (case / "Media" / "Modules" / "needed.sprx").write_bytes(sce_module)
    (case / "Media" / "Modules" / "needed.prx.guest.prx").write_bytes(sce_module)
    (case / "Media" / "other.prx").write_bytes(sce_module)
    assert convert(case) == [message + "needed.prx at Media/Modules/needed.sprx; add --module-dir Media/Modules"]
    assert convert(case, ["--module-dir", "Media/Modules"]) == []
    assert (case / "app0" / "Media" / "Modules" / "needed.sprx.guest.prx").is_file()

    for scanned, options in (("sce_module", []), ("prx", []), ("Plugins", ["--module-dir", "Plugins"])):
        case = work / f"beneath-scanned-{scanned}"
        nested = f"{scanned}/nested"
        (case / nested).mkdir(parents=True)
        (case / scanned / "needed.prx").write_bytes(self_container)
        (case / nested / "needed.sprx").write_bytes(sce_module)
        assert convert(case, options) == [message + f"needed.prx at {nested}/needed.sprx; add --module-dir {nested}"]
        assert convert(case, [*options, "--module-dir", nested]) == []
        assert (case / "app0" / nested / "needed.sprx.guest.prx").is_file()

    case = work / "oversized-self"
    (case / "sce_module").mkdir(parents=True)
    oversized = case / "sce_module" / "extra.prx"
    with oversized.open("wb") as stream:
        stream.write(self_container)
        stream.truncate((512 << 20) + 1)
    assert convert(case) == []
    result = subprocess.run([str(relinker), "--executable-module", "Unused", str(case / "input.elf"), str(case / "warning.elf")],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0 and "--executable-module Unused matches no needed module" in result.stdout, (result.stdout, result.stderr)
    oversized.rename(case / "sce_module" / "needed.sprx")
    result = subprocess.run([str(relinker), str(case / "input.elf"), str(case / "required.elf")],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode != 0 and "Required SELF module unavailable: needed.prx" in result.stderr, result.stderr
    assert not (case / "required.elf").exists()
    (case / "sce_module" / "needed.prx").write_bytes(sce_module)
    assert convert(case) == []

    case = work / "outside-two-copies"
    (case / "sce_module").mkdir(parents=True)
    for name in ("first", "second"):
        (case / name).mkdir()
        (case / name / "needed.prx").write_bytes(sce_module)
    assert convert(case) == [message + "needed.prx at first/needed.prx; add --module-dir first",
                             message + "needed.prx at second/needed.prx; add --module-dir second"]

    case = work / "outside-not-sce"
    (case / "sce_module").mkdir(parents=True)
    (case / "libs").mkdir()
    (case / "libs" / "needed.prx").write_bytes(module_with_symbol(True))
    (case / "needed.prx").write_text("not ELF")
    (case / "sce_module" / "needed.prx").mkdir()
    assert convert(case) == []

    case = work / "outside-converted"
    (case / "sce_module").mkdir(parents=True)
    (case / "sce_module" / "needed.prx").write_bytes(sce_module)
    (case / "needed.prx").write_bytes(sce_module)
    assert convert(case) == []

    case = work / "outside-skipped"
    case.mkdir()
    (case / "needed.prx").write_bytes(sce_module)
    assert convert(case, ["--skip-sce-module"]) == []

    case = work / "outside-case"
    (case / "sce_module").mkdir(parents=True)
    (case / "Media").mkdir()
    (case / "Media" / "NEEDED.PRX").write_bytes(sce_module)
    assert convert(case) == []
    assert convert(case, ["--windows"]) == [message + "needed.prx at Media/NEEDED.PRX; add --module-dir Media"]

    if os.name != "nt" and os.geteuid() != 0:
        case = work / "outside-unreadable"
        (case / "sce_module").mkdir(parents=True)
        (case / "Media").mkdir()
        (case / "Media" / "needed.prx").write_bytes(sce_module)
        (case / "needed.prx").write_bytes(self_container)
        (case / "needed.prx").chmod(0)
        try:
            assert convert(case) == [message + "needed.prx at Media/needed.prx; add --module-dir Media"]
        finally:
            (case / "needed.prx").chmod(0o644)

    if os.name != "nt":
        case = work / "outside-loops"
        (case / "sce_module").mkdir(parents=True)
        (case / "Media").mkdir()
        (case / "Media" / "needed.prx").write_bytes(sce_module)
        os.symlink("loop", case / "loop")
        os.symlink("needed.prx", case / "needed.prx")
        os.symlink("missing.prx", case / "Media" / "needed.sprx")
        (case / "Media" / "Nested").mkdir()
        os.symlink("..", case / "Media" / "Nested" / "needed.suprx")
        expected = [message + "needed.prx at Media/needed.prx; add --module-dir Media"]
        assert convert(case) == expected
        if os.geteuid() != 0:
            (case / "locked").mkdir()
            (case / "locked" / "needed.prx").write_bytes(sce_module)
            (case / "locked").chmod(0)
            try:
                assert convert(case) == expected
            finally:
                (case / "locked").chmod(0o755)


def check_unavailable_unused(relinker, work):
    kernel, plugin = b"libkernel.prx", b"missingPlugin.prx"

    def convert(label, files, options, module, run_path="$ORIGIN/libs", oversized=False, required=False):
        case = work / f"unavailable-{label}"
        (case / "prx").mkdir(parents=True)
        if files is not None:
            (case / "libs").mkdir(exist_ok=True)
            for name in files:
                (case / "libs" / name).write_bytes(b"")
        source = case / "input.elf"
        source.write_bytes(main_fixture())
        (case / "prx" / "consumer.prx").write_bytes(module)
        if oversized:
            with (case / "prx" / plugin.decode()).open("wb") as stream:
                stream.write(bytes.fromhex("4f153d1d"))
                stream.truncate((512 << 20) + 1)
        output = case / "output.elf"
        result = subprocess.run([str(relinker), "--rpath", run_path, *options, str(source), str(output)],
                                capture_output=True, text=True, encoding="utf-8", timeout=30)
        if required:
            assert result.returncode != 0 and "Required SELF module unavailable: missingPlugin.prx" in result.stderr, result.stderr
            assert not output.exists()
            return
        assert result.returncode == 0, (label, result.stdout, result.stderr)
        artifact = needed_libraries((case / "app0" / "prx" / "consumer.prx.guest.prx").read_bytes())
        hosts = [name for name in needed_libraries(output.read_bytes()) if not name.startswith("$ORIGIN")]
        return artifact, hosts, result.stdout + result.stderr

    unused = module_with_needed((kernel, plugin), (0, 1))
    both = [kernel.decode(), plugin.decode()]
    omit = ["--omit-unavailable-dependencies"]
    (work / "unavailable-library-directory" / "libs" / plugin.decode()).mkdir(parents=True)
    cases = [
        ("absent", ("libkernel.prx",), omit, [kernel.decode()], "it is left out of the needed libraries"),
        ("absent-default", ("libkernel.prx",), [], both, "--omit-unavailable-dependencies leaves it out"),
        ("library-directory", ("libkernel.prx",), omit, [kernel.decode()], "it is left out of the needed libraries"),
        ("present", ("libkernel.prx", "missingPlugin.prx"), omit, both, None),
        ("no-directory", None, omit, both, None),
    ]
    if os.name != "nt":
        libraries = work / "unavailable-library-symlink" / "libs"
        libraries.mkdir(parents=True)
        (libraries / plugin.decode()).symlink_to("realPlugin.prx")
        cases.append(("library-symlink", ("libkernel.prx", "realPlugin.prx"), omit, both, None))
    for label, files, options, expected, message in cases:
        artifact, hosts, output = convert(label, files, options, unused)
        assert artifact == expected and hosts == expected, (label, artifact, hosts)
        assert (message is not None and message in output) or (message is None and "missingPlugin.prx, which" not in output), (label, output)
    for label, first_exists, second_exists, expected_plugin in (
            ("both-runpaths", True, True, False),
            ("missing-first-runpath", False, True, True),
            ("missing-second-runpath", True, False, True)):
        case = work / f"unavailable-{label}"
        (case / "prx").mkdir(parents=True)
        first, second = case / "first", case / "second"
        if first_exists:
            first.mkdir()
        if second_exists:
            second.mkdir()
        provider_directory = first if first_exists else second
        (provider_directory / "libkernel.prx").write_bytes(b"provider")
        source = case / "input.elf"
        source.write_bytes(main_fixture())
        (case / "prx" / "consumer.prx").write_bytes(unused)
        run_path = "$ORIGIN/first:$ORIGIN/second"
        output_path = case / "output.elf"
        result = subprocess.run([str(relinker), "--rpath", run_path, *omit, str(source), str(output_path)],
                                capture_output=True, text=True, encoding="utf-8", timeout=30)
        assert result.returncode == 0, (label, result.stdout, result.stderr)
        artifact = needed_libraries((case / "app0" / "prx" / "consumer.prx.guest.prx").read_bytes())
        hosts = [name for name in needed_libraries(output_path.read_bytes()) if not name.startswith("$ORIGIN")]
        assert (plugin.decode() in artifact) == expected_plugin, (label, artifact)
        assert (plugin.decode() in hosts) == expected_plugin, (label, hosts)
    imported = consumer(plugin.decode(), symbol="CCCCCCCCCCC#A#B", module_name="missingPlugin")
    for options, expected, message in ((omit, [kernel.decode()], "it is left out of the needed libraries"),
                                       ([], both, "--omit-unavailable-dependencies leaves it out")):
        label = "oversized-omit" if options else "oversized-keep"
        artifact, hosts, output = convert(label, ("libkernel.prx",), options, unused, oversized=True)
        assert artifact == expected and hosts == expected and message in output, (label, artifact, hosts, output)
        convert(label + "-imported", (), options, imported, oversized=True, required=True)
    artifact, hosts, output = convert("imported", (), omit, imported)
    assert plugin.decode() in artifact and plugin.decode() in hosts, ("imported", artifact, hosts)
    assert "missingPlugin.prx, which" not in output, ("imported", output)


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-needed-modules-") as directory:
        work = Path(directory)
        check_guest_needed(relinker, work)
        check_needed_outside(relinker, work)
        check_unavailable_unused(relinker, work)

        def convert(case, windows, needed=NEEDED, repeats=1):
            if not (case / "sce_modules").exists():
                (case / "sce_module").mkdir(parents=True, exist_ok=True)
            source = case / "input.elf"
            source.write_bytes(executable_with_needed(needed, repeats))
            output = case / ("output.exe" if windows else "output.elf")
            result = subprocess.run([str(relinker), *(["--windows"] if windows else []), str(source), str(output)],
                                    capture_output=True, text=True, encoding="utf-8", timeout=30)
            return result, output

        for windows in (False, True):
            case = work / f"{windows}-found"
            modules = case / "sce_module"
            modules.mkdir(parents=True)
            (modules / "needed.prx").write_bytes(module_with_symbol(True))
            (case / "Media").mkdir()
            (case / "Media" / "needed.prx").write_text("not ELF")
            result, output = convert(case, windows)
            assert result.returncode == 0, (result.stdout, result.stderr)
            artifact = case / "app0" / "sce_module" / "needed.prx.guest.prx"
            assert artifact.read_bytes().startswith(b"MZ" if windows else b"\x7fELF"), artifact
            assert list((case / "app0").rglob("*.guest.prx")) == [artifact]
            layout = "        |-- sce_module/\n              |-- needed.prx.guest.prx\n"
            assert layout in result.stdout, result.stdout
            for spelling in (os.path.join(".", output.name), os.path.join("..", case.name, output.name)):
                relative = subprocess.run([str(relinker), *(["--windows"] if windows else []), "input.elf", spelling], cwd=case,
                                          capture_output=True, text=True, encoding="utf-8", timeout=30)
                assert relative.returncode == 0 and layout in relative.stdout, (spelling, relative.stdout, relative.stderr)
            if windows and os.name == "nt":
                run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30)
                assert run.returncode == 42, (run.returncode, run.stdout, run.stderr)
            if not windows:
                needed = needed_libraries(output.read_bytes())
                assert needed == ["$ORIGIN/app0/sce_module/needed.prx.guest.prx"], needed

            case = work / f"{windows}-repeated-system"
            result, output = convert(case, windows, b"libSceVideoOut.prx", repeats=2)
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert output.exists(), output

            for directory in ("sce_module", "sce_modules", "prx"):
                case = work / f"{windows}-debug-name-{directory.replace('/', '-')}"
                (case / directory).mkdir(parents=True)
                (case / directory / "needed.prx").write_bytes(module_with_symbol(True))
                result, output = convert(case, windows, b"needed.debug_prx")
                assert result.returncode == 0, (result.stdout, result.stderr)
                artifact = case / "app0" / directory / "needed.prx.guest.prx"
                assert list((case / "app0").rglob("*.guest.prx")) == [artifact], list((case / "app0").rglob("*"))
                if windows and os.name == "nt":
                    run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30)
                    assert run.returncode == 42, (run.returncode, run.stdout, run.stderr)
                if not windows:
                    needed = needed_libraries(output.read_bytes())
                    assert needed == [f"$ORIGIN/app0/{directory}/needed.prx.guest.prx"], needed

            for requested, physical in ((b"needed.suprx", "needed.prx"),
                                        (b"needed.prx", "needed.suprx"),
                                        (b"needed.sprx", "needed.suprx"),
                                        (b"needed.debug_prx", "needed.suprx")):
                case = work / f"{windows}-suprx-alias-{requested.decode()}-{physical}"
                (case / "sce_module").mkdir(parents=True)
                (case / "sce_module" / physical).write_bytes(module_with_symbol(True))
                result, output = convert(case, windows, requested)
                assert result.returncode == 0, (result.stdout, result.stderr)
                artifact = case / "app0" / "sce_module" / (physical + ".guest.prx")
                assert artifact.is_file(), (requested, physical, result.stdout)
                if not windows:
                    needed = needed_libraries(output.read_bytes())
                    assert needed == [f"$ORIGIN/app0/sce_module/{physical}.guest.prx"], needed
                elif os.name == "nt":
                    run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30)
                    assert run.returncode == 42, (run.returncode, run.stdout, run.stderr)

            if windows:
                case = work / "debug-name-case"
                (case / "prx").mkdir(parents=True)
                (case / "prx" / "foo-bar.prx").write_bytes(module_with_symbol(True))
                result, output = convert(case, windows, b"Foo-Bar.debug_prx")
                assert result.returncode == 0, (result.stdout, result.stderr)
                artifact = case / "app0" / "prx" / "foo-bar.prx.guest.prx"
                assert list((case / "app0").rglob("*.guest.prx")) == [artifact], list((case / "app0").rglob("*"))
                if os.name == "nt":
                    run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30)
                    assert run.returncode == 42, (run.returncode, run.stdout, run.stderr)

            case = work / f"{windows}-debug-name-ambiguous"
            (case / "first").mkdir(parents=True)
            (case / "first" / "needed.prx").write_bytes(module_with_symbol(True))
            (case / "first" / "needed.sprx").write_bytes(module_with_symbol(True))
            result, output = convert(case, windows, b"needed.debug_prx")
            assert result.returncode == 0, result.stderr
            assert output.exists(), output
            assert not list((case / "app0").rglob("*.guest.prx"))
            if not windows:
                assert needed_libraries(output.read_bytes()) == ["needed.prx"]

            case = work / f"{windows}-debug-name-soname"
            (case / "sce_module").mkdir(parents=True)
            (case / "sce_module" / "needed.prx").write_bytes(module_with_symbol(True))
            (case / "sce_module" / "needed.sprx").write_bytes(module_with_soname("needed.debug_prx"))
            result, output = convert(case, windows, b"needed.debug_prx")
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert output.exists(), output

            case = work / f"{windows}-debug-name-same-stem"
            (case / "sce_module").mkdir(parents=True)
            (case / "sce_module" / "needed.prx").write_bytes(module_with_symbol(True))
            (case / "sce_module" / "needed.sprx").write_bytes(module_with_symbol(True))
            result, output = convert(case, windows, b"needed.debug_prx")
            assert result.returncode == 2 and "Ambiguous needed module: needed.debug_prx" in result.stderr, (result.stdout, result.stderr)
            assert not output.exists(), output

            case = work / f"{windows}-ambiguous"
            for name in ("first", "second"):
                (case / name).mkdir(parents=True)
                (case / name / "needed.prx").write_bytes(module_with_symbol(True))
            result, output = convert(case, windows)
            assert result.returncode == 0, result.stderr
            assert output.exists(), output
            assert not list((case / "app0").rglob("*.guest.prx"))
            if not windows:
                assert needed_libraries(output.read_bytes()) == ["needed.debug_prx" if "debug-name" in case.name else "needed.prx"]
        case = work / "macos-repeated-system"
        (case / "sce_module").mkdir(parents=True)
        source = case / "input.elf"
        source.write_bytes(executable_with_needed(b"libSceVideoOut.prx", 2))
        result = subprocess.run([str(relinker), "--macos", str(source), str(case / "output")],
                                capture_output=True, text=True, encoding="utf-8", timeout=30)
        assert result.returncode == 0, (result.stdout, result.stderr)
        for needed in (b"libkernel.sprx", b"libkernel.suprx", b"libkernel.debug_prx"):
            case = work / ("macos-console-suffix-" + needed.decode().split(".")[1])
            (case / "sce_module").mkdir(parents=True)
            source = case / "input.elf"
            source.write_bytes(executable_with_needed(needed))
            result = subprocess.run([str(relinker), "--macos", str(source), str(case / "output")],
                                    capture_output=True, text=True, encoding="utf-8", timeout=30)
            assert result.returncode == 0, (result.stdout, result.stderr)
            dylibs = MachO((case / "output").read_bytes()).dylibs
            assert "@rpath/libkernel.prx" in dylibs and "@rpath/libkernel_sys.prx" in dylibs, (needed, dylibs)
            assert not any(name.endswith((".sprx", ".suprx", ".debug_prx")) for name in dylibs), (needed, dylibs)
    print("Guest needed module tests passed")


if __name__ == "__main__":
    main()
