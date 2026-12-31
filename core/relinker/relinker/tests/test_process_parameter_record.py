"""Check that Linux and macOS output record an executable without process parameters and refuse malformed ones."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_linux_program_header_order import DATA, PROCPARAM, RODATA, TEXT, multi_load_fixture, program_headers
from test_macos_output import MachO

PT_OS_PROCPARAM = 0x61000001
ENTRY = 0x10
FIXED_BASE = 0x10000000
TARGETS = {
    "linux": [],
    "linux-fixed": ["--linux-fixed-base", hex(FIXED_BASE)],
    "macos": ["--macos"],
}


def macos_headers(data):
    _, size, offset = MachO(data).sections[("__APS5DATA", "__meta")]
    count, = struct.unpack_from("<Q", data, offset + 0x58)
    assert 0x60 + count * 56 <= size, (count, size)
    return [struct.unpack_from("<IIQQQQQQ", data, offset + 0x60 + index * 56) for index in range(count)]


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-process-parameters-") as directory:
        work = Path(directory)

        def convert(target, name, segments):
            source = work / f"{target}-{name}.elf"
            output = work / f"{target}-{name}"
            image = multi_load_fixture(segments)
            struct.pack_into("<Q", image, 24, ENTRY)
            image[TEXT[2] + ENTRY - TEXT[3]] = 0xC3
            source.write_bytes(image)
            result = subprocess.run([str(relinker), "--skip-sce-module", *TARGETS[target], str(source), str(output)],
                                    capture_output=True, text=True, timeout=30)
            return result, output

        def records(target, name, segments):
            result, output = convert(target, name, segments)
            assert result.returncode == 0, (target, name, result.stdout, result.stderr)
            data = output.read_bytes()
            headers = macos_headers(data) if target == "macos" else program_headers(data)
            return [header for header in headers if header[0] == PT_OS_PROCPARAM]

        kind, flags, offset, address, size, memory, alignment = PROCPARAM
        for target in TARGETS:
            missing = records(target, "missing", [TEXT, RODATA, DATA])
            assert len(missing) == 1 and missing[0][5] == 0 and missing[0][6] == 0, (target, missing)
            present = records(target, "present", [TEXT, RODATA, PROCPARAM, DATA])
            assert len(present) == 1 and present[0][5] == size and present[0][6] == memory, (target, present)
            for name, malformed in (("empty", [(kind, flags, 0, 0, 0, 0, alignment)]),
                                    ("short", [(kind, flags, offset, address, size - 1, memory - 1, alignment)]),
                                    ("duplicate", [PROCPARAM, PROCPARAM])):
                result, _ = convert(target, name, [TEXT, RODATA, *malformed, DATA])
                assert result.returncode != 0 and "Invalid process parameter segment" in result.stderr + result.stdout, \
                    (target, name, result.returncode, result.stdout, result.stderr)
    print("Process parameter record tests passed")


if __name__ == "__main__":
    main()
