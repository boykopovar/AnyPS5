from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile

from test_guest_intel_trampolines import main_fixture, pe_sections
from test_guest_module_args import ARGP, ARGS, args_module, load_and_record
from test_guest_module_dir import pe_export_names
from test_guest_module_directories import module_with_symbol, needed_libraries
from test_guest_needed_modules import executable_with_needed, module_with_needed
from test_guest_symbol_names import DYNAMIC, GOT, RELOCATIONS, dynamic_tags, file_offset, importing_executable, module_symbols
from test_macos_output import MachO


def page_aligned(image):
    aligned = bytearray(0x3000)
    aligned[:0x400] = image[:0x400]
    for index in range(3):
        offset = 64 + index * 56
        header = list(struct.unpack_from("<IIQQQQQQ", image, offset))
        aligned[header[3]:header[3] + header[5]] = image[header[2]:header[2] + header[5]]
        header[2] = header[3]
        if header[0] == 1:
            header[7] = 0x1000
        struct.pack_into("<IIQQQQQQ", aligned, offset, *header)
    return aligned


def deferred_dependencies(data):
    header, = struct.unpack_from("<I", data, 0x3C)
    export_rva, = struct.unpack_from("<I", data, header + 24 + 112)

    def offset(rva):
        for _, start, size, raw, _ in pe_sections(data):
            if start <= rva < start + size:
                return raw + rva - start
        raise AssertionError(f"Unmapped RVA: {rva:#x}")

    directory = offset(export_rva)
    names = offset(struct.unpack_from("<I", data, directory + 32)[0])
    ordinals = offset(struct.unpack_from("<I", data, directory + 36)[0])
    functions = offset(struct.unpack_from("<I", data, directory + 28)[0])
    count, = struct.unpack_from("<I", data, directory + 24)
    for index in range(count):
        start = offset(struct.unpack_from("<I", data, names + index * 4)[0])
        if data[start:data.index(0, start)] != b"__aps5_guest_initialize":
            continue
        ordinal, = struct.unpack_from("<H", data, ordinals + index * 2)
        address, = struct.unpack_from("<I", data, functions + ordinal * 4)
        if any(start <= address < start + 0x1000 and raw_size == 0 for _, start, raw_size, _, _ in pe_sections(data)):
            return []
        table = offset(address)
        initializers, = struct.unpack_from("<I", data, table + 4)
        position = table + 8 + initializers * 4
        magic, listed = struct.unpack_from("<II", data, position)
        if magic != 0x44504541:
            return []
        position += 8
        result = []
        for _ in range(listed):
            end = data.index(0, position)
            result.append(data[position:end].decode())
            position = end + 1
        return result
    raise AssertionError("no __aps5_guest_initialize export")


def linux_deferred_dependencies(image):
    symbols = module_symbols(image)
    if "__aps5_guest_lifecycle_nid_no_patch" not in symbols:
        return None
    tags = dynamic_tags(image)
    index = symbols.index("__aps5_guest_lifecycle_nid_no_patch") + 1
    address, = struct.unpack_from("<Q", image, file_offset(image, tags[6]) + index * 24 + 8)
    table = file_offset(image, address)
    initializers, finalizers = struct.unpack_from("<QQ", image, table + 32)
    position = table + 64 + (initializers + finalizers) * 8
    magic, listed = struct.unpack_from("<II", image, position)
    if magic != 0x44504541:
        return []
    position += 8
    result = []
    for _ in range(listed):
        end = image.index(0, position)
        result.append(image[position:end].decode())
        position = end + 1
    return result


def recording_module(export, needed, returned):
    image = args_module()
    strings = b"\0RecordArgs\0libc.prx\0" + export + b"\0"
    offsets = []
    for name in needed:
        offsets.append(len(strings))
        strings += name + b"\0"
    image[0x2600:0x2700] = strings.ljust(0x100, b"\0")
    tags = [(5, 0x2600), (10, len(strings)), (6, 0x2400), (11, 24), (4, 0x2500), (7, 0x2700), (8, 24), (9, 24), (1, 12)]
    tags += [(1, offset) for offset in offsets] + [(12, 0x1010), (0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x2000 + index * 16, *tag)
    struct.pack_into("<QQ", image, 120 + 32, len(tags) * 16, len(tags) * 16)
    struct.pack_into("<I", image, 0x101f, returned)
    return image


def started(name, args=ARGS, argp=ARGP):
    return f"start={name}.prx.guest.prx args={args:016x} argp={argp:016x}"


def loaded(name, result):
    return f"load={name}.prx.guest.prx result={result}"


def check_dependency_starts(relinker, work, loader, libraries):
    def convert(case, plugins, bundled=None, assemblies=None):
        for directory, modules in (("Media/Plugins", plugins), ("sce_module", bundled or {}), ("Media/Modules", assemblies or {})):
            (case / directory).mkdir(parents=True, exist_ok=True)
            for name, (needed, returned) in modules.items():
                export = name.capitalize().encode() + b"Export"
                needed_names = [f"{dependency}.prx".encode() for dependency in needed]
                (case / directory / f"{name}.prx").write_bytes(recording_module(export, needed_names, returned))
        source = case / "input.elf"
        source.write_bytes(main_fixture())
        rpath = ["--rpath", str(libraries)] if libraries else []
        directories = ["--module-dir", "Media/Plugins", "--module-dir", "Media/Modules"]
        return subprocess.run([str(relinker), "--skip-syscall-check", *directories, *rpath, str(source), str(case / "output.elf")],
                              capture_output=True, text=True, timeout=30)

    def listed(case, name, directory="Media/Plugins"):
        return linux_deferred_dependencies((case / "app0" / directory / f"{name}.prx.guest.prx").read_bytes())

    def load(case, *modules, reenter=(), directory="Media/Plugins"):
        events = case / "events.txt"
        if events.exists():
            events.unlink()
        run = subprocess.run([str(loader), hex(ARGS), hex(ARGP), *reenter, *[f"./{name}.prx.guest.prx" for name in modules]],
                             cwd=case / "app0" / directory, env={**os.environ, "ANYPS5_GUEST_MODULE_ARGS": str(events)},
                             capture_output=True, text=True, timeout=30)
        assert run.returncode == 0, (case.name, run.returncode, run.stdout, run.stderr)
        return events.read_text().splitlines()

    chain = work / "chain"
    result = convert(chain, {"plugin": (["consumer"], 103), "consumer": (["provider"], 102), "provider": ([], 101)})
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listed(chain, "plugin") == ["consumer.prx.guest.prx"], listed(chain, "plugin")
    assert listed(chain, "consumer") == ["provider.prx.guest.prx"], listed(chain, "consumer")
    assert listed(chain, "provider") == [], listed(chain, "provider")
    if loader:
        recorded = load(chain, "plugin", "consumer", "plugin")
        assert recorded == [started("provider"), started("consumer"), started("plugin"), loaded("plugin", 103),
                            loaded("consumer", 0), loaded("plugin", 0)], recorded
        recorded = load(chain, "consumer", "plugin")
        assert recorded == [started("provider"), started("consumer"), loaded("consumer", 102),
                            started("plugin"), loaded("plugin", 103)], recorded

    diamond = work / "diamond"
    result = convert(diamond, {"top": (["left", "right"], 104), "left": (["bottom"], 105), "right": (["bottom"], 106), "bottom": ([], 107)})
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert sorted(listed(diamond, "top")) == ["left.prx.guest.prx", "right.prx.guest.prx"], listed(diamond, "top")
    if loader:
        recorded = load(diamond, "top", "bottom", "left")
        assert recorded[0] == started("bottom") and sorted(recorded[1:3]) == [started("left"), started("right")], recorded
        assert recorded[3:] == [started("top"), loaded("top", 104), loaded("bottom", 0), loaded("left", 0)], recorded

    cycle = work / "cycle"
    result = convert(cycle, {"plugin": (["consumer"], 108), "consumer": (["plugin"], 109)})
    assert result.returncode != 0 and "Cyclic guest initialization dependency" in result.stdout + result.stderr, (result.stdout, result.stderr)
    reentered = work / "reentered"
    result = convert(reentered, {"plugin": (["consumer", "sibling"], 108), "sibling": (["consumer"], 113), "consumer": ([], 109)})
    assert result.returncode == 0, (result.stdout, result.stderr)
    if loader:
        recorded = load(reentered, "plugin", reenter=("--reenter", "consumer.prx.guest.prx", "./plugin.prx.guest.prx"))
        assert recorded == [started("consumer"), loaded("plugin", 0), started("sibling"), started("plugin"), loaded("plugin", 108)], recorded

    crossing = work / "crossing"
    result = convert(crossing, {"plugin": (["assemblies"], 114)}, assemblies={"assemblies": ([], 115)})
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listed(crossing, "plugin") == ["../Modules/assemblies.prx.guest.prx"], listed(crossing, "plugin")
    if loader:
        recorded = load(crossing, "plugin")
        assert recorded == [started("assemblies"), started("plugin"), loaded("plugin", 114)], recorded
        recorded = load(crossing, "Modules/assemblies", "Plugins/plugin", directory="Media",
                        reenter=("--reenter-and-thread", "assemblies.prx.guest.prx", "./Plugins/plugin.prx.guest.prx"))
        assert recorded == [started("assemblies"), started("plugin", 0, 0), loaded("plugin", 114), loaded("plugin", 0),
                            loaded("assemblies", 115), loaded("plugin", 0)], recorded

    started_early = work / "started-early"
    result = convert(started_early, {"plugin": (["consumer", "base"], 110), "consumer": ([], 111)}, {"base": ([], 112)})
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listed(started_early, "plugin") == ["consumer.prx.guest.prx"], listed(started_early, "plugin")
    assert listed(started_early, "base", "sce_module") is None
    if loader:
        recorded = load(started_early, "plugin", "plugin")
        assert recorded == [started("base"), started("consumer"), started("plugin"), loaded("plugin", 110), loaded("plugin", 0)], recorded


def importing_main(root):
    image = importing_executable(["AAAAAAAAAAA"])
    struct.pack_into("<IIIII", image, 0x4f00, 1, 2, 1, 0, 0)
    for position in range(DYNAMIC, DYNAMIC + 0x200, 16):
        if struct.unpack_from("<q", image, position)[0] == 0:
            struct.pack_into("<qQqQ", image, position, 4, 0x4f00, 0, 0)
            size = position + 32 - DYNAMIC
            break
    if root == "noop":
        struct.pack_into("<Q", image, RELOCATIONS + 8, 1 << 32)
    for position in range(DYNAMIC, DYNAMIC + size, 16):
        tag, value = struct.unpack_from("<qQ", image, position)
        if tag in (4, 5, 6, 7):
            struct.pack_into("<Q", image, position + 8, value + 0x4000)
        elif tag == 8 and root == "unreferenced":
            struct.pack_into("<Q", image, position + 8, 0)
    struct.pack_into("<Q", image, RELOCATIONS, GOT + 0x4000)
    image.extend(bytes(0x9000 - len(image)))
    image[0x8800:0x9000] = image[0x4800:0x5000]
    image[0x4000:0x4100] = b"\x90" * 0x100
    struct.pack_into("<QQ", image, 64 + 32, 0x100, 0x100)
    struct.pack_into("<QQQQQ", image, 120 + 8, 0x8800, 0x8800, 0x8800, size, size)
    struct.pack_into("<IIQQQQQQ", image, 176, 1, 6, 0x8800, 0x8800, 0x8800, 0x800, 0x800, 0x1000)
    struct.pack_into("<H", image, 56, 8)
    for index in (6, 7):
        struct.pack_into("<IIQQQQQQ", image, 64 + index * 56, 0x6fffff01, 0, 0, 0, 0, 0, 0, 1)
    return image


def main():
    relinker = Path(sys.argv[1]).resolve()
    host = Path(sys.argv[2]).resolve()
    native = sys.platform == "linux" and os.uname().machine == "x86_64"
    loader = Path(sys.argv[3]).resolve() if native and len(sys.argv) > 3 and sys.argv[3] else None
    libraries = Path(sys.argv[4]).resolve() if loader and len(sys.argv) > 4 and sys.argv[4] else None
    with tempfile.TemporaryDirectory(prefix="anyps5-deferred-dependencies-") as directory:
        check_dependency_starts(relinker, Path(directory) / "starts", loader, libraries)
        for root in ("runtime", "executable", "bundled", "imported", "unreferenced", "noop"):
            case = Path(directory) / root
            bundled = case / "sce_module"
            plugins = case / "Media" / "Plugins"
            bundled.mkdir(parents=True)
            plugins.mkdir(parents=True)
            provider = args_module()
            strings = b"\0RecordArgs\0libc.prx\0AAAAAAAAAAA\0"
            provider[0x2600:0x2600 + len(strings)] = strings
            struct.pack_into("<Q", provider, 0x2018, len(strings))
            (plugins / "provider.prx").write_bytes(provider)
            consumer = module_with_symbol(False)
            strings = b"\0AAAAAAAAAAA#A#B\0"
            consumer[0x800:0x800 + len(strings)] = strings
            struct.pack_into("<Q", consumer, 0x618, len(strings))
            (plugins / "consumer.prx").write_bytes(page_aligned(consumer))
            (plugins / "plugin.prx").write_bytes(page_aligned(module_with_needed((b"consumer.prx",), (0,))))
            if root == "bundled":
                (bundled / "root.prx").write_bytes(page_aligned(module_with_needed((b"plugin.prx",), (0,))))
            source = case / "input.elf"
            executable = executable_with_needed(b"plugin.prx") if root == "executable" else main_fixture()
            code = bytes.fromhex("b83c000000bf2a0000000f05")
            if root in ("imported", "unreferenced", "noop"):
                executable = importing_main(root)
                if root == "imported":
                    code = b"\xff\x15" + struct.pack("<i", GOT + 0x4000 - 0x4006) + bytes.fromhex("89c7b83c0000000f05")
            executable[0x4000:0x4000 + len(code)] = code
            source.write_bytes(executable)
            output = case / "output.elf"
            result = subprocess.run([str(relinker), "--skip-syscall-check", "--module-dir", "Media/Plugins", str(source), str(output)],
                                    capture_output=True, text=True, timeout=30)
            assert result.returncode == 0, (root, result.stdout, result.stderr)
            needed = needed_libraries(output.read_bytes())
            runtime = case / "app0" / "Media" / "Plugins"
            for name in ("plugin", "consumer", "provider"):
                dependency = f"$ORIGIN/app0/Media/Plugins/{name}.prx.guest.prx"
                expected = root in ("executable", "bundled") or (root == "imported" and name == "provider")
                assert (dependency in needed) == expected, (root, name, needed)
            assert "$ORIGIN/consumer.prx.guest.prx" in needed_libraries((runtime / "plugin.prx.guest.prx").read_bytes())
            assert "$ORIGIN/provider.prx.guest.prx" in needed_libraries((runtime / "consumer.prx.guest.prx").read_bytes())
            if root in ("imported", "unreferenced", "noop"):
                macos = case / "macos"
                macos.mkdir()
                target = macos / "output.macho"
                result = subprocess.run([str(relinker), "--macos", "--skip-syscall-check", "--module-dir", "Media/Plugins", str(source), str(target)],
                                        capture_output=True, text=True, timeout=30)
                assert result.returncode == 0, (root, result.stdout, result.stderr)
                needed = MachO(target.read_bytes()).dylibs
                for name in ("plugin", "consumer", "provider"):
                    dependency = f"@executable_path/app0/Media/Plugins/{name}.prx.guest.prx"
                    expected = root == "imported" and name == "provider"
                    assert (dependency in needed) == expected, (root, name, needed)
            windows = case / "windows"
            windows.mkdir()
            target = windows / "output.exe"
            result = subprocess.run([str(relinker), "--windows", "--skip-syscall-check", "--module-dir", "Media/Plugins", str(source), str(target)],
                                    capture_output=True, text=True, timeout=30)
            assert result.returncode == 0, (root, result.stdout, result.stderr)
            for name in ("plugin", "consumer", "provider"):
                exports = pe_export_names((windows / "app0" / "Media" / "Plugins" / f"{name}.prx.guest.prx").read_bytes())
                assert ("__aps5_guest_initialize" in exports) == (root != "bundled"), (root, name, exports)
            modules = {name: (windows / "app0" / "Media" / "Plugins" / f"{name}.prx.guest.prx").read_bytes() for name in ("plugin", "consumer", "provider")}
            started_later = {name: "__aps5_guest_initialize" in pe_export_names(data) for name, data in modules.items()}
            for name, dependency in (("plugin", "consumer"), ("consumer", "provider"), ("provider", None)):
                if not started_later[name]:
                    continue
                expected = [f"{dependency}.prx.guest.prx"] if dependency and started_later[dependency] else []
                listed = deferred_dependencies(modules[name])
                assert listed == expected, (root, name, listed, expected)
            if root != "bundled":
                assert deferred_dependencies(modules["plugin"]) == ["consumer.prx.guest.prx"], root
            for name, dependencies in (("plugin", ["consumer.prx.guest.prx"]), ("consumer", ["provider.prx.guest.prx"]), ("provider", [])):
                listed = linux_deferred_dependencies((runtime / f"{name}.prx.guest.prx").read_bytes())
                assert listed == dependencies, (root, name, listed)
            if native:
                libraries = case / "libs"
                libraries.mkdir()
                shutil.copyfile(host, libraries / "libc.prx")
                shutil.copyfile(host, libraries / "libkernel.prx")
                events = case / "startup-events.txt"
                output.chmod(0o755)
                run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30,
                                     env={**os.environ, "ANYPS5_GUEST_MODULE_ARGS": str(events)})
                assert run.returncode == 42, (root, run.returncode, run.stdout, run.stderr)
                recorded = events.read_text() if events.exists() else ""
                assert recorded.count("args=") == 0, (root, recorded)
                load_and_record(case, libraries / "libc.prx", runtime / "provider.prx.guest.prx")
    print("Guest deferred dependency tests passed")


if __name__ == "__main__":
    main()
