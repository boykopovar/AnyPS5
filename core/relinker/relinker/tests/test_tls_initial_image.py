from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile

from guest_import_fixtures import executable
from test_guest_intel_trampolines import main_fixture
from test_guest_tls import guest_with_tls, static_tls_getter
from test_optional_plt import fixture
from test_tls_function_coverage import pe_bytes_at


def pe_tls_template(pe, size):
    header = struct.unpack_from("<I", pe, 0x3C)[0]
    image_base = struct.unpack_from("<Q", pe, header + 24 + 24)[0]
    tls_rva = struct.unpack_from("<I", pe, header + 24 + 112 + 9 * 8)[0]
    start, = struct.unpack_from("<Q", pe_bytes_at(pe, tls_rva, 8))
    return pe_bytes_at(pe, start - image_base, size)


def pe_base_relocation_rvas(pe):
    header = struct.unpack_from("<I", pe, 0x3C)[0]
    reloc_rva, reloc_size = struct.unpack_from("<II", pe, header + 24 + 112 + 5 * 8)
    raw = pe_bytes_at(pe, reloc_rva, reloc_size)
    rvas = set()
    offset = 0
    while offset + 8 <= len(raw):
        page_rva, block_size = struct.unpack_from("<II", raw, offset)
        if block_size < 8:
            break
        for pos in range(offset + 8, min(offset + block_size, len(raw)), 2):
            entry, = struct.unpack_from("<H", raw, pos)
            if entry >> 12 == 10:
                rvas.add(page_rva + (entry & 0xFFF))
        offset += block_size
    return rvas


def image(guest, kind, windows=False):
    if guest:
        data = static_tls_getter(8, 16) if windows else guest_with_tls(True)
        load_header, tls_header = 120, 232
        tls_offset, tls_address = 0x980, 0x2380
        alternate_offset = 0x990
        load_offset = 0x600
    else:
        data = fixture()
        struct.pack_into("<H", data, 56, 3)
        load_header, tls_header = 64, 176
        tls_offset, tls_address = 0x800, 0x800
        alternate_offset = 0x900
        load_offset = 0
        struct.pack_into("<IIQQQQQQ", data, tls_header,
                         7, 4, tls_offset, tls_address, tls_address, 8, 16, 8)
    if kind == "large-tbss":
        tls_offset = 0x9F8 if guest else 0xFF8
        tls_address = 0x23F8 if guest else 0xFF8
        struct.pack_into("<QQQ", data, tls_header + 8, tls_offset, tls_address, tls_address)
        struct.pack_into("<Q", data, tls_header + 40, 0x40)
    content = struct.pack("<Q", 42)
    data[tls_offset:tls_offset + 8] = content
    if kind in ("same-bytes", "different-bytes", "partial-zero", "partial-nonzero", "zero-bss", "nonzero-bss"):
        struct.pack_into("<Q", data, tls_header + 8, alternate_offset)
        data[alternate_offset:alternate_offset + 8] = content
    if kind == "different-bytes":
        data[alternate_offset + 7] ^= 0x80
    if kind in ("partial-zero", "partial-nonzero"):
        struct.pack_into("<Q", data, load_header + 32, tls_offset - load_offset + 4)
        data[tls_offset:tls_offset + 4] = b"\x2a\x01\x02\x03"
        data[tls_offset + 4:tls_offset + 8] = b"\xff" * 4
        data[alternate_offset:alternate_offset + 8] = b"\x2a\x01\x02\x03\0\0\0\0"
        if kind == "partial-nonzero":
            data[alternate_offset + 7] = 1
    if kind in ("zero-bss", "nonzero-bss"):
        struct.pack_into("<Q", data, load_header + 32, tls_offset - load_offset)
        data[alternate_offset:alternate_offset + 8] = bytes(8)
        if kind == "nonzero-bss":
            data[alternate_offset] = 42
    if kind in ("page-partial-zero", "page-partial-nonzero", "page-zero-bss", "page-nonzero-bss"):
        if guest:
            data.extend(bytes(0x1600 - len(data)))
            struct.pack_into("<QQ", data, load_header + 32, 0x1000, 0x2000)
            page_end_offset = 0x1600
            page_end_address = 0x3000
        else:
            struct.pack_into("<QQ", data, load_header + 32, 0x1000, 0x3000)
            page_end_offset = 0x1000
            page_end_address = 0x1000
        if kind in ("page-partial-zero", "page-partial-nonzero"):
            prefix = b"\x2a\x01\x02\x03\x04\x05\x06\x07"
            data[page_end_offset - 8:page_end_offset] = prefix
            data[alternate_offset:alternate_offset + 16] = prefix + bytes(8)
            if kind == "page-partial-nonzero":
                data[alternate_offset + 15] = 1
            struct.pack_into("<QQQQQ", data, tls_header + 8,
                             alternate_offset, page_end_address - 8, page_end_address - 8, 16, 32)
        else:
            data[alternate_offset:alternate_offset + 16] = bytes(16)
            if kind == "page-nonzero-bss":
                data[alternate_offset + 8] = 1
            struct.pack_into("<QQQQQ", data, tls_header + 8,
                             alternate_offset, page_end_address, page_end_address, 16, 32)
    if kind == "empty":
        struct.pack_into("<Q", data, tls_header + 32, 0)
    return data


def relocated_bss_gap_executable():
    data = fixture()
    data.extend(bytes(0x2100 - len(data)))
    struct.pack_into("<H", data, 56, 3)
    struct.pack_into("<QQ", data, 64 + 32, 0x1000, 0x3000)
    prefix = b"\x2a\x01\x02\x03\x04\x05\x06\x07"
    data[0xFF8:0x1000] = prefix
    data[0x1000:0x1008] = prefix
    data[0x1008:0x2010] = bytes(0x1008)
    struct.pack_into("<IIQQQQQQ", data, 176, 7, 4, 0x1000, 0xFF8, 0xFF8, 0x1010, 0x1020, 8)
    struct.pack_into("<QQq", data, 0x718, 0x2000, 8, 0x210)
    struct.pack_into("<Q", data, 0x400 + 5 * 16 + 8, 48)
    return data


def main():
    relinker = Path(sys.argv[1]).resolve()
    cases = ("mapped", "same-bytes", "different-bytes", "partial-zero",
             "partial-nonzero", "zero-bss", "nonzero-bss",
             "page-partial-zero", "page-partial-nonzero", "page-zero-bss", "page-nonzero-bss",
             "empty", "large-tbss")
    invalid = {"different-bytes", "partial-nonzero", "nonzero-bss", "page-partial-nonzero", "page-nonzero-bss"}
    with tempfile.TemporaryDirectory(prefix="anyps5-tls-image-") as directory:
        work = Path(directory)
        for guest in (False, True):
            for target, options in (("linux", ()), ("windows", ("--windows",)), ("macos", ("--macos",))):
                for kind in cases:
                    case = work / f"{guest}-{target}-{kind}"
                    case.mkdir()
                    source = case / "input.elf"
                    output = case / "output"
                    if guest:
                        modules = case / "sce_module"
                        modules.mkdir()
                        (modules / "tls.prx").write_bytes(image(True, kind, target == "windows"))
                        source.write_bytes(executable("tls.prx") if target == "windows" else main_fixture())
                    else:
                        source.write_bytes(image(False, kind))
                    result = subprocess.run([str(relinker), *options, *(() if guest else ("--skip-sce-module",)),
                                             str(source), str(output)], capture_output=True, text=True, timeout=10)
                    if kind in invalid:
                        assert result.returncode == 2 and "PT_TLS initialization image differs from PT_LOAD memory" in result.stderr, (case.name, result.stdout, result.stderr)
                        assert not output.exists(), case.name
                    else:
                        assert result.returncode == 0 and output.is_file(), (case.name, result.stdout, result.stderr)
                        if target == "windows" and kind in ("page-partial-zero", "page-zero-bss"):
                            pe_path = case / "app0" / "sce_module" / "tls.prx.guest.prx" if guest else output
                            expected_template = (b"\x2a\x01\x02\x03\x04\x05\x06\x07" + bytes(8)
                                                 if kind == "page-partial-zero" else bytes(16))
                            assert pe_tls_template(pe_path.read_bytes(), 16) == expected_template, case.name
                        expected = {"mapped": 42, "same-bytes": 42, "large-tbss": 42, "partial-zero": 0x0302012a,
                                    "page-partial-zero": 0x0302012a, "zero-bss": 0, "page-zero-bss": 0, "empty": 0}
                        if guest and target == "windows" and os.name == "nt" and kind in expected:
                            executed = subprocess.run([str(output)], capture_output=True, timeout=10)
                            assert executed.returncode == expected[kind], (case.name, executed.returncode, executed.stdout, executed.stderr)

        gap_case = work / "exec-windows-relocated-bss-gap"
        gap_case.mkdir()
        gap_source = gap_case / "input.elf"
        gap_output = gap_case / "output.exe"
        gap_source.write_bytes(relocated_bss_gap_executable())
        gap_result = subprocess.run([str(relinker), "--windows", "--skip-sce-module", str(gap_source), str(gap_output)],
                                    capture_output=True, text=True, timeout=10)
        assert gap_result.returncode == 0 and gap_output.is_file(), (gap_result.stdout, gap_result.stderr)
        gap_pe = gap_output.read_bytes()
        header = struct.unpack_from("<I", gap_pe, 0x3C)[0]
        image_base = struct.unpack_from("<Q", gap_pe, header + 24 + 24)[0]
        tls_rva = struct.unpack_from("<I", gap_pe, header + 24 + 112 + 9 * 8)[0]
        template_start, = struct.unpack_from("<Q", pe_bytes_at(gap_pe, tls_rva, 8))
        template_rva = template_start - image_base
        template = pe_bytes_at(gap_pe, template_rva, 0x1010)
        assert template[:8] == b"\x2a\x01\x02\x03\x04\x05\x06\x07"
        assert template[8:0x1008] == bytes(0x1000)
        assert struct.unpack("<Q", template[0x1008:0x1010])[0] == image_base + 0x10210
        assert template_rva + 0x1008 in pe_base_relocation_rvas(gap_pe)
    print("79 executable and guest TLS image cases passed")


if __name__ == "__main__":
    main()
