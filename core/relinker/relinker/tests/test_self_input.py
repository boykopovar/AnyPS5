from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_game_patches import patch_site, patch_text
from test_guest_module_directories import module_with_symbol
from test_guest_intel_trampolines import main_fixture

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools"))
import unwrap_self


def wrap(image, magic=unwrap_self.SELF_MAGIC):
    count, = struct.unpack_from("<H", image, 56)
    data = bytearray(0x400)
    struct.pack_into("<I", data, 0, magic)
    data[0x180:0x180 + 64 + count * 56] = image[:64 + count * 56]
    record = 0x40
    headers = [struct.unpack_from("<IIQQQQ", image, 64 + index * 56) for index in range(count)]
    loads = [(offset, offset + size) for kind, _, offset, _, _, size in headers if kind == 1]
    for index, (kind, _, offset, _, _, size) in enumerate(headers):
        loaded = any(begin <= offset and offset + size <= end for begin, end in loads)
        if size and (kind == 1 or (kind != 0 and not loaded)):
            struct.pack_into("<QQQQ", data, record, 0x800 | (index << 20), len(data), size, size)
            record += 32
            data.extend(image[offset:offset + size])
    return data


def run(work, *command):
    result = subprocess.run(command, cwd=work, capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (command, result.stdout, result.stderr)
    return result.stdout


def check_reader(work, reader, container):
    source = work / "input.self"
    expected = work / "reference.elf"
    source.write_bytes(container)
    unwrap_self.unwrap(source, expected)
    run(work, reader, source.name, expected.name)
    assert source.read_bytes() == container
    return expected.read_bytes()


def main():
    relinker, reader = (Path(arg).resolve() for arg in sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="anyps5-self-") as directory:
        work = Path(directory)
        image = main_fixture()
        executable = wrap(image)
        module = wrap(module_with_symbol(True), unwrap_self.SELF_MAGIC_KERNEL)
        plain_executable = check_reader(work, reader, executable)
        decoy = bytearray(executable)
        decoy[0x100:0x104] = b"\x7fELF"
        (work / "decoy.self").write_bytes(decoy)
        run(work, reader, "decoy.self", "reference.elf")
        plain_module = check_reader(work, reader, module)
        malformed = []
        for offset, value in ((0x48, len(executable) - 16), (0x1a0, 2**64 - 1),
                              (0x1f0, 3), (0x1e8, 1)):
            data = bytearray(executable)
            struct.pack_into("<Q", data, offset, value)
            malformed.append(data)
        padding = bytearray(module)
        struct.pack_into("<Q", padding, 0x1f0, 1 << 60)
        struct.pack_into("<Q", padding, 0x1d0, 0)
        malformed.append(padding)
        encrypted = bytearray(executable)
        encrypted[0x400:] = bytes(range(256)) * 16
        for data in [executable[:0x3ff], encrypted, *malformed]:
            (work / "bad.self").write_bytes(data)
            run(work, reader, "bad.self")

        source = work / "eboot.bin"
        library = work / "sce_module" / "provider.prx"
        library.parent.mkdir()
        source.write_bytes(executable)
        library.write_bytes(module)
        (work / "patches.toml").write_text(patch_text(*patch_site(image)), encoding="utf-8")
        run(work, relinker, "--verify-patches", "patches.toml", source.name)
        target = work / "out" / "app"
        target.parent.mkdir()
        for options in ([], ["--windows"], ["--macos"]):
            expected = None
            for main_bytes, module_bytes in ((plain_executable, plain_module), (executable, module),
                                             (plain_executable, module), (executable, plain_module)):
                source.write_bytes(main_bytes)
                library.write_bytes(module_bytes)
                run(work, relinker, *options, "--dry-run", source.name, target)
                assert not target.exists()
                run(work, relinker, *options, source.name, target)
                converted = {path: path.read_bytes() for path in target.parent.rglob("*") if path.is_file()}
                assert target in converted and any("provider" in path.name for path in converted), converted.keys()
                assert source.read_bytes() == main_bytes and library.read_bytes() == module_bytes
                if expected is None:
                    expected = converted
                else:
                    assert converted == expected, (options, main_bytes[:4], module_bytes[:4])
                for path in converted:
                    path.unlink()

        library.unlink()
        (library.parent / "provider").write_bytes(module)
        run(work, relinker, source.name, target)
        assert any(path.name == "provider.guest.prx" for path in target.parent.rglob("*"))


if __name__ == "__main__":
    main()
