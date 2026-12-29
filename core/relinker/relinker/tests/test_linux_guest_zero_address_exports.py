import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import tempfile

from test_guest_deferred_dependencies import page_aligned
from test_guest_export_lookup import guest_symbols
from test_guest_intel_trampolines import main_fixture
from test_guest_symbol_names import DYNAMIC, GOT, RELOCATIONS, STRINGS, SYMBOLS, dynamic_tags, file_offset, string_table, symbol_name
from test_import_symbol_types import importing_executable
from test_windows_import_modules import consumer, provider


def at_address_zero(image):
    struct.pack_into("<Q", image, 0x898 + 8, 0)
    image = page_aligned(image)
    struct.pack_into("<Q", image, 24, 0)
    struct.pack_into("<QQ", image, 64 + 16, 0, 0)
    return image


def zero_address_module(symbols):
    image = guest_symbols([(name, info, other, 1) for name, info, other in symbols])
    position = 0x600
    while True:
        tag, value = struct.unpack_from("<qQ", image, position)
        if tag == 0:
            break
        if tag == 6:
            table = value - 0x1a00
        position += 16
    for index in range(1, len(symbols) + 1):
        struct.pack_into("<Q", image, table + index * 24 + 8, 0)
    image = page_aligned(image)
    struct.pack_into("<Q", image, 24, 0)
    struct.pack_into("<QQ", image, 64 + 16, 0, 0)
    return image


def jump_target(image, value):
    offset = file_offset(image, value)
    assert image[offset] == 0xe9, image[offset:offset + 5].hex()
    displacement, = struct.unpack_from("<i", image, offset + 1)
    return value + 5 + displacement


def exports(image):
    tags = dynamic_tags(image)
    count, = struct.unpack_from("<I", image, file_offset(image, tags[4]) + 4)
    table = file_offset(image, tags[6])
    result = {}
    for index in range(1, count):
        _, info, _, section, value, _ = struct.unpack_from("<IBBHQQ", image, table + index * 24)
        if section:
            result[symbol_name(image, tags, index)] = (info, value)
    return result


def convert(relinker, case, modules, image=None):
    (case / "sce_module").mkdir(parents=True)
    for name, module in modules.items():
        (case / "sce_module" / name).write_bytes(module)
    image = main_fixture() if image is None else image
    code = bytes.fromhex("b83c000000bf2a0000000f05")
    image[0x4000:0x4000 + len(code)] = code
    source = case / "input.elf"
    source.write_bytes(image)
    output = case / "output.elf"
    result = subprocess.run([str(relinker), "--skip-syscall-check", str(source), str(output)],
                            capture_output=True, text=True, encoding="utf-8", timeout=30)
    return result, output


def relink(relinker, case, modules, image=None):
    result, output = convert(relinker, case, modules, image)
    assert result.returncode == 0, (result.stdout, result.stderr)
    return output


def typed(image, info):
    image = bytearray(image)
    image[0x898 + 4] = info
    return image


def unreferenced(image):
    image = bytearray(image)
    struct.pack_into("<Q", image, 0x668, 0)
    return image


def unscoped_executable(name, info, needed, referenced=True):
    image = main_fixture()
    struct.pack_into("<I", image, 64 + 4, 7)
    strings, offsets = string_table([name, needed + ".prx"])
    image[STRINGS:STRINGS + len(strings)] = strings
    struct.pack_into("<IBBHQQ", image, SYMBOLS + 24, offsets[0], info, 0, 0, 0, 0)
    struct.pack_into("<QQq", image, RELOCATIONS, GOT, (1 << 32) | 6, 0)
    tags = [(1, offsets[1]), (5, STRINGS), (10, len(strings)), (6, SYMBOLS), (11, 24),
            (7, RELOCATIONS), (8, 24 if referenced else 0), (9, 24), (0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, DYNAMIC + index * 16, *tag)
    struct.pack_into("<QQQQQ", image, 120 + 8, DYNAMIC, DYNAMIC, DYNAMIC, len(tags) * 16, len(tags) * 16)
    return image


def check_unresolvable_imports(relinker, work):
    for kind in (0, 1):
        provider_image = at_address_zero(typed(provider(22), 0x10 | kind))
        for importer, modules, executable in (
                ("consumer.prx", {"consumer.prx": page_aligned(typed(consumer("provider.prx"), 0x10 | kind))}, None),
                ("input.elf", {}, importing_executable([("shared#A#B", kind)]))):
            case = work / f"unresolvable-{kind}-{importer}"
            result, output = convert(relinker, case, {"provider.prx": provider_image, **modules}, executable)
            assert result.returncode == 2, (kind, importer, result.returncode, result.stdout, result.stderr)
            assert "Guest import shared in " in result.stderr and importer in result.stderr, result.stderr
            assert "an export at address 0 in " in result.stderr and "that the Linux loader skips" in result.stderr and "provider.prx" in result.stderr, result.stderr
            assert not output.exists(), (kind, importer)
        relink(relinker, work / f"unreferenced-{kind}", {
            "provider.prx": provider_image,
            "consumer.prx": page_aligned(unreferenced(typed(consumer("provider.prx"), 0x10 | kind))),
        })


def check_shared_zero_address_imports(relinker, work):
    normal = typed(provider(22), 0x11)
    zero = at_address_zero(typed(provider(22), 0x11))
    relink(relinker, work / "shared-needed-visible",
           {"normal.prx": normal, "zero.prx": zero},
           unscoped_executable("shared#A#B", 0x11, "normal"))
    result, output = convert(relinker, work / "shared-needed-zero",
                             {"normal.prx": normal, "zero.prx": zero},
                             unscoped_executable("shared#A#B", 0x11, "zero"))
    assert result.returncode == 2, (result.returncode, result.stdout, result.stderr)
    assert "Guest import shared in " in result.stderr and "input.elf" in result.stderr, result.stderr
    assert "an export at address 0 in " in result.stderr and "that the Linux loader skips" in result.stderr and "zero.prx" in result.stderr, result.stderr
    assert not output.exists(), (result.stdout, result.stderr)
    relink(relinker, work / "shared-needed-zero-unreferenced",
           {"normal.prx": normal, "zero.prx": zero},
           unscoped_executable("shared#A#B", 0x11, "zero", referenced=False))


def main():
    relinker = Path(sys.argv[1]).resolve()
    host = Path(sys.argv[2]).resolve()
    runnable = sys.platform.startswith("linux") and platform.machine() in ("x86_64", "AMD64")
    with tempfile.TemporaryDirectory(prefix="anyps5-linux-guest-zero-address-exports-") as directory:
        work = Path(directory)

        output = relink(relinker, work / "function", {
            "provider.prx": at_address_zero(provider(22)),
            "consumer.prx": page_aligned(consumer("provider.prx")),
        })
        image = (output.parent / "app0" / "sce_module" / "provider.prx.guest.prx").read_bytes()
        info, value = exports(image)["shared#guest"]
        assert info == 0x12 and value != 0, (info, value)
        assert jump_target(image, value) == 0, value

        output = relink(relinker, work / "kinds", {"provider.prx": zero_address_module([
            ("global", 0x12, 0), ("weak", 0x22, 0), ("protected", 0x12, 3), ("alias", 0x12, 0),
            ("internal", 0x12, 1), ("hidden", 0x12, 2), ("object", 0x11, 0)])})
        image = (output.parent / "app0" / "sce_module" / "provider.prx.guest.prx").read_bytes()
        symbols = exports(image)
        jumps = [symbols[name + "#guest"][1] for name in ("global", "weak", "protected", "alias")]
        assert len(set(jumps)) == 1, symbols
        assert jumps[0] != 0 and jump_target(image, jumps[0]) == 0, symbols
        assert symbols["internal"] == (0x12, 0) and symbols["hidden"] == (0x12, 0), symbols
        assert symbols["object#guest"] == (0x11, 0), symbols

        check_unresolvable_imports(relinker, work)
        check_shared_zero_address_imports(relinker, work)

        if runnable:
            libraries = work / "function" / "libs"
            libraries.mkdir()
            for name in ("libc.prx", "libkernel.prx"):
                shutil.copyfile(host, libraries / name)
            output = work / "function" / "output.elf"
            output.chmod(0o755)
            result = subprocess.run([str(output)], capture_output=True, text=True, timeout=30,
                                    env={**os.environ, "ANYPS5_GUEST_MODULE_ARGS": str(work / "events.txt")})
            assert result.returncode == 42, (result.returncode, result.stdout, result.stderr)
    print("Linux guest zero-address export tests passed")


if __name__ == "__main__":
    main()
