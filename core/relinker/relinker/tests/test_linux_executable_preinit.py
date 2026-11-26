from pathlib import Path
import platform
import signal
import struct
import sys
import tempfile

from guest_import_fixtures import dynamic
from signal_run import run_without_core_dump
from test_linux_fixed_base import BASE, ENTRY, HIGH_BASE, PT_LOAD, SLOT, dynamic_tags, fixture, headers, relink, relocations

DT_RELASZ = 8
DT_PREINIT_ARRAY = 32
DT_PREINIT_ARRAYSZ = 33
ELFOSABI_NONE = 0
ELFOSABI_GNU = 3
ELFOSABI_FREEBSD = 9
R_X86_64_RELATIVE = 8
PREINIT = (0x40, 0x50)
MARKER = 0x840


def preinit_fixture(preinit_tags, os_abi=ELFOSABI_NONE):
    image = fixture()
    image[7] = os_abi
    tags = [(tag, len(PREINIT) * 24 if tag == DT_RELASZ else value)
            for tag, value in dynamic_tags(image) if tag != 0]
    dynamic(image, 0x4600, 120, tags + preinit_tags)
    for index, callback in enumerate(PREINIT):
        struct.pack_into("<QQq", image, 0x4700 + 24 * index, SLOT + 8 * index, R_X86_64_RELATIVE, callback)

    entry = b"\x83\x3d" + struct.pack("<i", MARKER - ENTRY - 7) + b"\x2a\x75\x01\xcc\x0f\x0b"
    first = b"\xc7\x05" + struct.pack("<iI", MARKER - PREINIT[0] - 10, 41) + b"\xc3"
    second = b"\x83\x05" + struct.pack("<i", MARKER - PREINIT[1] - 7) + b"\x01\xc3"
    for address, code in ((ENTRY, entry), (PREINIT[0], first), (PREINIT[1], second)):
        image[0x4000 + address:0x4000 + address + len(code)] = code
    return image


def main():
    relinker = Path(sys.argv[1]).resolve()
    preinit = [(DT_PREINIT_ARRAY, SLOT), (DT_PREINIT_ARRAYSZ, 16)]
    with tempfile.TemporaryDirectory(prefix="anyps5-executable-preinit-") as directory:
        work = Path(directory)
        for name, base, os_abi, options in (
                ("default", BASE, ELFOSABI_NONE, ()),
                ("fixed", HIGH_BASE, ELFOSABI_GNU, ("--linux-fixed-base", hex(HIGH_BASE))),
                ("lazy", 0, ELFOSABI_NONE, ("--lazy-binding",))):
            result, output = relink(relinker, work, name, preinit_fixture(preinit, os_abi), *options)
            assert result.returncode == 0, (name, result.stdout, result.stderr)
            image = output.read_bytes()
            if sys.platform.startswith("linux") and platform.machine() in ("x86_64", "AMD64"):
                output.chmod(0o755)
                executed = run_without_core_dump([str(output)], capture_output=True, timeout=5)
                assert executed.returncode == -signal.SIGTRAP, (name, executed.returncode, executed.stderr)
            tags = dict(dynamic_tags(image))
            assert tags.get(DT_PREINIT_ARRAY) == base + SLOT, (name, tags)
            assert tags.get(DT_PREINIT_ARRAYSZ) == 16, (name, tags)
            assert relocations(image) == [(base + SLOT + 8 * index, R_X86_64_RELATIVE, base + callback)
                                          for index, callback in enumerate(PREINIT)], name

        for name, tags, os_abi in (
                ("empty", [preinit[0], (DT_PREINIT_ARRAYSZ, 0)], ELFOSABI_NONE),
                ("size-only-empty", [(DT_PREINIT_ARRAYSZ, 0)], ELFOSABI_NONE),
                ("freebsd", preinit, ELFOSABI_FREEBSD)):
            result, output = relink(relinker, work, name, preinit_fixture(tags, os_abi))
            assert result.returncode == 0, (name, result.stdout, result.stderr)
            emitted = dict(dynamic_tags(output.read_bytes()))
            assert emitted.keys().isdisjoint((DT_PREINIT_ARRAY, DT_PREINIT_ARRAYSZ)), (name, emitted)

        for name, tags, diagnostic in (
                ("missing-size", preinit[:1], "DT_PREINIT_ARRAY requires DT_PREINIT_ARRAYSZ"),
                ("missing-address", preinit[1:], "Nonzero DT_PREINIT_ARRAYSZ requires DT_PREINIT_ARRAY")):
            result, output = relink(relinker, work, name, preinit_fixture(tags, ELFOSABI_NONE))
            assert result.returncode == 2 and diagnostic in result.stderr and not output.exists(), result

        load_end = max(header[3] + header[6] for header in headers(fixture()) if header[0] == PT_LOAD)
        for name, address, size, diagnostic in (
                ("partial-entry", SLOT, 15, "DT_PREINIT_ARRAYSZ"),
                ("crossed-load", load_end - 8, 16, "DT_PREINIT_ARRAY")):
            inputs = [(DT_PREINIT_ARRAY, address), (DT_PREINIT_ARRAYSZ, size)]
            result, output = relink(relinker, work, name, preinit_fixture(inputs))
            assert result.returncode == 2 and diagnostic in result.stderr and not output.exists(), result
    print("Linux executable preinitialization test passed")


if __name__ == "__main__":
    main()
