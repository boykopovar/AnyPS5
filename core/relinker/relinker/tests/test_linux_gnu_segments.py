"""Check Linux output preserves GNU stack and RELRO program headers."""

from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile

from signal_run import run_without_core_dump
from test_linux_load_alignment import fixture

PT_GNU_STACK = 0x6474E551
PT_GNU_RELRO = 0x6474E552
PT_SCE_VERSION = 0x6FFFFF01
DEFAULT_BASE = 0x400000
BASE = 0x800000


def image():
    elf = fixture()
    struct.pack_into("<H", elf, 56, 10)
    struct.pack_into("<I", elf, 68, 7)
    for index in range(2, 10):
        struct.pack_into("<IIQQQQQQ", elf, 64 + index * 56, PT_SCE_VERSION, 0, 0, 0, 0, 0, 0, 1)
    struct.pack_into("<IIQQQQQQ", elf, 64 + 2 * 56, PT_GNU_STACK, 6, 0, 0, 0, 0, 0, 16)
    struct.pack_into("<IIQQQQQQ", elf, 64 + 3 * 56, PT_GNU_RELRO, 4, 0x4500, 0x500, 0x500, 0x100, 0x100, 1)
    return elf


def headers(elf):
    offset, = struct.unpack_from("<Q", elf, 0x20)
    entry_size, count = struct.unpack_from("<HH", elf, 0x36)
    return [struct.unpack_from("<IIQQQQQQ", elf, offset + index * entry_size) for index in range(count)]


def executable_image(relro_memory_size):
    elf = image()
    struct.pack_into("<Q", elf, 24, 0x10)
    elf[0x4010] = 0xcc
    struct.pack_into("<IIQQQQQQ", elf, 64 + 4 * 56, 1, 6, 0x5000, 0x4000, 0x4000, 0x1000, 0x4000, 0x1000)
    struct.pack_into("<IIQQQQQQ", elf, 64 + 3 * 56, PT_GNU_RELRO, 4, 0x5000, 0x4000, 0x4000, 0x1000, relro_memory_size, 1)
    return elf


def lazy_plt_image(slots, relro_start=0x4100, relro_size=0x1100):
    elf = executable_image(0x4000)
    elf.extend(bytes(0x1000))
    struct.pack_into("<IIQQQQQQ", elf, 64 + 4 * 56, 1, 6, 0x5000, 0x4000, 0x4000, 0x4000, 0x4000, 0x1000)
    struct.pack_into("<IIQQQQQQ", elf, 64 + 5 * 56, 1, 6, 0x3000, 0x3000, 0x3000, 0x1000, 0x1000, 0x1000)
    struct.pack_into("<IIQQQQQQ", elf, 64 + 3 * 56, PT_GNU_RELRO, 4,
                     relro_start + 0x1000, relro_start, relro_start, relro_size, relro_size, 1)
    strings = b"\0getpid\0libc.so.6\0"
    elf[0x4800:0x4800 + len(strings)] = strings
    struct.pack_into("<IBBHQQ", elf, 0x4918, 1, 0x12, 0, 0, 0, 0)
    struct.pack_into("<IIIII", elf, 0x4a00, 1, 2, 1, 0, 0)
    tags = [(5, 0x800), (10, len(strings)), (6, 0x900), (11, 24), (4, 0xa00),
            (1, 8), (3, 0x7000), (20, 7), (23, 0xb00), (2, 24 * len(slots)), (0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", elf, 0x4600 + index * 16, *tag)
    struct.pack_into("<QQ", elf, 120 + 32, len(tags) * 16, len(tags) * 16)
    elf[0x4010:0x4016] = b"\xe8\x0b\0\0\0\xcc"
    for index, slot in enumerate(slots):
        struct.pack_into("<QQq", elf, 0x4b00 + index * 24, slot, (1 << 32) | 7, 0)
        stub = 0x20 + index * 16
        elf[0x4000 + stub:0x4000 + stub + 16] = (
            b"\xff\x25" + struct.pack("<i", slot - stub - 6)
            + b"\x68" + struct.pack("<I", index)
            + b"\xe9" + struct.pack("<i", 0x80 - stub - 16))
        struct.pack_into("<Q", elf, slot + (0x1000 if slot >= 0x4000 else 0), stub + 6)
    elf[0x4080:0x408c] = (b"\xff\x35" + struct.pack("<i", 0x7008 - 0x86)
                             + b"\xff\x25" + struct.pack("<i", 0x7010 - 0x8c))
    return elf


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-linux-gnu-segments-") as directory:
        work = Path(directory)
        source = work / "input.elf"
        source.write_bytes(image())
        for name, options, base, keeps_relro in (("default", [], DEFAULT_BASE, True), ("fixed", ["--linux-fixed-base", hex(BASE)], BASE, True), ("lazy", ["--lazy-binding"], 0, True)):
            output = work / (name + ".elf")
            result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)],
                                    capture_output=True, text=True, timeout=20)
            assert result.returncode == 0, (result.stdout, result.stderr)
            found = {header[0]: header for header in headers(output.read_bytes())}
            assert PT_GNU_STACK in found, "PT_GNU_STACK was dropped"
            assert (PT_GNU_RELRO in found) == keeps_relro, "PT_GNU_RELRO presence does not match the binding mode"
            stack = found[PT_GNU_STACK]
            assert stack[1] == 6 and stack[2:6] == (0, 0, 0, 0), stack
            if keeps_relro:
                relro = found[PT_GNU_RELRO]
                assert relro[3:5] == (0x500 + base, 0x500 + base), relro
                assert relro[5:7] == (0x100, 0x100), relro

        slot_cases = (("before", (0x3ff8,), True),
                      ("rounded-start", (0x4000,), False),
                      ("inside", (0x4800,), False),
                      ("last", (0x4ff8,), False),
                      ("end", (0x5000,), True),
                      ("trailing-page", (0x5100,), True),
                      ("after", (0x6000,), True),
                      ("mixed", (0x6000, 0x4800), False))
        for name, slots, lazy_keeps_relro in slot_cases:
            for options, mode in (([], "eager"), (["--lazy-binding"], "lazy"),
                                  (["--linux-fixed-base", hex(BASE)], "fixed")):
                source.write_bytes(lazy_plt_image(slots))
                output = work / f"slots-{name}-{mode}.elf"
                result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)],
                                        capture_output=True, text=True, timeout=20)
                assert result.returncode == 0, (name, mode, result.stdout, result.stderr)
                found = {header[0]: header for header in headers(output.read_bytes())}
                assert (PT_GNU_RELRO in found) == (mode != "lazy" or lazy_keeps_relro), (name, mode, found)
                if sys.platform.startswith("linux") and name in ("rounded-start", "end", "after"):
                    output.chmod(output.stat().st_mode | 0o111)
                    execution = run_without_core_dump([str(output)], capture_output=True, text=True, timeout=20)
                    assert execution.returncode == -signal.SIGTRAP, (name, mode, execution.returncode, execution.stderr)

        source.write_bytes(lazy_plt_image((0x4800,), relro_size=0x100))
        output = work / "empty-protected-range.elf"
        result = subprocess.run([str(relinker), "--skip-sce-module", "--lazy-binding", str(source), str(output)],
                                capture_output=True, text=True, timeout=20)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert PT_GNU_RELRO in {header[0] for header in headers(output.read_bytes())}

        dropped_stack = image()
        struct.pack_into("<IIQQQQQQ", dropped_stack, 64 + 2 * 56, PT_SCE_VERSION, 0, 0, 0, 0, 0, 0, 1)
        source.write_bytes(dropped_stack)
        output = work / "synthesized.elf"
        result = subprocess.run([str(relinker), "--skip-sce-module", str(source), str(output)],
                                capture_output=True, text=True, timeout=20)
        assert result.returncode == 0, (result.stdout, result.stderr)
        found = {header[0]: header for header in headers(output.read_bytes())}
        assert found[PT_GNU_STACK] == (PT_GNU_STACK, 6, 0, 0, 0, 0, 0, 16), found
        assert found[PT_GNU_RELRO][3:5] == (0x500 + DEFAULT_BASE, 0x500 + DEFAULT_BASE), found

        duplicate_stack = image()
        struct.pack_into("<IIQQQQQQ", duplicate_stack, 64 + 4 * 56, PT_GNU_STACK, 7, 0, 0, 0, 0, 0, 16)
        source.write_bytes(duplicate_stack)
        output = work / "duplicate-stack.out"
        result = subprocess.run([str(relinker), "--skip-sce-module", str(source), str(output)],
                                capture_output=True, text=True, timeout=20)
        assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
        assert output.exists(), "output not written for two PT_GNU_STACK segments"
        found_stacks = [header for header in headers(output.read_bytes()) if header[0] == PT_GNU_STACK]
        assert len(found_stacks) == 1, found_stacks
        assert found_stacks[0] == (PT_GNU_STACK, 7, 0, 0, 0, 0, 0, 16), found_stacks[0]

        if sys.platform.startswith("linux"):
            for options, mode in (([], "default"), (["--linux-fixed-base", hex(BASE)], "fixed"),
                                  (["--lazy-binding"], "lazy")):
                for relro_memory_size, keeps_relro in ((0x4000, True), (0x8000, False)):
                    source.write_bytes(executable_image(relro_memory_size))
                    output = work / f"execute-{mode}-{relro_memory_size:x}.elf"
                    result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)],
                                            capture_output=True, text=True, timeout=20)
                    assert result.returncode == 0, (result.stdout, result.stderr)
                    found = {header[0]: header for header in headers(output.read_bytes())}
                    assert (PT_GNU_RELRO in found) == keeps_relro, "PT_GNU_RELRO was kept without writable load coverage"
                    output.chmod(output.stat().st_mode | 0o111)
                    execution = run_without_core_dump([str(output)], capture_output=True, text=True, timeout=20)
                    assert execution.returncode == -signal.SIGTRAP, (execution.returncode, execution.stdout, execution.stderr)

            protected = executable_image(0x4000)
            protected[0x4010:0x4018] = b"\xc6\x05\xe9\x3f\0\0\x01\xcc"
            source.write_bytes(protected)
            output = work / "execute-lazy-protected.elf"
            result = subprocess.run([str(relinker), "--skip-sce-module", "--lazy-binding", str(source), str(output)],
                                    capture_output=True, text=True, timeout=20)
            assert result.returncode == 0, (result.stdout, result.stderr)
            output.chmod(output.stat().st_mode | 0o111)
            execution = run_without_core_dump([str(output)], capture_output=True, text=True, timeout=20)
            assert execution.returncode == -signal.SIGSEGV, (execution.returncode, execution.stderr)

            synthesized_executable = executable_image(0x4000)
            struct.pack_into("<IIQQQQQQ", synthesized_executable, 64 + 2 * 56, PT_SCE_VERSION, 0, 0, 0, 0, 0, 0, 1)
            source.write_bytes(synthesized_executable)
            output = work / "execute-synthesized-stack.elf"
            result = subprocess.run([str(relinker), "--skip-sce-module", str(source), str(output)],
                                    capture_output=True, text=True, timeout=20)
            assert result.returncode == 0, (result.stdout, result.stderr)
            found = {header[0]: header for header in headers(output.read_bytes())}
            assert found[PT_GNU_STACK] == (PT_GNU_STACK, 6, 0, 0, 0, 0, 0, 16), found
            assert found[PT_GNU_RELRO][3:5] == (0x4000 + DEFAULT_BASE, 0x4000 + DEFAULT_BASE), found
            output.chmod(output.stat().st_mode | 0o111)
            execution = run_without_core_dump([str(output)], capture_output=True, text=True, timeout=20)
            assert execution.returncode == -signal.SIGTRAP, (execution.returncode, execution.stdout, execution.stderr)
    print("Linux GNU segment tests passed")


if __name__ == "__main__":
    main()
