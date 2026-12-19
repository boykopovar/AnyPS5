from pathlib import Path
import platform
import struct
import subprocess
import sys

from guest_import_fixtures import fixture_directory
from test_guest_intel_trampolines import elf_loads, main_fixture
from test_guest_module_directories import module_with_symbol
from test_guest_module_directories import needed_libraries
from test_guest_tls import static_tls_getter
from test_macos_output import MachO
from test_macos_executable_exports import executable as exported_executable, exports
from test_macos_tls_exports import guest as tls_export
from test_tls_function_coverage import TLS_LOAD, add_alias, make_image, pe_bytes_at
from test_windows_tls_protected_entries import make_image as entry_image
from test_windows_executable_exports import fixture as windows_exported_executable, exports as windows_exports


RUNNER = Path(__file__).with_name("windows_image_runner.py")
RUNS_ON_HOST = sys.platform == "linux" and platform.machine() == "x86_64"
TARGETS = ("linux", "windows", "macos")
COLLECTOR_TARGETS = ("windows", "macos")


def module_image(size, second=False):
    original = module_with_symbol(True)
    original[0x400:0x406] = bytes.fromhex("b8 2a 00 00 00 c3")
    struct.pack_into("<Q", original, 0x8a8, size)
    if second:
        strings = b"\0shared#A#B\0other#A#B\0"
        original[0x800:0x800 + len(strings)] = strings
        struct.pack_into("<Q", original, 0x618, len(strings))
        struct.pack_into("<IIIIII", original, 0x840, 1, 3, 1, 0, 0, 0)
        struct.pack_into("<IBBHQQ", original, 0x8b0, 12, 0x12, 0, 1, 0x1010, 6)
        original[0x410:0x416] = bytes.fromhex("b8 2b 00 00 00 c3")
    image = bytearray(0x3000)
    image[:0x400] = original[:0x400]
    for index in range(3):
        header = list(struct.unpack_from("<IIQQQQQQ", original, 64 + index * 56))
        image[header[3]:header[3] + header[5]] = original[header[2]:header[2] + header[5]]
        header[2] = header[3]
        if header[0] == 1:
            header[7] = 0x1000
        struct.pack_into("<IIQQQQQQ", image, 64 + index * 56, *header)
    return image


def elf_symbol_sizes(data):
    loads = elf_loads(data)

    def offset(address):
        for header in loads:
            if header[3] <= address < header[3] + header[5]:
                return header[2] + address - header[3]
        raise AssertionError(f"Unmapped ELF address {address:#x}")

    phoff = struct.unpack_from("<Q", data, 32)[0]
    phsize, phcount = struct.unpack_from("<HH", data, 54)
    dynamic = next(struct.unpack_from("<IIQQQQQQ", data, phoff + index * phsize)
                   for index in range(phcount)
                   if struct.unpack_from("<I", data, phoff + index * phsize)[0] == 2)
    tags = {}
    for position in range(dynamic[2], dynamic[2] + dynamic[5], 16):
        tag, value = struct.unpack_from("<qQ", data, position)
        if tag == 0:
            break
        tags[tag] = value
    count = struct.unpack_from("<I", data, offset(tags[4]) + 4)[0]
    strings = offset(tags[5])
    symbols = offset(tags[6])
    sizes = {}
    for index in range(count):
        name, _, _, _, _, size = struct.unpack_from("<IBBHQQ", data, symbols + index * 24)
        if name:
            text = data[strings + name:data.index(0, strings + name)].decode()
            sizes[text] = size
    return sizes


def convert(relinker, work, name, target, image, module=False, roots=True, extra_options=()):
    case = work / f"{name}-{target}-{'roots' if roots else 'strict'}"
    case.mkdir()
    source = case / "input.elf"
    source.write_bytes(main_fixture() if module else image)
    provider = None
    if module:
        directory = case / "sce_module"
        directory.mkdir()
        provider = directory / "provider.prx"
        provider.write_bytes(image)
    output = case / ("output.exe" if target == "windows" else "output")
    options = [] if target == "linux" else [f"--{target}"]
    if not module:
        options.append("--skip-sce-module")
    if roots:
        options.append("--function-symbol-roots")
    options.extend(extra_options)
    run = subprocess.run([str(relinker), *options, str(source), str(output)],
                         capture_output=True, text=True, timeout=10)
    assert source.read_bytes() == (main_fixture() if module else image)
    if module:
        assert provider.read_bytes() == image
        artifact = case / "app0/sce_module/provider.prx.guest.prx"
    else:
        artifact = output
    return run, artifact


def succeeded(run, artifact, target):
    assert run.returncode == 0, (artifact, run.returncode, run.stdout, run.stderr)
    data = artifact.read_bytes()
    magic = {"linux": b"\x7fELF", "windows": b"MZ", "macos": bytes.fromhex("cf fa ed fe")}
    assert data.startswith(magic[target]), artifact
    return data


def execute_windows(artifact):
    if sys.platform == "win32":
        command = [str(artifact)]
    elif RUNS_ON_HOST:
        command = [sys.executable, str(RUNNER), str(artifact), "0x11200"]
    else:
        return
    called = subprocess.run(command, capture_output=True, text=True, timeout=10)
    assert called.returncode == 42, (artifact, called.returncode, called.stdout, called.stderr)


def executable_cases(relinker, work, baseline):
    cases = (("overrun", make_image("register", "symbol", extent=0x1000)),
             ("boundary", make_image("register", "symbol", extent=0x46)),
             ("overlap", add_alias(make_image("register", "symbol", extent=0x46), 0x10, 0x1240)))
    for name, image in cases:
        for target in TARGETS:
            if target != "linux":
                strict, artifact = convert(relinker, work, name, target, image, roots=False)
                assert strict.returncode == 2 and "Code analysis:" in strict.stderr, (name, target, strict.stderr)
                assert not artifact.exists(), artifact
            if baseline:
                continue
            run, artifact = convert(relinker, work, name, target, image)
            data = succeeded(run, artifact, target)
            if target == "windows":
                assert pe_bytes_at(data, 0x11240, 1) == b"\xe9"
                assert pe_bytes_at(data, 0x11850, len(TLS_LOAD)) == TLS_LOAD
                execute_windows(artifact)
            elif target == "macos":
                code = b"".join(data[begin:end] for begin, end in MachO(data).executable_ranges())
                assert code.count(TLS_LOAD) == 1, (name, code.count(TLS_LOAD))
    image = exported_executable((("FixtureExport#A#B", 0x12, 0, 1, 0x210, 0x1000),))
    strict, artifact = convert(relinker, work, "export", "macos", image, roots=False)
    assert strict.returncode == 2, (strict.returncode, strict.stderr)
    assert not artifact.exists(), artifact
    if not baseline:
        run, artifact = convert(relinker, work, "export", "macos", image)
        data = succeeded(run, artifact, "macos")
        base = MachO(data).segment("__ELF0")["vmaddr"]
        assert exports(data)["_FixtureExport"] == (0, base + 0x210 - 0x3F0000)
    image = windows_exported_executable((("FixtureExport#A#B", 0x12, 0, 1, 0x4000, 0x10000),))
    strict, artifact = convert(relinker, work, "export", "windows", image, roots=False)
    assert strict.returncode == 2, (strict.returncode, strict.stderr)
    assert not artifact.exists(), artifact
    if not baseline:
        run, artifact = convert(relinker, work, "export", "windows", image)
        data = succeeded(run, artifact, "windows")
        assert windows_exports(data) == {"FixtureExport": 0x10000}
        assert pe_bytes_at(data, 0x10000, 6) == bytes.fromhex("b8 2a 00 00 00 c3")
        for name, symbols, tls in (
                ("export-data-range", (("FixtureData", 0x11, 0, 1, 0x4f00, 0x10000),), False),
                ("export-tls-range", (("FixtureTls", 0x16, 0, 1, 60, 8),), True)):
            image = windows_exported_executable(symbols, tls)
            for roots in (False, True):
                run, artifact = convert(relinker, work, name, "windows", image, roots=roots)
                assert run.returncode == 2, (name, roots, run.returncode, run.stderr)
                assert not artifact.exists(), artifact
        image = make_image("register", "symbol", extent=0x1000,
                           body=b"\xff\x25" + struct.pack("<i", 0x780 - 0x1246))
        struct.pack_into("<Q", image, 0x780, 0x3000)
        struct.pack_into("<QQq", image, 0x700, 0x780, 8, 0x3000)
        position = (len(image) + 0xfff) & ~0xfff
        image.extend(b"\x90" * (position + 0x1000 - len(image)))
        struct.pack_into("<H", image, 56, 5)
        struct.pack_into("<IIQQQQQQ", image, 288, 1, 5, position, 0x3000, 0x3000, 0x1000, 0x1000, 0x1000)
        code = TLS_LOAD + bytes.fromhex("8b 40 f0 c3")
        image[position:position + len(code)] = code
        for target in ("windows", "macos"):
            run, artifact = convert(relinker, work, "cross-segment", target, image)
            data = succeeded(run, artifact, target)
            if target == "windows":
                assert pe_bytes_at(data, 0x13000, 1) == b"\xe9"
                if sys.platform == "win32":
                    execute_windows(artifact)
            else:
                code = b"".join(data[begin:end] for begin, end in MachO(data).executable_ranges())
                assert code.count(TLS_LOAD) == 1


def module_cases(relinker, work, baseline):
    for name, size, second in (("overrun", 0x1000, False), ("boundary", 2, False),
                               ("overlap", 0x12, True)):
        image = module_image(size, second)
        for target in TARGETS:
            if name == "overrun":
                strict, artifact = convert(relinker, work, name, target, image, module=True, roots=False)
                assert strict.returncode == 2, (name, target, strict.returncode, strict.stderr)
                assert not artifact.exists(), artifact
            if baseline:
                continue
            run, artifact = convert(relinker, work, name, target, image, module=True)
            data = succeeded(run, artifact, target)
            if target == "linux":
                sizes = elf_symbol_sizes(data)
                assert sizes["shared#guest"] == size, sizes
                if second:
                    assert sizes["other#guest"] == 6, sizes
                if RUNS_ON_HOST:
                    call = "import ctypes, sys; lib=ctypes.CDLL(sys.argv[1]); sys.exit(getattr(lib, sys.argv[2])())"
                    for symbol, expected in (("shared#guest", 42),) + ((("other#guest", 43),) if second else ()):
                        called = subprocess.run([sys.executable, "-c", call, str(artifact), symbol],
                                                capture_output=True, text=True, timeout=10)
                        assert called.returncode == expected, (name, symbol, called.returncode, called.stderr)
    for name, extent in (("tls-overrun", 0x1000), ("tls-boundary", 6)):
        image = static_tls_getter(16, 16)
        code = TLS_LOAD + bytes.fromhex("8b 40 f0 c3")
        image[0x400:0x400 + len(code)] = code
        struct.pack_into("<Q", image, 0x8c0, extent)
        for target in TARGETS:
            if name == "tls-overrun" or target != "linux":
                strict, artifact = convert(relinker, work, name, target, image, module=True, roots=False)
                assert strict.returncode == 2, (name, target, strict.returncode, strict.stderr)
                assert not artifact.exists(), artifact
            if baseline:
                continue
            run, artifact = convert(relinker, work, name, target, image, module=True)
            data = succeeded(run, artifact, target)
            if target == "windows":
                assert pe_bytes_at(data, 0x10000, 1) == b"\xe9"
            elif target == "macos":
                code = b"".join(data[begin:end] for begin, end in MachO(data).executable_ranges())
                assert TLS_LOAD not in code


def dependency_option_cases(relinker, work):
    image = module_image(0x1000)
    phoff = struct.unpack_from("<Q", image, 32)[0]
    phsize, phcount = struct.unpack_from("<HH", image, 54)
    dynamic_position = next(phoff + index * phsize for index in range(phcount)
                            if struct.unpack_from("<I", image, phoff + index * phsize)[0] == 2)
    dynamic = struct.unpack_from("<IIQQQQQQ", image, dynamic_position)
    tags = {}
    for position in range(dynamic[2], dynamic[2] + dynamic[5], 16):
        tag, value = struct.unpack_from("<qQ", image, position)
        if tag == 0:
            terminator = position
            break
        tags[tag] = (position, value)
    plugin = b"missingPlugin.prx"
    strings = tags[5][1]
    length = tags[10][1]
    image[strings + length:strings + length + len(plugin) + 1] = plugin + b"\0"
    struct.pack_into("<Q", image, tags[10][0] + 8, length + len(plugin) + 1)
    assert terminator + 16 == dynamic[2] + dynamic[5]
    struct.pack_into("<QQ", image, dynamic_position + 32, dynamic[5] + 16, dynamic[6] + 16)
    struct.pack_into("<qQqQ", image, terminator, 1, length, 0, 0)
    (work / "libs").mkdir()
    for roots in (False, True):
        for omit in (False, True):
            options = ["--rpath", "$ORIGIN/../libs"]
            if omit:
                options.append("--omit-unavailable-dependencies")
            run, artifact = convert(relinker, work, f"dependency-{roots}-{omit}", "linux", image,
                                    module=True, roots=roots, extra_options=options)
            if not roots:
                assert run.returncode == 2 and "Unmapped or inaccessible guest address" in run.stderr, run.stderr
                assert not artifact.exists(), artifact
                continue
            data = succeeded(run, artifact, "linux")
            output = artifact.parents[2] / "output"
            for converted in (data, output.read_bytes()):
                assert (plugin.decode() in needed_libraries(converted)) == (not omit), (roots, omit)


def rejected_cases(relinker, work):
    for name, prefix, diagnostic in (("tls", 0x64, "Code analysis: overlapping instruction boundaries"),
                                      ("gs", 0x65, "GS trap would overwrite an executable entry point")):
        image = entry_image("symbol")
        image[0x210:0x21a] = bytes([prefix]) + bytes.fromhex("48 8b 04 25 00 00 00 00 c3")
        run, artifact = convert(relinker, work, f"protected-{name}-entry", "macos", image)
        assert run.returncode == 2 and diagnostic in run.stderr, (name, run.returncode, run.stdout, run.stderr)
        assert "(offset 0x214)" in run.stderr, (name, run.stderr)
        assert not artifact.exists(), artifact
    cases = []
    for name, value, info, size in (("unmapped-function", 0x3000, 0x12, 1),
                                    ("data-function", 0x2000, 0x12, 1),
                                    ("oversized-data", 0x2000, 0x11, 0x1000)):
        image = module_image(6)
        struct.pack_into("<IBBHQQ", image, 0x2280 + 24, 1, info, 0, 1, value, size)
        cases.append((name, image))
    cases.append(("oversized-tls", tls_export(0x40, 1)))
    image = module_image(6)
    struct.pack_into("<Q", image, 64 + 40, 0x200)
    struct.pack_into("<Q", image, 0x2298 + 8, 0x1100)
    cases.append(("bss-function", image))
    for name, image in cases:
        for target in TARGETS:
            run, artifact = convert(relinker, work, name, target, image, module=True)
            assert run.returncode == 2, (name, target, run.returncode, run.stdout, run.stderr)
            assert not artifact.exists(), artifact
    image = make_image("register", "symbol")
    struct.pack_into("<Q", image, 24, 0x2000)
    for target in ("windows", "macos"):
        run, artifact = convert(relinker, work, "invalid-entry", target, image)
        assert run.returncode == 2, (target, run.returncode, run.stderr)
        assert not artifact.exists(), artifact
    truncated = make_image("register", "symbol", extent=0x1000,
                           body=b"\xe9" + struct.pack("<i", 0x1fff - 0x1245))
    truncated[0x1fff] = 0xb8
    fallthrough = make_image("register", "symbol", extent=0x1000,
                            body=b"\xe9" + struct.pack("<i", 0x1fff - 0x1245))
    fallthrough[0x1fff] = 0x90
    outside = make_image("register", "symbol", extent=0x1000,
                         body=b"\xe9" + struct.pack("<i", 0x3000 - 0x1245))
    zero_tail = make_image("register", "symbol", extent=0x1000,
                           body=b"\xe9" + struct.pack("<i", 0x1ffc - 0x1245))
    zero_tail[0x1ffc:0x2000] = bytes.fromhex("90 00 00 00")
    call_tail = make_image("register", "symbol", extent=0x1000,
                           body=b"\xe9" + struct.pack("<i", 0x1ff8 - 0x1245))
    call_tail[0x1250] = 0xc3
    call_tail[0x1ff8:0x2000] = b"\xe8" + struct.pack("<i", 0x1250 - 0x1ffd) + bytes(3)
    indirect = make_image("register", "symbol", extent=0x1000,
                          body=b"\xff\x25" + struct.pack("<i", 0x780 - 0x1246))
    struct.pack_into("<Q", indirect, 0x780, 0x800)
    struct.pack_into("<QQq", indirect, 0x700, 0x780, 8, 0x800)
    for name, image in (("oversized-fde", make_image("register", "unwind", extent=0x1000)),
                        ("truncated", truncated), ("fallthrough", fallthrough), ("outside", outside),
                        ("zero-tail", zero_tail), ("call-tail", call_tail), ("indirect", indirect)):
        for target in ("windows", "macos"):
            run, artifact = convert(relinker, work, name, target, image)
            diagnostic = "Instruction truncated" if name in ("truncated", "zero-tail", "call-tail") else "Code analysis:"
            assert run.returncode == 2 and diagnostic in run.stderr, (name, target, run.returncode, run.stderr)
            assert not artifact.exists(), artifact


def crossing_cases(relinker, work):
    body = b"\xe9" + struct.pack("<i", 0x1200 - 0x1245)
    image = make_image("register", "symbol", extent=0x42, body=body)
    for target in TARGETS:
        run, artifact = convert(relinker, work, "terminator-crossing", target, image, roots=False)
        succeeded(run, artifact, target)

    image = make_image("register", "unwind", extent=0x42, body=body)
    struct.pack_into("<I", image, 0x98c, 2)
    struct.pack_into("<Q", image, 0x9a0, 0x1243)
    struct.pack_into("<Q", image, 0x9a8, 0x928)
    struct.pack_into("<IIQQ", image, 0x928, 20, 0x2c, 0x1243, 0x10)
    struct.pack_into("<Q", image, 0x108, 48)
    struct.pack_into("<Q", image, 0x110, 48)
    for target in COLLECTOR_TARGETS:
        run, artifact = convert(relinker, work, "terminator-crossing-next-fde", target, image, roots=False)
        assert "skipped a range that ends inside an instruction" in run.stdout, (target, run.stdout, run.stderr)
        succeeded(run, artifact, target)

    image = make_image("register", "symbol", extent=0x42, body=bytes.fromhex("8b 40 f0"))
    for target in COLLECTOR_TARGETS:
        run, artifact = convert(relinker, work, "non-terminator-crossing", target, image, roots=False)
        assert "skipped a range that ends inside an instruction" in run.stdout, (target, run.stdout, run.stderr)
        succeeded(run, artifact, target)

    image = make_image("register", "symbol", extent=0x42, body=TLS_LOAD)
    image[0x1200:0x1240] = b"\x90" * 0x40
    for target in COLLECTOR_TARGETS:
        run, artifact = convert(relinker, work, "tls-crossing", target, image, roots=False)
        assert run.returncode == 2 and "instruction crosses function boundary" in run.stderr, (target, run.returncode, run.stdout, run.stderr)
        assert not artifact.exists(), artifact

    image = make_image("register", "unwind", extent=0x40, body=b"")
    image[0x1200:0x1205] = b"\xe9" + struct.pack("<i", 0x123e - 0x1205)
    image[0x1205:0x1238] = b"\x90" * (0x1238 - 0x1205)
    image[0x1238:0x1241] = bytes.fromhex("f3 0f 6f 84 24 d0 64 d2 d3")
    image[0x123e:0x123e + len(TLS_LOAD)] = TLS_LOAD
    for target in COLLECTOR_TARGETS:
        run, artifact = convert(relinker, work, "tls-branch-into-skipped", target, image, roots=False)
        assert run.returncode == 2 and "instruction crosses function boundary" in run.stderr, (target, run.returncode, run.stdout, run.stderr)
        assert not artifact.exists(), artifact


def main():
    relinker = Path(sys.argv[1]).resolve()
    group = sys.argv[2]
    baseline = len(sys.argv) > 3 and sys.argv[3] == "baseline"
    with fixture_directory("anyps5-function-symbol-roots-") as directory:
        work = Path(directory)
        if group == "executable":
            executable_cases(relinker, work, baseline)
            if not baseline:
                crossing_cases(relinker, work)
        elif group == "module":
            module_cases(relinker, work, baseline)
            if not baseline:
                dependency_option_cases(relinker, work)
        elif group == "rejected":
            rejected_cases(relinker, work)
        else:
            raise ValueError(group)
    print(f"Function-symbol roots {group} tests passed")


if __name__ == "__main__":
    main()
