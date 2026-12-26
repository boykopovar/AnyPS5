import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_guest_intel_trampolines import main_fixture
from test_guest_symbol_names import guest_module, importing_executable
from test_needed_libraries import executable_with_dependencies
from test_windows_import_modules import consumer, provider

RELA = 0x900
RELASZ = 0x668
PLT = 0x940
GLOB_DAT = 6
JUMP_SLOT = 7


def libc_module():
    image = guest_module([("AAAAAAAAAAA#A#A", True), ("BBBBBBBBBBB#B#B", False), ("CCCCCCCCCCC#C#C", False), ("EEEEEEEEEEE", True)])
    image[0x880 + 3 * 24 + 4] = 0x22
    relocations = [(0x2380, 2, GLOB_DAT), (0x2388, 3, GLOB_DAT)]
    for index, (target, symbol, kind) in enumerate(relocations):
        struct.pack_into("<QQq", image, RELA + index * 24, target, (symbol << 32) | kind, 0)
    struct.pack_into("<Q", image, RELASZ, len(relocations) * 24)
    struct.pack_into("<QQq", image, PLT, 0x2390, (3 << 32) | JUMP_SLOT, 0)
    for index, tag in enumerate([(23, 0x2340), (2, 24), (20, 7), (0, 0)], 8):
        struct.pack_into("<qQ", image, 0x600 + index * 16, *tag)
    struct.pack_into("<QQ", image, 208, 12 * 16, 12 * 16)
    return image


def convert(relinker, case, options, sibling=True, registry=True):
    (case / "sce_module").mkdir(parents=True)
    source = case / "input.elf"
    source.write_bytes(main_fixture() if "--windows" in options else importing_executable(["AAAAAAAAAAA#A#A", "DDDDDDDDDDD#D#D"]))
    (case / "sce_module" / "libc.prx").write_bytes(libc_module())
    if sibling:
        (case / "sce_module" / "other.prx").write_bytes(guest_module([("BBBBBBBBBBB#B#B", True), ("EEEEEEEEEEE", True)]))
    output = case / "output.elf"
    result = subprocess.run([str(relinker), *(["--registry"] if registry else []), *options, str(source), str(output)], capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (options, result.stdout, result.stderr)
    return output


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def entry(nid, offset):
    result = {"nid": nid, "library": "", "targetOffset": offset}
    if nid == "CCCCCCCCCCC":
        result["weak"] = True
    return result


def declared_imports(relinker, case, options, guest_owner):
    modules = case / "sce_module"
    modules.mkdir(parents=True)
    (modules / ("libHost.prx" if guest_owner else "other.prx")).write_bytes(guest_module([("CCCCCCCCCCC", True)]))
    image = consumer("libHost.prx", symbol="CCCCCCCCCCC#A#B", module_name="libHost")
    struct.pack_into("<QQq", image, RELA + 24, 0x2398, 1 << 32, 0)
    struct.pack_into("<Q", image, RELASZ, 48)
    struct.pack_into("<QQq", image, PLT, 0x2390, (1 << 32) | JUMP_SLOT, 0)
    for index, tag in enumerate([(23, 0x2340), (2, 24), (20, 7), (0, 0)], 11):
        struct.pack_into("<qQ", image, 0x600 + index * 16, *tag)
    struct.pack_into("<QQ", image, 208, 15 * 16, 15 * 16)
    (modules / "consumer.prx").write_bytes(image)
    source = case / "input.elf"
    source.write_bytes(main_fixture())
    output = case / "output.elf"
    result = subprocess.run([str(relinker), "--registry", *options, str(source), str(output)],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (options, result.stdout, result.stderr)
    actual = read(case / "output.consumer.prx.guest.prx.registry.json")
    expected = [] if guest_owner else [{"nid": "CCCCCCCCCCC", "library": "libHost.prx", "targetOffset": offset}
                                      for offset in ("0x2320", "0x2390")]
    assert actual == expected, (options, guest_owner, actual, expected)


def windows_guest_libc(relinker, case, first, second):
    modules = case / "sce_module"
    modules.mkdir(parents=True)
    (modules / "LibC.prx").write_bytes(provider(21))
    (modules / "consumer.prx").write_bytes(consumer("libSceLibcInternal.prx", module_name="libSceLibcInternal"))
    source = case / "input.elf"
    source.write_bytes(executable_with_dependencies([first, "consumer"]))
    options = []
    if second:
        (case / "picker.bin").write_bytes(executable_with_dependencies([second, "consumer"]))
        options = ["--executable", "picker.bin"]
    result = subprocess.run([str(relinker), "--registry", "--windows", *options, str(source), str(case / "output.exe")],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (result.stdout, result.stderr)
    record, = read(case / "output.consumer.prx.guest.prx.registry.json")
    expected = "LibC.prx.guest.prx" if first == "libc" and second in (None, "libc") else None
    assert record.get("guestLibcFallback") == expected, (first, second, record)


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-guest-registry-") as directory:
        work = Path(directory)
        for index, (first, second) in enumerate((("libc", None), ("LibC", None), ("libc", "LibC"), ("LibC", "libc"), ("libc", "libc"))):
            windows_guest_libc(relinker, work / f"internal-{index}", first, second)
        for name, options in (("linux", []), ("windows", ["--windows"]), ("macos", ["--macos"])):
            for guest_owner in (False, True):
                declared_imports(relinker, work / f"declared-{name}-{guest_owner}", options, guest_owner)
        for name, options in (("linux", []), ("windows", ["--windows"])):
            output = convert(relinker, work / name, options)
            libc = read(output.parent / "output.libc.prx.guest.prx.registry.json")
            assert libc == [entry("CCCCCCCCCCC", "0x2388"), entry("CCCCCCCCCCC", "0x2390")], (name, libc)
            other = read(output.parent / "output.other.prx.guest.prx.registry.json")
            assert other == [], (name, other)
            assert read(output.with_suffix(".needed.json")) == []
            assert read(output.parent / "output.libc.prx.guest.prx.needed.json") == []
            main_nids = [item["nid"] for item in read(output.parent / "output.registry.json")]
            expected = [] if options else ["AAAAAAAAAAA#A#A", "DDDDDDDDDDD#D#D"]
            assert main_nids == expected, (name, main_nids)

            alone = convert(relinker, work / (name + "-alone"), options, sibling=False)
            libc = read(alone.parent / "output.libc.prx.guest.prx.registry.json")
            assert libc == [entry("BBBBBBBBBBB", "0x2380"), entry("CCCCCCCCCCC", "0x2388"), entry("CCCCCCCCCCC", "0x2390")], (name, libc)

            plain = convert(relinker, work / (name + "-plain"), options, registry=False)
            written = sorted(path.name for path in plain.parent.glob("*.registry.json"))
            assert written == [], (name, written)
            assert list(plain.parent.glob("*.needed.json")) == [], name
    print("Guest module registry tests passed")


if __name__ == "__main__":
    main()
