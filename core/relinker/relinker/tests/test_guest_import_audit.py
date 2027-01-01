import argparse
import contextlib
import io
import json
import os
from pathlib import Path
import platform
import struct
import subprocess
import sys

from guest_import_fixtures import dynamic, executable, fixture_directory
from test_guest_deferred_dependencies import page_aligned
from test_guest_module_directories import needed_libraries
from test_guest_module_identity import declared_provider
from test_linux_guest_qualified_imports import call_and_exit, host_module

TOOLS = Path(__file__).resolve().parents[4] / "tools"
sys.path[:0] = [str(TOOLS), str(TOOLS / "tests")]
import import_audit
from test_import_audit import build_pe, exporting


HASHED = "9E8ipSX3c9g"
LOADER = "/lib64/ld-linux-x86-64.so.2"


def convert(relinker, work, windows, image, guests):
    for directory in ("libs", "src", "sce_module"):
        (work / directory).mkdir()
    (work / "libs/dummy.prx").write_bytes(build_pe([]) if windows else exporting())
    for filename, guest in guests.items():
        (work / "sce_module" / filename).write_bytes(guest if windows else page_aligned(guest))
    (work / "input.elf").write_bytes(image)
    output = work / ("output.exe" if windows else "output.elf")
    result = subprocess.run([relinker, "--registry", "--windows" if windows else "--skip-syscall-check",
                             work / "input.elf", output], capture_output=True, timeout=15)
    assert result.returncode == 0, (result.stdout, result.stderr)
    return output


def check_audit(work, windows, request, kind, mismatch, fails, filename, weak=False, library="Alias.prx"):
    report = work / "audit.json"
    command = [*sorted(work.glob("*.registry.json")),
               "--libs", work / "libs", "--source", work / "src", "--modules", work / "sce_module", "--json", report]
    if windows:
        command.extend(["--modules", work / "app0/sce_module"])
    with contextlib.redirect_stdout(io.StringIO()) as log:
        code = import_audit.main(list(map(str, command)))
    assert code == int(fails), (request, kind, mismatch, code, log.getvalue())
    data = json.loads(report.read_text(encoding="utf-8"))
    record, = data["imports"]
    assert not data["missing_libraries"] and not data["missing_host_dependencies"], data
    assert (record["library"], record["nid"], record["class"]) == (library, request, kind), record
    assert record["weak"] == weak and record["symbol_mismatch"] == mismatch, record
    assert record["library_mismatch"] == (kind == "implemented"), record
    providers = {filename, filename + ".guest.prx"} if windows else {filename}
    assert set(record["providers"]) == (set() if kind == "absent" else providers), record
    stops = [(Path(s["registry"]).name, s["nid"]) for s in data["stops"] if s["nid"]]
    assert stops == ([("output.registry.json", request)] if fails and not weak else []), stops


def check_identity(relinker, windows, filename, identities, **tags):
    loader = [] if windows else [LOADER]
    for request, export, kind, mismatch, fails in (
            ("shared", "shared", "module", False, False),
            ("shared", HASHED, "module", True, True),
            ("shared", "other", "absent", False, True),
            (HASHED, HASHED, "module", False, False)):
        with fixture_directory("guest-import-audit-") as directory:
            print(f"{filename} {identities} {tags} request={request} export={export}", flush=True)
            work = Path(directory)
            guest = declared_provider(22, identities, symbol=export, **tags)
            image = executable("Alias.prx", request + "#A#B")
            if not windows:
                call_and_exit(image, [0x4a20])
            output = convert(relinker, work, windows, image, {filename: guest})
            result = subprocess.run([*loader, output], cwd=work, capture_output=True, timeout=15)
            if not fails:
                assert result.returncode == 22, result
            elif windows:
                assert result.returncode & 0xffffffff == 0xc0000139, result
                assert b"unresolved ELF import shared from Alias.prx" in result.stderr, result
            else:
                assert result.returncode == 127 and b"undefined symbol: shared" in result.stderr, result
            check_audit(work, windows, request, kind, mismatch, fails, filename)


def check_module_name(relinker, windows):
    for exported in ((True, False) if windows else (True,)):
        with fixture_directory("guest-import-module-") as directory:
            print(f"Module name of a needed library exported={exported}", flush=True)
            work = Path(directory)
            guests = {"aaa.prx": declared_provider(11, ("libOther",)),
                      "physical.prx": declared_provider(22, ("libGuest",), symbol="shared" if exported else "other")}
            image = executable("physical.prx", module_name="libGuest", extra_dependencies=("aaa.prx",))
            if not windows:
                call_and_exit(image, [0x4a20])
            output = convert(relinker, work, windows, image, guests)
            result = subprocess.run([*([] if windows else [LOADER]), output], cwd=work, capture_output=True, timeout=15)
            if exported:
                assert result.returncode == 22, result
            else:
                assert result.returncode & 0xffffffff == 0xc0000139, result
                assert b"unresolved ELF import shared from physical.prx" in result.stderr, result
            check_audit(work, windows, "shared", "module" if exported else "absent", False, not exported, "physical.prx", library="physical.prx")


def host_bridge():
    image = host_module()
    strings = b"\0unused\0bridge.prx\0$ORIGIN/host.prx\0"
    image[0x2200:0x2200 + len(strings)] = strings
    dynamic(image, 0x2000, 176, [(5, 0x2200), (10, len(strings)), (6, 0x2280), (11, 24),
                                 (4, 0x2240), (14, 8), (1, strings.index(b"$ORIGIN"))])
    return image


def check_host_scope(relinker):
    for dependencies, reachable in (((), False), (("host.prx",), True), (("bridge.prx",), True)):
        for weak in (False, True):
            with fixture_directory("guest-import-host-") as directory:
                print(f"Host dependencies={dependencies} weak={weak}", flush=True)
                work = Path(directory)
                guest = declared_provider(22, ("Alias",), symbol=HASHED)
                image = executable("Alias.prx", extra_dependencies=dependencies)
                if weak:
                    image[0x4898 + 4] = 0x22
                    code = b"\x48\x8b\x05" + struct.pack("<i", 0x4a20 - 0x4007)
                    code += bytes.fromhex("48 85 c0 75 07 b8 4d 00 00 00 eb 02 ff d0 89 c7 b8 3c 00 00 00 0f 05")
                    image[0x4000:0x4000 + len(code)] = code
                else:
                    call_and_exit(image, [0x4a20])
                output = convert(relinker, work, False, image, {"Game.prx": guest})
                needed = needed_libraries(output.read_bytes())
                assert needed == ["$ORIGIN/app0/sce_module/Game.prx.guest.prx", *dependencies], needed
                (work / "libs/host.prx").write_bytes(host_module())
                bridge = host_bridge()
                assert needed_libraries(bridge) == ["$ORIGIN/host.prx"]
                (work / "libs/bridge.prx").write_bytes(bridge)
                result = subprocess.run([LOADER, output], cwd=work, capture_output=True, timeout=15)
                if reachable:
                    assert result.returncode == 33, result
                    check_audit(work, False, "shared", "implemented", False, False, "host.prx", weak)
                else:
                    if weak:
                        assert result.returncode == 77, result
                    else:
                        assert result.returncode == 127 and b"undefined symbol: shared" in result.stderr, result
                    check_audit(work, False, "shared", "module", True, True, "Game.prx", weak)


def main():
    if not __debug__:
        sys.exit("guest_import_audit needs Python assertions")
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("relinker", type=Path)
    parser.add_argument("--extended", action="store_true", help="also check alternate guest identities and Linux host reachability")
    args = parser.parse_args()
    if sys.platform not in ("linux", "win32") or platform.machine().lower() not in ("amd64", "x86_64"):
        parser.error("requires x86-64 Linux or Windows")
    relinker = args.relinker.resolve()
    windows = os.name == "nt"
    check_identity(relinker, windows, "Game.prx", ("Alias",))
    check_module_name(relinker, windows)
    if args.extended:
        check_identity(relinker, windows, "Alias.prx", ())
        check_identity(relinker, windows, "Game.prx", ("Alias",), tag=0x6100000d)
        check_identity(relinker, windows, "Game.prx", (), soname="Alias.prx")
        if not windows:
            check_host_scope(relinker)
    print("Guest import audit checks passed")


if __name__ == "__main__":
    main()
