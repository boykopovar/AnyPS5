from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_guest_intel_trampolines import PLAIN_SITE, guest_fixture, main_fixture, pe_sections


PT_GNU_EH_FRAME = 0x6474E550
SEARCH_HEADER = bytes.fromhex("01 1b 03 3b 04 00 00 00 00 00 00 00")


def with_eh_frame(image, offset, address, size):
    table, = struct.unpack_from("<Q", image, 32)
    count, = struct.unpack_from("<H", image, 56)
    slot = table + count * 56
    assert image[slot:slot + 56] == bytes(56), slot
    struct.pack_into("<IIQQQQQQ", image, slot, PT_GNU_EH_FRAME, 4, offset, address, address, size, size, 4)
    struct.pack_into("<H", image, 56, count + 1)
    if size:
        assert image[offset:offset + size] == bytes(size), offset
        image[offset:offset + size] = SEARCH_HEADER
    return image


def eh_metadata(data):
    sections = pe_sections(data)
    first = next(rva for name, rva, _, _, _ in sections if name == b".elf0")
    return [struct.unpack_from("<I", data, raw_offset)[0] - first
            for name, _, _, raw_offset, _ in sections if name == b".ehmeta"]


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-windows-empty-eh-frame-") as directory:
        work = Path(directory)

        def convert(label, executable, module):
            case = work / label
            (case / "prx").mkdir(parents=True)
            source = case / "input.elf"
            source.write_bytes(executable)
            (case / "prx" / "sample.prx").write_bytes(module)
            output = case / "output.exe"
            result = subprocess.run([str(relinker), "--windows", str(source), str(output)],
                                    capture_output=True, text=True, timeout=30)
            assert result.returncode == 0, (label, result.stdout, result.stderr)
            artifact = case / "app0" / "prx" / "sample.prx.guest.prx"
            return eh_metadata(output.read_bytes()), eh_metadata(artifact.read_bytes())

        plain_module = guest_fixture(PLAIN_SITE)
        assert convert("absent", main_fixture(), plain_module) == ([], [])
        assert convert("executable", with_eh_frame(main_fixture(), 0, 0, 0), plain_module) == ([], [])
        assert convert("module", main_fixture(), with_eh_frame(guest_fixture(PLAIN_SITE), 0, 0, 0)) == ([], [])
        executable = with_eh_frame(main_fixture(), 0x4980, 0x4980, len(SEARCH_HEADER))
        module = with_eh_frame(guest_fixture(PLAIN_SITE), 0x980, 0x2380, len(SEARCH_HEADER))
        assert convert("present", executable, module) == ([0x980], [0x1380])
    print("Windows empty exception frame header checks passed")


if __name__ == "__main__":
    main()
