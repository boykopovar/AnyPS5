"""Check the branches beside an AMD-only instruction with --to-intel, in code mapped at 0 and at 2^63."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_to_rosetta import executable

EXTRQ = bytes.fromhex("660f78c10808")
INTO_EXTRQ = -7
BELOW_CODE = -0x40
HIGH = 1 << 63


def image(branch=0):
    return executable(EXTRQ + b"\xeb" + struct.pack("<b", branch) + b"\xc3")


def executable_image(branch=BELOW_CODE):
    elf = image(branch)
    entry, load, dynamic = 24, 64 + 16, 64 + 56 + 16
    strings, symbols, relocations = 0x4608, 0x4628, 0x4648
    for field in (entry, load, load + 8, dynamic, dynamic + 8, strings, symbols, relocations):
        address, = struct.unpack_from("<Q", elf, field)
        struct.pack_into("<Q", elf, field, HIGH + address)
    return elf


def main():
    relinker = Path(sys.argv[1]).resolve()
    replaced = "Intel substitution: EXTRQ at 0x4010 (6 bytes)"
    refused = "Branch enters an AMD-only instruction (offset 0x4011)"
    with tempfile.TemporaryDirectory(prefix="anyps5-branch-targets-") as directory:
        source = Path(directory) / "input.elf"
        output = Path(directory) / "output"
        for name, elf, options, code, message in (
            ("low", image(), (), 0, replaced),
            ("low, into the instruction", image(INTO_EXTRQ), (), 2, refused),
            ("high, below the code", executable_image(), ("--windows",), 0, replaced),
            ("high, into the instruction", executable_image(INTO_EXTRQ), ("--windows",), 2, refused),
        ):
            source.write_bytes(elf)
            output.unlink(missing_ok=True)
            result = subprocess.run([str(relinker), "--skip-sce-module", "--to-intel", *options, str(source), str(output)],
                                    capture_output=True, text=True, timeout=10)
            assert result.returncode == code and message in result.stdout + result.stderr, (name, result)
            assert output.exists() == (code == 0), name
            assert code or EXTRQ not in output.read_bytes(), name
    print("Branch target tests beside an AMD-only instruction passed")


if __name__ == "__main__":
    main()
