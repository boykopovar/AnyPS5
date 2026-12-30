"""An executable's R_X86_64_DTPMOD64 and R_X86_64_DTPOFF64 against a named, undefined STT_TLS symbol
that a guest module exports. The Windows image imports the pair from the provider's `.tlsrefs` export:
the module word is the address of the provider's PE `_tls_index`, which the built-in __tls_get_addr
reads, and the offset word is the export's st_value plus the addend, as FreeBSD 11.4 rtld computes it.
The converted executable runs natively and returns the byte __tls_get_addr finds. An import without
exactly one STT_TLS guest export among the declared providers, a weak one, R_X86_64_TPOFF64, a DTPMOD64
addend, a slot that crosses the executable's PT_TLS template and the macOS output are rejected."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from guest_import_fixtures import dynamic
from test_guest_intel_trampolines import main_fixture
from test_guest_tls_export_references import provider

GLOB_DAT, DTPMOD64, DTPOFF64, TPOFF64 = 6, 16, 17, 18
GOT = 0x4a20
FIRST = bytes((11, 12, 13, 14, 15, 16, 42, 18))
SECOND = bytes(range(91, 99))
VALUE = 2
UNSUPPORTED = "Imported TLS relocation {} is not supported for this target (offset {:#x})"
REQUIRED = "Windows executable TLS import requires a guest TLS export: tls_value"


def exporter(template, tls=True, name=b"tls_value"):
    """A guest module whose PT_TLS template holds the given bytes and which exports the named STT_TLS
    symbol at offset VALUE in it, or an STT_OBJECT of that name."""
    image = provider(tls)
    image[0x980:0x988] = template
    image[0x801:0x801 + len(name)] = name
    if tls:
        struct.pack_into("<QQ", image, 0x898 + 8, VALUE, 1)
    return image


def importer(symbol=b"tls_value#A#B", owner=b"a.prx", needed=(b"a.prx",), info=0x16, offset_kind=DTPOFF64,
             module_addend=0, addend=4, template=False):
    """An executable that returns the byte __tls_get_addr finds for its DTPMOD64/DTPOFF64 pair against
    the imported symbol, with an optional PT_TLS template ending inside the offset slot."""
    image = main_fixture()
    struct.pack_into("<I", image, 68, 7)
    if template:
        struct.pack_into("<IIQQQQQQ", image, 64 + 2 * 56, 7, 4, GOT + 16, GOT + 16, GOT + 16, 4, 8, 8)
    strings = b"\0"
    offsets = []
    for value in (b"vNe1w4diLCs", symbol, owner, *needed):
        offsets.append(len(strings))
        strings += value + b"\0"
    image[0x4800:0x4800 + len(strings)] = strings
    struct.pack_into("<IIIIII", image, 0x4840, 1, 3, 1, 0, 2, 0)
    struct.pack_into("<IBBHQQ", image, 0x4898, offsets[0], 0x12, 0, 0, 0, 0)
    struct.pack_into("<IBBHQQ", image, 0x48b0, offsets[1], info, 0, 0, 0, 0)
    relocations = ((1, GLOB_DAT, 0), (2, DTPMOD64, module_addend), (2, offset_kind, addend))
    for index, (entry, kind, value) in enumerate(relocations):
        struct.pack_into("<QQq", image, 0x4900 + index * 24, GOT + index * 8, entry << 32 | kind, value)
    tags = [(5, 0x4800), (10, len(strings)), (6, 0x4880), (11, 24), (4, 0x4840), (7, 0x4900),
            (8, len(relocations) * 24), (9, 24), (0x61000045, (1 << 48) | offsets[2])]
    tags += [(1, offset) for offset in offsets[3:]]
    dynamic(image, 0x4600, 120, tags)
    code = b"\x48\x83\xec\x08\x48\x8d\x3d" + struct.pack("<i", GOT + 8 - 0x400b)
    code += b"\xff\x15" + struct.pack("<i", GOT - 0x4011) + b"\x0f\xb6\x00\x48\x83\xc4\x08\xc3"
    image[0x4000:0x4000 + len(code)] = code
    return image


def relink(relinker, case, source, modules, *flags):
    for name, image in modules.items():
        directory = case / "sce_module"
        directory.mkdir(parents=True, exist_ok=True)
        (directory / name).write_bytes(image)
    case.mkdir(parents=True, exist_ok=True)
    (case / "input.elf").write_bytes(source)
    output = case / "output.exe"
    result = subprocess.run([str(relinker), *flags, str(case / "input.elf"), str(output)],
                            capture_output=True, text=True, timeout=20)
    return result, output


def main():
    relinker = Path(sys.argv[1]).resolve()
    both = {"a.prx": exporter(FIRST), "b.prx": exporter(SECOND)}
    one = {"a.prx": exporter(FIRST), "b.prx": exporter(SECOND, name=b"tls_other")}
    passing = (("scoped", importer(), both, FIRST[VALUE + 4]),
               ("scoped-second", importer(owner=b"b.prx", needed=(b"a.prx", b"b.prx")), both, SECOND[VALUE + 4]),
               ("unscoped", importer(symbol=b"tls_value", addend=-1), one, FIRST[VALUE - 1]))
    failing = (
        ("tpoff", importer(offset_kind=TPOFF64), both, ("--windows",), UNSUPPORTED.format(TPOFF64, GOT + 16)),
        ("macos", importer(), both, ("--macos",), UNSUPPORTED.format(DTPMOD64, GOT + 8)),
        ("weak", importer(info=0x26), both, ("--windows",),
         f"Weak imported TLS relocation 16 is not supported for this target (offset {GOT + 8:#x})"),
        ("module-addend", importer(module_addend=1), both, ("--windows",),
         f"DTPMOD64 relocation has a nonzero addend (offset {GOT + 8:#x})"),
        ("template", importer(template=True), both, ("--windows",),
         "Runtime-bound executable TLS template relocation is not supported"),
        ("object-export", importer(), {"a.prx": exporter(FIRST, tls=False)}, ("--windows",),
         "Guest import/export type mismatch: tls_value"),
        ("no-export", importer(), {"a.prx": exporter(FIRST, name=b"tls_other")}, ("--windows",), REQUIRED),
        ("other-module", importer(owner=b"b.prx", needed=(b"a.prx", b"b.prx")), one, ("--windows",), REQUIRED),
        ("ambiguous", importer(symbol=b"tls_value"), both, ("--windows",),
         "Ambiguous guest import after stripping #: tls_value"),
        ("no-modules", importer(), {}, ("--windows", "--skip-sce-module"), UNSUPPORTED.format(DTPMOD64, GOT + 8)),
    )
    with tempfile.TemporaryDirectory(prefix="anyps5-windows-exec-tls-import-") as directory:
        work = Path(directory)
        for name, source, modules, expected in passing:
            result, output = relink(relinker, work / name, source, modules, "--windows")
            assert result.returncode == 0 and output.exists(), (name, result.stdout, result.stderr)
            assert (work / name / "app0" / "sce_module" / "a.prx.guest.prx").exists(), name
            if os.name == "nt":
                run = subprocess.run([str(output)], capture_output=True, timeout=20)
                assert run.returncode == expected, (name, run.returncode, expected, run.stdout, run.stderr)
        for name, source, modules, flags, message in failing:
            result, output = relink(relinker, work / name, source, modules, *flags)
            assert result.returncode == 2 and message in result.stderr, (name, result.returncode, result.stderr)
            assert not output.exists() and not (work / name / "app0").exists(), name
    print("Windows executable TLS import tests passed")


if __name__ == "__main__":
    main()
