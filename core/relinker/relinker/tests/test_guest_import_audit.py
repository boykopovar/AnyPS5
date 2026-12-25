import json
import os
from pathlib import Path
import subprocess
import sys

from guest_import_fixtures import executable, fixture_directory
from test_guest_deferred_dependencies import page_aligned
from test_guest_module_identity import declared_provider
from test_linux_guest_qualified_imports import call_and_exit

TOOLS = Path(__file__).resolve().parents[4] / "tools"
sys.path[:0] = [str(TOOLS), str(TOOLS / "tests")]
import import_audit
from test_import_audit import build_pe, exporting


def convert(relinker, work, windows, request, export):
    for directory in ("libs", "src", "sce_module"):
        (work / directory).mkdir()
    (work / "libs/dummy.prx").write_bytes(build_pe([]) if windows else exporting())
    guest = declared_provider(22, ("Alias",), symbol=export)
    (work / "sce_module/Game.prx").write_bytes(guest if windows else page_aligned(guest))
    image = executable("Alias.prx", request + "#A#B")
    if not windows:
        call_and_exit(image, [0x4a20])
    (work / "input.elf").write_bytes(image)
    output = work / ("output.exe" if windows else "output.elf")
    subprocess.run([relinker, "--registry", "--windows" if windows else "--skip-syscall-check",
                    work / "input.elf", output], check=True, timeout=15)
    return output


def check_audit(work, windows, request, kind, mismatch, fails):
    report = work / "audit.json"
    command = [*sorted(work.glob("*.registry.json")),
               "--libs", work / "libs", "--source", work / "src", "--modules", work / "sce_module", "--json", report]
    if windows:
        command.extend(["--modules", work / "app0/sce_module"])
    code = import_audit.main(list(map(str, command)))
    assert code == int(fails), (request, kind, mismatch, code)
    data = json.loads(report.read_text(encoding="utf-8"))
    record, = data["imports"]
    assert not data["missing_libraries"] and not data["missing_host_dependencies"], data
    assert (record["library"], record["nid"], record["class"]) == ("Alias.prx", request, kind), record
    assert record["symbol_mismatch"] == mismatch and not record["library_mismatch"], record
    providers = {"Game.prx", "Game.prx.guest.prx"} if windows else {"Game.prx"}
    assert set(record["providers"]) == (providers if kind == "module" else set()), record
    stops = [(Path(s["registry"]).name, s["nid"]) for s in data["stops"] if s["nid"]]
    assert stops == ([("output.registry.json", request)] if fails else []), stops


def main():
    relinker = Path(sys.argv[1]).resolve()
    windows = os.name == "nt"
    loader = [] if windows else ["/lib64/ld-linux-x86-64.so.2"]
    if not __debug__:
        sys.exit("guest_import_audit needs Python assertions")
    hashed = "9E8ipSX3c9g"
    for request, export, kind, mismatch, fails in (
            ("shared", "shared", "module", False, False),
            ("shared", hashed, "module", True, True),
            ("shared", "other", "absent", False, True),
            (hashed, hashed, "module", False, False)):
        with fixture_directory("guest-import-audit-") as directory:
            work = Path(directory)
            output = convert(relinker, work, windows, request, export)
            result = subprocess.run([*loader, output], cwd=work, capture_output=True, timeout=15)
            if not fails:
                assert result.returncode == 22, result
            elif windows:
                assert result.returncode & 0xffffffff == 0xc0000139, result
                assert b"unresolved ELF import shared from Alias.prx" in result.stderr, result
            else:
                assert result.returncode == 127 and b"undefined symbol: shared" in result.stderr, result
            check_audit(work, windows, request, kind, mismatch, fails)


if __name__ == "__main__":
    main()
