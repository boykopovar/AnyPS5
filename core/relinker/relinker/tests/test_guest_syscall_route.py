"""Route the ps5-payload-dev link, symlink, readlink and pathconf numbered syscall stubs to the libkernel_sys exports."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent / "macos"))

from guest_import_fixtures import executable, fixture_directory
from nid import nid
from test_guest_intel_trampolines import (
    elf_bytes_at,
    elf_loads,
    guest_fixture,
    main_fixture,
    pe_bytes_at,
    pe_sections,
)
from test_guest_module_directories import needed_libraries
from test_guest_symbol_names import dynamic_tags, file_offset, symbol_name
from test_macos_output import MachO
from test_windows_import_modules import provider


STUB_191 = bytes.fromhex("48 c7 c0 bf 00 00 00 49 89 ca 0f 05 c3")
STUB_9 = bytes.fromhex("48 c7 c0 09 00 00 00 49 89 ca 0f 05 c3")
STUB_20 = bytes.fromhex("48 c7 c0 14 00 00 00 49 89 ca 0f 05 c3")
NEAR_MISS_9 = bytes.fromhex("48 c7 c0 09 00 00 00 4c 89 d1 0f 05 c3")
ROUTES = ((9, "link"), (57, "symlink"), (58, "readlink"), (191, "pathconf"))
LIBKERNEL_SYS = "libkernel_sys.prx"


def stub(number):
    return bytes.fromhex("48 c7 c0") + struct.pack("<I", number) + bytes.fromhex("49 89 ca 0f 05 c3")


def fixture(stub_code, import_symbol=b"pathconf", import_library=b"libkernel.prx", rel_type=7, addend=0, sym_type=2, slot=0x800, extra_relocations=None, data_size=0x1000):
    code_base = 0x1000
    image = bytearray(0x1200)
    image[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHIQQQIHHHHHH", image, 16, 3, 62, 1, code_base, 64, 0, 0, 64, 56, 8, 64, 0, 0)
    struct.pack_into("<IIQQQQQQ", image, 64, 1, 6, 0, 0, 0, data_size, data_size, 0x1000)
    struct.pack_into("<IIQQQQQQ", image, 120, 2, 6, 0x400, 0x400, 0x400, 0x100, 0x100, 8)
    struct.pack_into("<IIQQQQQQ", image, 176, 1, 5, code_base, code_base, code_base, 0x200, 0x200, 0x1000)
    for idx in range(3, 8):
        struct.pack_into("<IIQQQQQQ", image, 64 + idx * 56, 0x6fffff01, 0, 0, 0, 0, 0, 0, 1)

    if import_symbol is not None:
        all_relocs = [(slot, (1 << 32) | rel_type, addend)]
        if extra_relocations:
            all_relocs.extend(extra_relocations)

        plt_relocs = [r for r in all_relocs if (r[1] & 0xFFFFFFFF) == 7]
        non_plt_relocs = [r for r in all_relocs if (r[1] & 0xFFFFFFFF) != 7]

        plt_off = 0x700
        plt_sz = len(plt_relocs) * 24
        rela_off = 0x700 + plt_sz
        rela_sz = len(non_plt_relocs) * 24

        for idx, relocation in enumerate(plt_relocs):
            struct.pack_into("<QQq", image, plt_off + idx * 24, *relocation)
        for idx, relocation in enumerate(non_plt_relocs):
            struct.pack_into("<QQq", image, rela_off + idx * 24, *relocation)

        strtab = b"\x00" + import_symbol + b"\x00" + import_library + b"\x00"
        lib_offset = 1 + len(import_symbol) + 1
        tags = [
            (1, lib_offset),
            (5, 0x600),
            (10, len(strtab)),
            (6, 0x620),
            (11, 24),
            (3, slot),
            (2, plt_sz),
            (20, 7),
            (23, plt_off if plt_sz > 0 else 0x7a0),
            (7, rela_off if rela_sz > 0 else 0x7a0),
            (8, rela_sz),
            (9, 24),
            (0x6100003f, 48),
            (0, 0),
        ]
        image[0x600:0x600 + len(strtab)] = strtab
        struct.pack_into("<IBBHQQ", image, 0x620 + 24, 1, (1 << 4) | sym_type, 0, 0, 0, 0)
    else:
        tags = [
            (5, 0x600),
            (10, 1),
            (6, 0x620),
            (11, 24),
            (7, 0x700),
            (8, 0),
            (9, 24),
            (0, 0),
        ]

    for idx, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x400 + idx * 16, *tag)

    image[code_base:code_base + len(stub_code)] = stub_code
    return bytes(image)


def guest_module_fixture(stub_code, import_symbol=b"pathconf", import_library=b"libkernel.prx", rel_type=7, addend=0, sym_type=2, slot=0x2050, extra_relocations=None, data_memory=0x400):
    image = bytearray(guest_fixture(b"\x90" * 6))
    struct.pack_into("<Q", image, 120 + 40, data_memory)
    image[0x440:0x440 + len(stub_code)] = stub_code
    if import_symbol is not None:
        strtab = b"\x00" + import_symbol + b"\x00" + import_library + b"\x00"
        image[0x800:0x800 + len(strtab)] = strtab
        struct.pack_into("<IBBHQQ", image, 0x820 + 24, 1, (1 << 4) | sym_type, 0, 0, 0, 0)
        struct.pack_into("<II", image, 0x840, 1, 2)
        rela_offset = 0x8C0
        rela_mapped = 0x22C0
        all_relocs = [(slot, (1 << 32) | rel_type, addend)]
        if extra_relocations:
            all_relocs.extend(extra_relocations)

        plt_relocs = [r for r in all_relocs if (r[1] & 0xFFFFFFFF) == 7]
        non_plt_relocs = [r for r in all_relocs if (r[1] & 0xFFFFFFFF) != 7]

        plt_sz = len(plt_relocs) * 24
        rela_sz = len(non_plt_relocs) * 24

        for idx, relocation in enumerate(plt_relocs):
            struct.pack_into("<QQq", image, rela_offset + idx * 24, *relocation)
        for idx, relocation in enumerate(non_plt_relocs):
            struct.pack_into("<QQq", image, rela_offset + plt_sz + idx * 24, *relocation)

        tags = [
            (1, 1 + len(import_symbol) + 1),
            (5, 0x2200),
            (10, len(strtab)),
            (6, 0x2220),
            (11, 24),
            (4, 0x2240),
            (0x6100003f, 48),
            (23, rela_mapped),
            (2, plt_sz),
            (20, 7),
            (7, rela_mapped + plt_sz),
            (8, rela_sz),
            (9, 24),
            (0, 0),
        ]
        struct.pack_into("<IIQQQQQQ", image, 176, 2, 6, 0x600, 0x2000, 0x2000, len(tags) * 16, len(tags) * 16, 8)
        for idx, tag in enumerate(tags):
            struct.pack_into("<qQ", image, 0x600 + idx * 16, *tag)
    return bytes(image)


def relocations(image):
    tags = dynamic_tags(image)
    entries = []
    for address, size in ((7, 8), (23, 2)):
        if address not in tags or tags.get(size, 0) == 0:
            continue
        table = file_offset(image, tags[address])
        for position in range(table, table + tags[size], 24):
            offset, info = struct.unpack_from("<QQ", image, position)
            entries.append((offset, info & 0xFFFFFFFF, symbol_name(image, tags, info >> 32) if info >> 32 else ""))
    return entries


def route_relocations(image):
    names = {nid(name) for _, name in ROUTES}
    return [(offset, name) for offset, kind, name in relocations(image) if kind in (6, 7) and name in names]


def writable_memory(image, address, size):
    phoff, = struct.unpack_from("<Q", image, 32)
    phsize, phcount = struct.unpack_from("<HH", image, 54)
    for index in range(phcount):
        kind, flags, _, vaddr, _, _, memory, _ = struct.unpack_from("<IIQQQQQQ", image, phoff + index * phsize)
        if kind == 1 and flags & 2 and vaddr <= address and address + size <= vaddr + memory:
            return True
    return False


def convert(relinker, source, output, *options):
    return subprocess.run([str(relinker), *options, str(source), str(output)], capture_output=True, text=True, timeout=30)


def executable_stubs(relinked, platform, code, size):
    if platform == "windows":
        sections = pe_sections(relinked)
        code_sec = next(s for s in sections if s[0].startswith(b".elf") and (s[4] & 0x20000000))
        return pe_bytes_at(relinked, sections, code_sec[1], size)
    if platform == "macos":
        macho = MachO(relinked)
        seg = next(s for s in macho.segments if s["name"] == "__ELF1")
        return relinked[seg["fileoff"]:seg["fileoff"] + size]
    loads = elf_loads(relinked)
    code_load = next(header for header in loads if (header[1] & 1))
    return elf_bytes_at(relinked, loads, code_load[3], size)


def jump_target(stub_bytes, address):
    assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
    assert stub_bytes[6:13] == b"\x90" * 7, stub_bytes.hex()
    return address + 6 + struct.unpack_from("<i", stub_bytes, 2)[0]


def check_added_imports(relinked, platform, expected, code_address):
    if platform == "linux":
        loads = elf_loads(relinked)
        base = next(header for header in loads if (header[1] & 1))[3] - code_address
        added = [(offset - base, name) for offset, name in route_relocations(relinked)]
        assert sorted(added) == sorted((slot, nid(name)) for slot, name in expected), (added, expected)
        for slot, _ in expected:
            assert writable_memory(relinked, slot + base, 8), hex(slot)
        assert needed_libraries(relinked).count(LIBKERNEL_SYS) == 1, needed_libraries(relinked)
    elif platform == "macos":
        macho = MachO(relinked)
        assert "@rpath/" + LIBKERNEL_SYS in macho.dylibs, macho.dylibs
        linkedit = macho.segment("__LINKEDIT")
        binds = relinked[linkedit["fileoff"]:linkedit["fileoff"] + linkedit["filesize"]]
        for _, name in expected:
            assert ("_" + nid(name)).encode() in binds, name
    else:
        assert ("libs\\" + LIBKERNEL_SYS + "\0").encode("utf-16le") in relinked
        for _, name in expected:
            assert (nid(name) + "\0").encode() in relinked, name


def check_executable_routes(relinker, work):
    for number, name in ROUTES:
        for platform in ("linux", "windows", "macos"):
            case_name = f"added_{name}_{platform}"
            source = work / f"{case_name}.elf"
            output = work / f"{case_name}.out"
            source.write_bytes(fixture(stub(number), import_symbol=None, data_size=0xF00))
            options = ["--skip-sce-module"] + (["--windows"] if platform == "windows" else ["--macos"] if platform == "macos" else [])
            result = convert(relinker, source, output, *options)
            assert result.returncode == 0, (case_name, result.stdout, result.stderr)
            assert f"Routing SDK syscall stub {number} at code offset 0x1000" in result.stdout + result.stderr, (case_name, result.stdout)
            relinked = output.read_bytes()
            assert jump_target(executable_stubs(relinked, platform, 0x1000, 13), 0x1000) == 0xF00, case_name
            check_added_imports(relinked, platform, [(0xF00, name)], 0x1000)

    code = b"".join(stub(number) for number, _ in ROUTES) + STUB_9
    for platform in ("linux", "windows", "macos"):
        source = work / f"all_{platform}.elf"
        output = work / f"all_{platform}.out"
        source.write_bytes(fixture(code, import_symbol=None, data_size=0xF04))
        options = ["--skip-sce-module"] + (["--windows"] if platform == "windows" else ["--macos"] if platform == "macos" else [])
        result = convert(relinker, source, output, *options)
        assert result.returncode == 0, (platform, result.stdout, result.stderr)
        relinked = output.read_bytes()
        stubs = executable_stubs(relinked, platform, 0x1000, len(code))
        targets = [jump_target(stubs[index * 13:index * 13 + 13], 0x1000 + index * 13) for index in range(5)]
        assert targets == [0xF08, 0xF10, 0xF18, 0xF20, 0xF08], (platform, [hex(target) for target in targets])
        check_added_imports(relinked, platform, [(0xF08 + index * 8, name) for index, (_, name) in enumerate(ROUTES)], 0x1000)

    for symbol in (b"link", nid("link").encode(), b"link_nid_postfix", (nid("link") + "#A#B").encode()):
        source = work / "existing_link.elf"
        output = work / "existing_link.out"
        source.write_bytes(fixture(STUB_9, import_symbol=symbol, data_size=0xF00))
        result = convert(relinker, source, output, "--skip-sce-module")
        assert result.returncode == 0, (symbol, result.stdout, result.stderr)
        relinked = output.read_bytes()
        assert jump_target(executable_stubs(relinked, "linux", 0x1000, 13), 0x1000) == 0x800, symbol
        base = next(header for header in elf_loads(relinked) if (header[1] & 1))[3] - 0x1000
        assert [entry for entry in relocations(relinked) if entry[1] == 7 and entry[2] == symbol.decode().split("#")[0]], (symbol, relocations(relinked))
        assert all(offset == 0x800 + base for offset, _ in route_relocations(relinked)), (symbol, relocations(relinked))
        assert LIBKERNEL_SYS not in needed_libraries(relinked), needed_libraries(relinked)

    for symbol in (b"linkat", b"symlink", b"link_nid_postfi"):
        source = work / "near_name.elf"
        output = work / "near_name.out"
        source.write_bytes(fixture(STUB_9, import_symbol=symbol, data_size=0xF00))
        result = convert(relinker, source, output, "--skip-sce-module")
        assert result.returncode == 0, (symbol, result.stdout, result.stderr)
        relinked = output.read_bytes()
        assert jump_target(executable_stubs(relinked, "linux", 0x1000, 13), 0x1000) == 0xF00, symbol
        check_added_imports(relinked, "linux", [(0xF00, "link")], 0x1000)

    source = work / "declared_sys.elf"
    output = work / "declared_sys.out"
    source.write_bytes(fixture(stub(58), import_symbol=b"other", import_library=b"libkernel_sys.sprx", data_size=0xF00))
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode == 0, (result.stdout, result.stderr)
    relinked = output.read_bytes()
    assert jump_target(executable_stubs(relinked, "linux", 0x1000, 13), 0x1000) == 0xF00
    assert needed_libraries(relinked) == [LIBKERNEL_SYS], needed_libraries(relinked)

    for level in ("1", "2"):
        for label, image, slot, name in (("added", fixture(stub(57), import_symbol=b"other", rel_type=6, data_size=0xF00), 0xF00, nid("symlink")),
                                         ("existing", fixture(STUB_191, rel_type=6, data_size=0xF00), 0x800, "pathconf")):
            source = work / f"filter_{level}_{label}.elf"
            output = work / f"filter_{level}_{label}.out"
            source.write_bytes(image)
            result = convert(relinker, source, output, "--skip-sce-module", f"unused-filter={level}")
            assert result.returncode == 0, (level, label, result.stdout, result.stderr)
            relinked = output.read_bytes()
            assert jump_target(executable_stubs(relinked, "linux", 0x1000, 13), 0x1000) == slot, (level, label)
            loads = elf_loads(relinked)
            base = next(header for header in loads if (header[1] & 1))[3] - 0x1000
            assert (slot + base, 6, name) in relocations(relinked), (level, label, relocations(relinked))

    for library, slot in (("libkernel.prx", 0x4A20), ("libc.prx", 0x4F00)):
        image = executable(library, nid("link") + "#A#B")
        struct.pack_into("<QQ", image, 64 + 32, 0xF00, 0xF00)
        image[0x4000:0x4000 + 13] = STUB_9
        source = work / "declared_library.elf"
        output = work / "declared_library.out"
        source.write_bytes(image)
        result = convert(relinker, source, output, "--skip-sce-module")
        assert result.returncode == 0, (library, result.stdout, result.stderr)
        assert jump_target(executable_stubs(output.read_bytes(), "linux", 0x4000, 13), 0x4000) == slot, library

    overlapped = bytearray(fixture(STUB_9, import_symbol=None, data_size=0xF00))
    struct.pack_into("<IIQQQQQQ", overlapped, 64 + 3 * 56, 1, 6, 0xF00, 0xF00, 0xF00, 0x10, 0x10, 0x10)
    source = work / "overlapped_tail.elf"
    output = work / "overlapped_tail.out"
    source.write_bytes(overlapped)
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert jump_target(executable_stubs(output.read_bytes(), "linux", 0x1000, 13), 0x1000) == 0xF10
    check_added_imports(output.read_bytes(), "linux", [(0xF10, "link")], 0x1000)

    relro =bytearray(fixture(STUB_9, import_symbol=None, data_size=0xF00))
    struct.pack_into("<IIQQQQQQ", relro, 64 + 3 * 56, 0x6474E552, 4, 0x800, 0x800, 0x800, 0x700, 0x700, 1)
    source = work / "relro_tail.elf"
    output = work / "relro_tail.out"
    source.write_bytes(relro)
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode != 0, (result.stdout, result.stderr)
    assert "Homebrew ps5-payload-dev syscall stub 9 cannot be routed: missing libkernel link import, and there is no room for an 8-byte import slot" in result.stderr, result.stderr

    source = work / "no_room_link.elf"
    output = work / "no_room_link.out"
    source.write_bytes(fixture(STUB_9, import_symbol=None))
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode != 0, (result.stdout, result.stderr)
    assert "Homebrew ps5-payload-dev syscall stub 9 cannot be routed: missing libkernel link import, and there is no room for an 8-byte import slot after a writable PT_LOAD segment within reach of the stub" in result.stderr, result.stderr
    result = convert(relinker, source, output, "--skip-sce-module", "--trap-sdk-syscall-stubs")
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert executable_stubs(output.read_bytes(), "linux", 0x1000, 13)[10:12] == b"\x0f\x0b"

    for label, code, message in (("unrouted", STUB_20, "syscall number 20; it is a ps5-payload-dev SDK syscall stub"),
                                 ("near_miss", NEAR_MISS_9, "syscall number 9")):
        source = work / f"{label}_room.elf"
        output = work / f"{label}_room.out"
        source.write_bytes(fixture(code, import_symbol=None, data_size=0xF00))
        result = convert(relinker, source, output, "--skip-sce-module")
        assert result.returncode != 0, (label, result.stdout, result.stderr)
        assert "Forbidden syscall instruction at code offset 0x" in result.stderr and message in result.stderr, (label, result.stderr)
        assert "Routing SDK syscall stub" not in result.stdout + result.stderr, (label, result.stdout)
    source = work / "unrouted_room.elf"
    output = work / "unrouted_trap.out"
    result = convert(relinker, source, output, "--skip-sce-module", "--trap-sdk-syscall-stubs")
    assert result.returncode == 0, (result.stdout, result.stderr)
    relinked = output.read_bytes()
    assert executable_stubs(relinked, "linux", 0x1000, 13)[10:12] == b"\x0f\x0b"
    assert 5 in dynamic_tags(relinked) and not route_relocations(relinked), relocations(relinked)
    assert LIBKERNEL_SYS not in needed_libraries(relinked)


def check_module_routes(relinker, work):
    for number, name in ROUTES:
        for platform in ("linux", "windows", "macos"):
            case_dir = work / f"guest_added_{name}_{platform}"
            mods_dir = case_dir / "sce_module"
            mods_dir.mkdir(parents=True)
            (mods_dir / "sample.prx").write_bytes(guest_module_fixture(stub(number), import_symbol=None))
            source = case_dir / "input.elf"
            source.write_bytes(main_fixture())
            output = case_dir / f"output_{platform}.bin"
            options = ["--windows"] if platform == "windows" else ["--macos"] if platform == "macos" else []
            result = convert(relinker, source, output, *options)
            assert result.returncode == 0, (number, platform, result.stdout, result.stderr)
            assert f"Routing SDK syscall stub {number} at code offset 0x1040" in result.stdout + result.stderr, result.stdout
            image = (output.parent / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
            if platform == "windows":
                sections = pe_sections(image)
                base = next(section[1] for section in sections if section[0] == b".elf0")
                stub_bytes = pe_bytes_at(image, sections, base + 0x40, 13)
                assert ("libs\\" + LIBKERNEL_SYS + "\0").encode("utf-16le") in output.read_bytes()
                assert (nid(name) + "\0").encode() in output.read_bytes() + image, name
            elif platform == "macos":
                macho = MachO(image)
                seg0 = next(s for s in macho.segments if s["name"] == "__ELF0")
                stub_bytes = image[seg0["fileoff"] + 0x40:seg0["fileoff"] + 0x40 + 13]
                assert any(dylib.endswith(LIBKERNEL_SYS) for dylib in macho.dylibs), macho.dylibs
                linkedit = macho.segment("__LINKEDIT")
                assert ("_" + nid(name)).encode() in image[linkedit["fileoff"]:linkedit["fileoff"] + linkedit["filesize"]], name
            else:
                stub_bytes = elf_bytes_at(image, elf_loads(image), 0x1040, 13)
                assert (0x2400, 6, nid(name)) in relocations(image), relocations(image)
                assert writable_memory(image, 0x2400, 8)
                assert LIBKERNEL_SYS in needed_libraries(image), needed_libraries(image)
            assert jump_target(stub_bytes, 0x1040) == 0x2400, (number, platform)

    case_dir = work / "guest_all"
    (case_dir / "sce_module").mkdir(parents=True)
    code = b"".join(stub(number) for number, _ in ROUTES) + STUB_9
    (case_dir / "sce_module" / "sample.prx").write_bytes(guest_module_fixture(code, import_symbol=b"other", import_library=b"libkernel_sys.sprx", rel_type=6))
    source = case_dir / "input.elf"
    source.write_bytes(main_fixture())
    result = convert(relinker, source, case_dir / "output.elf")
    assert result.returncode == 0, (result.stdout, result.stderr)
    image = (case_dir / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
    stubs = elf_bytes_at(image, elf_loads(image), 0x1040, len(code))
    targets = [jump_target(stubs[index * 13:index * 13 + 13], 0x1040 + index * 13) for index in range(5)]
    assert targets == [0x2400, 0x2408, 0x2410, 0x2418, 0x2400], [hex(target) for target in targets]
    assert sorted(route_relocations(image)) == [(0x2400 + index * 8, nid(name)) for index, (_, name) in enumerate(ROUTES)], route_relocations(image)
    assert needed_libraries(image).count(LIBKERNEL_SYS) == 1, needed_libraries(image)

    case_dir = work / "guest_no_room"
    mods_dir = case_dir / "sce_module"
    mods_dir.mkdir(parents=True)
    (mods_dir / "sample.prx").write_bytes(guest_module_fixture(stub(58), import_symbol=None, data_memory=0x1000))
    source = case_dir / "input.elf"
    source.write_bytes(main_fixture())
    result = convert(relinker, source, case_dir / "output.elf")
    assert result.returncode != 0, (result.stdout, result.stderr)
    assert "Homebrew ps5-payload-dev syscall stub 58 cannot be routed: missing libkernel readlink import in " in result.stderr, result.stderr
    result = convert(relinker, source, case_dir / "output_trapped.elf", "--trap-sdk-syscall-stubs")
    assert result.returncode == 0, (result.stdout, result.stderr)
    image = (case_dir / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
    assert elf_bytes_at(image, elf_loads(image), 0x1040, 13)[10:12] == b"\x0f\x0b"
    assert not route_relocations(image), relocations(image)
    assert LIBKERNEL_SYS not in needed_libraries(image), needed_libraries(image)


def far_executable():
    image = bytearray(fixture(STUB_191, data_size=0xF00)) + bytearray(0x200)
    struct.pack_into("<Q", image, 24, 0x100001000)
    struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 1, 6, 0, 0x100000000, 0x100000000, 0, 0xF00, 0x1000)
    struct.pack_into("<IIQQQQQQ", image, 64 + 4 * 56, 1, 5, 0x1200, 0x100001000, 0x100001000, 0x200, 0x200, 0x1000)
    image[0x1200:0x1200 + 13] = STUB_191
    return bytes(image)


def far_module():
    image = bytearray(guest_module_fixture(STUB_191)) + bytearray(0x100)
    struct.pack_into("<H", image, 56, 5)
    struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 1, 6, 0, 0x100002000, 0x100002000, 0, 0x400, 0x100)
    struct.pack_into("<IIQQQQQQ", image, 64 + 4 * 56, 1, 5, 0xA00, 0x100001000, 0x100001000, 0x100, 0x100, 0x100)
    image[0xA00:0xA00 + 13] = STUB_191
    return bytes(image)


def link_provider(soname):
    image = provider(0, soname=soname) if soname else provider(0)
    strings = b"\0" + nid("link").encode() + b"\0"
    if soname:
        struct.pack_into("<qQ", image, 0x680, 14, len(strings))
        strings += soname.encode() + b"\0"
        struct.pack_into("<qQ", image, 0x610, 10, len(strings))
    else:
        struct.pack_into("<Q", image, 0x618, len(strings))
    image[0x800:0x800 + len(strings)] = strings
    return image


def check_review_cases(relinker, work):
    interior = bytes.fromhex("48 b8 90 48 c7 c0 09 00 00 00 49 89 ca 0f 05 c3")
    source = work / "interior_window.elf"
    output = work / "interior_window.out"
    source.write_bytes(fixture(interior, import_symbol=None, data_size=0xF00))
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode != 0, (result.stdout, result.stderr)
    assert "Forbidden syscall instruction at code offset 0x100d" in result.stderr, result.stderr
    assert "Routing SDK syscall stub" not in result.stdout + result.stderr, result.stdout

    source = work / "far_stub.elf"
    output = work / "far_stub.out"
    source.write_bytes(far_executable())
    result = convert(relinker, source, output, "--skip-sce-module")
    assert result.returncode == 0, (result.stdout, result.stderr)
    relinked = output.read_bytes()
    loads = elf_loads(relinked)
    base = min(header[3] for header in loads if header[1] & 1) - 0x1000
    assert jump_target(elf_bytes_at(relinked, loads, base + 0x1000, 13), base + 0x1000) == base + 0x800
    assert jump_target(elf_bytes_at(relinked, loads, base + 0x100001000, 13), base + 0x100001000) == base + 0x100000F00
    assert (base + 0x100000F00, 6, nid("pathconf")) in relocations(relinked), relocations(relinked)

    case_dir = work / "far_module"
    (case_dir / "sce_module").mkdir(parents=True)
    (case_dir / "sce_module" / "sample.prx").write_bytes(far_module())
    source = case_dir / "input.elf"
    source.write_bytes(main_fixture())
    result = convert(relinker, source, case_dir / "output.elf")
    assert result.returncode == 0, (result.stdout, result.stderr)
    image = (case_dir / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
    assert jump_target(elf_bytes_at(image, elf_loads(image), 0x1040, 13), 0x1040) == 0x2050
    assert jump_target(elf_bytes_at(image, elf_loads(image), 0x100001000, 13), 0x100001000) == 0x100002400
    assert (0x100002400, 6, nid("pathconf")) in relocations(image), relocations(image)

    for file_name, soname, shown in ((LIBKERNEL_SYS, None, LIBKERNEL_SYS), ("libkernel_sys.sprx", None, "libkernel_sys.sprx"), ("other.prx", "libkernel_sys.sprx", "libkernel_sys.sprx")):
        for platform in ("linux", "windows", "macos"):
            case_dir = work / f"bundled_kernel_{file_name}_{platform}"
            modules = case_dir / "sce_module"
            modules.mkdir(parents=True)
            (modules / "sample.prx").write_bytes(guest_module_fixture(STUB_9, import_symbol=None))
            (modules / file_name).write_bytes(link_provider(soname))
            source = case_dir / "input.elf"
            source.write_bytes(main_fixture())
            options = ["--windows"] if platform == "windows" else ["--macos"] if platform == "macos" else []
            result = convert(relinker, source, case_dir / "output.bin", *options)
            assert result.returncode != 0, (file_name, platform, result.stdout, result.stderr)
            assert "Homebrew ps5-payload-dev syscall stub 9 cannot be routed: missing libkernel link import in " in result.stderr, result.stderr
            assert f"{shown} is a bundled module" in result.stderr, result.stderr
            result = convert(relinker, source, case_dir / "output_trapped.bin", "--trap-sdk-syscall-stubs", *options)
            assert result.returncode == 0, (file_name, platform, result.stdout, result.stderr)
            if platform == "linux":
                image = (case_dir / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
                assert elf_bytes_at(image, elf_loads(image), 0x1040, 13)[10:12] == b"\x0f\x0b"

    for file_name, soname, symbol, library in ((LIBKERNEL_SYS, None, nid("link") + "#guest", f"$ORIGIN/app0/sce_module/{LIBKERNEL_SYS}.guest.prx"),
                                               ("libkernel_sys.sprx", None, nid("link") + "#guest", "$ORIGIN/app0/sce_module/libkernel_sys.sprx.guest.prx"),
                                               ("other.prx", "libkernel_sys.sprx", nid("link"), LIBKERNEL_SYS)):
        case_dir = work / f"bundled_kernel_executable_{file_name}"
        (case_dir / "sce_module").mkdir(parents=True)
        (case_dir / "sce_module" / file_name).write_bytes(link_provider(soname))
        source = case_dir / "input.elf"
        source.write_bytes(fixture(STUB_9, import_symbol=None, data_size=0xF00))
        result = convert(relinker, source, case_dir / "output.bin")
        assert result.returncode == 0, (file_name, result.stdout, result.stderr)
        relinked = (case_dir / "output.bin").read_bytes()
        assert [name for _, kind, name in relocations(relinked) if kind == 6] == [symbol], relocations(relinked)
        assert library in needed_libraries(relinked), needed_libraries(relinked)


def check_native_windows(relinker, work):
    import ctypes
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    helpers = work / "native-helpers" / "prx"
    helpers.mkdir(parents=True)
    arguments = bytes.fromhex("48 8d 04 fe 48 c1 e2 06 48 01 d0 c3")
    failure = bytes.fromhex("48 c7 c0 ff ff ff ff c3")
    providers = [(f"{name}_arguments", name, arguments) for _, name in ROUTES] + [("link_failure", "link", failure)]
    for label, name, code in providers:
        image = provider(0, code=code)
        strings = b"\0" + nid(name).encode() + b"\0"
        image[0x800:0x800 + len(strings)] = strings
        struct.pack_into("<Q", image, 0x618, len(strings))
        (helpers / (label + ".prx")).write_bytes(image)
    empty = provider(0, main_stack_entry=True)
    empty[0x800:0x80c] = b"\0other#A#B\0\0"
    (helpers / "empty.prx").write_bytes(empty)
    (helpers.parent / "input.elf").write_bytes(executable("empty.prx", "shared#A#B"))
    result = convert(relinker, helpers.parent / "input.elf", helpers.parent / "output.exe", "--windows")
    assert result.returncode == 0, result.stderr
    converted = helpers.parent / "app0" / "prx"
    entry = bytes.fromhex("48 83 ec 08 bf 01 00 00 00 be 02 00 00 00 ba 03 00 00 00 e8 d8 ff ff ff 48 83 c4 08 c3")
    for (number, name), (label, expected) in [((number, name), (f"{name}_arguments", 202)) for number, name in ROUTES] + [((9, "link"), ("link_failure", 0xFFFFFFFF))]:
        case = work / f"native-{label}"
        libraries = case / "libs"
        libraries.mkdir(parents=True)
        (case / "prx").mkdir()
        (libraries / LIBKERNEL_SYS).write_bytes((converted / (label + ".prx.guest.prx")).read_bytes())
        for sibling in ("libkernel.prx", "libkernel_web.prx", "libc.prx"):
            (libraries / sibling).write_bytes((converted / "empty.prx.guest.prx").read_bytes())
        image = main_fixture()
        struct.pack_into("<I", image, 68, 7)
        struct.pack_into("<QQ", image, 64 + 32, 0xF00, 0xF00)
        struct.pack_into("<Q", image, 24, 0x4010)
        image[0x4000:0x4000 + 13] = stub(number)
        image[0x4010:0x4010 + len(entry)] = entry
        source = case / "input.elf"
        source.write_bytes(image)
        output = case / "output.exe"
        result = convert(relinker, source, output, "--windows")
        assert result.returncode == 0, (label, result.stdout, result.stderr)
        assert f"Routing SDK syscall stub {number} at code offset 0x4000" in result.stdout + result.stderr, (label, result.stdout)
        run = subprocess.run([str(output)], capture_output=True, text=True, timeout=30)
        assert run.returncode & 0xFFFFFFFF == expected, (label, run.returncode, run.stdout, run.stderr)


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-syscall-route-") as directory:
        work = Path(directory)

        for symbol in (b"pathconf", b"oc98+zOImus"):
            for platform in ("linux", "windows", "macos"):
                case_name = f"{symbol.decode()}_{platform}"
                source = work / f"{case_name}.elf"
                output = work / f"{case_name}.out"
                source.write_bytes(fixture(STUB_191, import_symbol=symbol))

                options = ["--skip-sce-module"]
                if platform == "windows":
                    options.append("--windows")
                elif platform == "macos":
                    options.append("--macos")

                result = subprocess.run(
                    [str(relinker), *options, str(source), str(output)],
                    capture_output=True, text=True, timeout=20,
                )
                assert result.returncode == 0, (case_name, result.stdout, result.stderr)
                assert "Routing SDK syscall stub 191 at code offset 0x1000" in result.stdout + result.stderr, (case_name, result.stdout)

                relinked = output.read_bytes()
                if platform == "windows":
                    sections = pe_sections(relinked)
                    code_sec = next(s for s in sections if s[0].startswith(b".elf") and (s[4] & 0x20000000))
                    stub_bytes = pe_bytes_at(relinked, sections, code_sec[1], 13)
                elif platform == "macos":
                    macho = MachO(relinked)
                    seg = next(s for s in macho.segments if s["name"] == "__ELF1")
                    stub_bytes = relinked[seg["fileoff"]:seg["fileoff"] + 13]
                else:
                    loads = elf_loads(relinked)
                    code_load = next(header for header in loads if (header[1] & 1))
                    stub_bytes = elf_bytes_at(relinked, loads, code_load[3], 13)

                assert stub_bytes[0:2] == b"\xff\x25", (case_name, stub_bytes.hex())
                assert stub_bytes[6:13] == b"\x90" * 7, (case_name, stub_bytes.hex())
                disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
                assert 0x1000 + 6 + disp32 == 0x800, (case_name, hex(disp32))

        for rel_type in (6, 1):
            case_name = f"main_rel_{rel_type}"
            source = work / f"{case_name}.elf"
            output = work / f"{case_name}.out"
            source.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=rel_type))
            result = subprocess.run(
                [str(relinker), "--skip-sce-module", str(source), str(output)],
                capture_output=True, text=True, timeout=20,
            )
            assert result.returncode == 0, (case_name, result.stdout, result.stderr)
            relinked = output.read_bytes()
            loads = elf_loads(relinked)
            code_load = next(header for header in loads if (header[1] & 1))
            stub_bytes = elf_bytes_at(relinked, loads, code_load[3], 13)
            assert stub_bytes[0:2] == b"\xff\x25", (case_name, stub_bytes.hex())
            assert stub_bytes[6:13] == b"\x90" * 7, (case_name, stub_bytes.hex())
            disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
            assert 0x1000 + 6 + disp32 == 0x800, (case_name, hex(disp32))

        nonzero_addend_src = work / "nonzero_addend.elf"
        nonzero_addend_out = work / "nonzero_addend.out"
        nonzero_addend_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(nonzero_addend_src), str(nonzero_addend_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure when R_X86_64_64 addend is nonzero"
        assert "Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import" in result.stderr, result.stderr

        nonzero_trap_out = work / "nonzero_trap.out"
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", "--trap-sdk-syscall-stubs", str(nonzero_addend_src), str(nonzero_trap_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        trapped_loads = elf_loads(nonzero_trap_out.read_bytes())
        trapped_code = next(header for header in trapped_loads if (header[1] & 1))
        trapped_bytes = elf_bytes_at(nonzero_trap_out.read_bytes(), trapped_loads, trapped_code[3], 13)
        assert trapped_bytes[10:12] == b"\x0f\x0b", trapped_bytes.hex()

        nonzero_room_src = work / "nonzero_addend_room.elf"
        nonzero_room_out = work / "nonzero_addend_room.out"
        nonzero_room_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4, data_size=0xF00))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(nonzero_room_src), str(nonzero_room_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert jump_target(executable_stubs(nonzero_room_out.read_bytes(), "linux", 0x1000, 13), 0x1000) == 0xF00
        check_added_imports(nonzero_room_out.read_bytes(), "linux", [(0xF00, "pathconf")], 0x1000)

        unsupported_rel_src = work / "unsupported_rel.elf"
        unsupported_rel_out = work / "unsupported_rel.out"
        unsupported_rel_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=2))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(unsupported_rel_src), str(unsupported_rel_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure when relocation type is unsupported"
        assert "Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import" in result.stderr, result.stderr

        unsupported_trap_out = work / "unsupported_trap.out"
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", "--trap-sdk-syscall-stubs", str(unsupported_rel_src), str(unsupported_trap_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        trapped_loads = elf_loads(unsupported_trap_out.read_bytes())
        trapped_code = next(header for header in trapped_loads if (header[1] & 1))
        trapped_bytes = elf_bytes_at(unsupported_trap_out.read_bytes(), trapped_loads, trapped_code[3], 13)
        assert trapped_bytes[10:12] == b"\x0f\x0b", trapped_bytes.hex()

        object_sym_src = work / "object_sym.elf"
        object_sym_out = work / "object_sym.out"
        object_sym_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=7, sym_type=1))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(object_sym_src), str(object_sym_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure when symbol is STT_OBJECT"
        assert "Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import" in result.stderr, result.stderr

        mixed_bad_first_src = work / "mixed_bad_first.elf"
        mixed_bad_first_out = work / "mixed_bad_first.out"
        mixed_bad_first_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4, slot=0x808, extra_relocations=[(0x800, (1 << 32) | 7, 0)]))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(mixed_bad_first_src), str(mixed_bad_first_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        relinked = mixed_bad_first_out.read_bytes()
        loads = elf_loads(relinked)
        code_load = next(header for header in loads if (header[1] & 1))
        stub_bytes = elf_bytes_at(relinked, loads, code_load[3], 13)
        assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
        disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
        assert 0x1000 + 6 + disp32 == 0x800, hex(disp32)

        mixed_good_first_src = work / "mixed_good_first.elf"
        mixed_good_first_out = work / "mixed_good_first.out"
        mixed_good_first_src.write_bytes(fixture(STUB_191, import_symbol=b"pathconf", rel_type=7, addend=0, extra_relocations=[(0x808, (1 << 32) | 1, 4)]))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(mixed_good_first_src), str(mixed_good_first_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        relinked = mixed_good_first_out.read_bytes()
        loads = elf_loads(relinked)
        code_load = next(header for header in loads if (header[1] & 1))
        stub_bytes = elf_bytes_at(relinked, loads, code_load[3], 13)
        assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
        disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
        assert 0x1000 + 6 + disp32 == 0x800, hex(disp32)

        no_import_source = work / "no_import.elf"
        no_import_out = work / "no_import.out"
        no_import_source.write_bytes(fixture(STUB_191, import_symbol=None))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(no_import_source), str(no_import_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure when pathconf import is missing"
        assert "Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import" in result.stderr, result.stderr
        assert "--trap-sdk-syscall-stubs replaces the stub's syscall with UD2" in result.stderr, result.stderr
        assert "Routing SDK syscall stub" not in result.stdout + result.stderr, result.stdout

        trap_out = work / "trapped.out"
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", "--trap-sdk-syscall-stubs", str(no_import_source), str(trap_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert "Trapping SDK syscall instruction at code offset 0x100a" in result.stdout + result.stderr, result.stdout
        assert "Routing SDK syscall stub" not in result.stdout + result.stderr, result.stdout
        trapped_loads = elf_loads(trap_out.read_bytes())
        trapped_code_load = next(header for header in trapped_loads if (header[1] & 1))
        trapped_bytes = elf_bytes_at(trap_out.read_bytes(), trapped_loads, trapped_code_load[3], 13)
        assert trapped_bytes[10:12] == b"\x0f\x0b", trapped_bytes.hex()

        unrouted_source = work / "unrouted.elf"
        unrouted_out = work / "unrouted.out"
        unrouted_source.write_bytes(fixture(STUB_20, import_symbol=b"pathconf"))
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(unrouted_source), str(unrouted_out)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure for unrouted syscall number 20"
        assert "Forbidden syscall instruction" in result.stderr, result.stderr

        for symbol in (b"pathconf", b"oc98+zOImus"):
            for platform in ("linux", "windows", "macos"):
                case_dir = work / f"guest_{symbol.decode()}_{platform}"
                mods_dir = case_dir / "sce_module"
                mods_dir.mkdir(parents=True)
                (mods_dir / "sample.prx").write_bytes(guest_module_fixture(STUB_191, import_symbol=symbol))

                source = case_dir / "input.elf"
                source.write_bytes(main_fixture())
                output = case_dir / f"output_{platform}.bin"
                options = []
                if platform == "windows":
                    options.append("--windows")
                elif platform == "macos":
                    options.append("--macos")

                result = subprocess.run(
                    [str(relinker), *options, str(source), str(output)],
                    capture_output=True, text=True, timeout=20,
                )
                assert result.returncode == 0, (result.stdout, result.stderr)
                assert "Routing SDK syscall stub 191 at code offset 0x1040" in result.stdout + result.stderr, result.stdout

                converted = output.parent / "app0" / "sce_module" / "sample.prx.guest.prx"
                image = converted.read_bytes()
                if platform == "windows":
                    sections = pe_sections(image)
                    base = next(section[1] for section in sections if section[0] == b".elf0")
                    stub_bytes = pe_bytes_at(image, sections, base + 0x40, 13)
                elif platform == "macos":
                    macho = MachO(image)
                    seg0 = next(s for s in macho.segments if s["name"] == "__ELF0")
                    stub_bytes = image[seg0["fileoff"] + 0x40:seg0["fileoff"] + 0x40 + 13]
                else:
                    loads = elf_loads(image)
                    stub_bytes = elf_bytes_at(image, loads, 0x1040, 13)

                assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
                assert stub_bytes[6:13] == b"\x90" * 7, stub_bytes.hex()
                disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
                assert 0x1040 + 6 + disp32 == 0x2050, (hex(disp32), stub_bytes.hex())

        for rel_type in (6, 1):
            guest_rel_dir = work / f"guest_rel_{rel_type}"
            mods_dir = guest_rel_dir / "sce_module"
            mods_dir.mkdir(parents=True)
            (mods_dir / "sample.prx").write_bytes(guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=rel_type))
            source = guest_rel_dir / "input.elf"
            source.write_bytes(main_fixture())
            output = guest_rel_dir / "output.elf"
            result = subprocess.run(
                [str(relinker), str(source), str(output)],
                capture_output=True, text=True, timeout=20,
            )
            assert result.returncode == 0, (result.stdout, result.stderr)
            converted = output.parent / "app0" / "sce_module" / "sample.prx.guest.prx"
            image = converted.read_bytes()
            loads = elf_loads(image)
            stub_bytes = elf_bytes_at(image, loads, 0x1040, 13)
            assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
            assert stub_bytes[6:13] == b"\x90" * 7, stub_bytes.hex()
            disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
            assert 0x1040 + 6 + disp32 == 0x2050, (hex(disp32), stub_bytes.hex())

        for label, options, module in (
                ("guest_nonzero", [], guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4)),
                ("guest_nonzero_trap", ["--trap-sdk-syscall-stubs"], guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4)),
                ("guest_object", [], guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=7, sym_type=1)),
                ("guest_no_import", [], guest_module_fixture(STUB_191, import_symbol=None)),
                ("guest_no_import_trap", ["--trap-sdk-syscall-stubs"], guest_module_fixture(STUB_191, import_symbol=None))):
            case_dir = work / label
            mods_dir = case_dir / "sce_module"
            mods_dir.mkdir(parents=True)
            (mods_dir / "sample.prx").write_bytes(module)
            source = case_dir / "input.elf"
            source.write_bytes(main_fixture())
            output = case_dir / "output.elf"
            result = subprocess.run(
                [str(relinker), *options, str(source), str(output)],
                capture_output=True, text=True, timeout=20,
            )
            assert result.returncode == 0, (label, result.stdout, result.stderr)
            image = (output.parent / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
            assert jump_target(elf_bytes_at(image, elf_loads(image), 0x1040, 13), 0x1040) == 0x2400, label
            assert (0x2400, 6, nid("pathconf")) in relocations(image), (label, relocations(image))

        for label, module, options in (
                ("guest_nonzero_no_room", guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4, data_memory=0x1000), []),
                ("guest_object_no_room", guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=7, sym_type=1, data_memory=0x1000), []),
                ("guest_no_import_no_room", guest_module_fixture(STUB_191, import_symbol=None, data_memory=0x1000), [])):
            case_dir = work / label
            mods_dir = case_dir / "sce_module"
            mods_dir.mkdir(parents=True)
            (mods_dir / "sample.prx").write_bytes(module)
            source = case_dir / "input.elf"
            source.write_bytes(main_fixture())
            output = case_dir / "output.elf"
            result = subprocess.run(
                [str(relinker), *options, str(source), str(output)],
                capture_output=True, text=True, timeout=20,
            )
            assert result.returncode != 0, label
            assert "Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import" in result.stderr, result.stderr
            assert "--trap-sdk-syscall-stubs replaces the stub's syscall with UD2" in result.stderr, result.stderr
            assert "Routing SDK syscall stub" not in result.stdout + result.stderr, result.stdout
            output_trapped = case_dir / "output_trapped.elf"
            result = subprocess.run(
                [str(relinker), "--trap-sdk-syscall-stubs", str(source), str(output_trapped)],
                capture_output=True, text=True, timeout=20,
            )
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert "Trapping SDK syscall instruction at code offset 0x104a" in result.stdout + result.stderr, result.stdout
            assert "Routing SDK syscall stub" not in result.stdout + result.stderr, result.stdout
            image = (output_trapped.parent / "app0" / "sce_module" / "sample.prx.guest.prx").read_bytes()
            stub_bytes = elf_bytes_at(image, elf_loads(image), 0x1040, 13)
            assert stub_bytes[10:12] == b"\x0f\x0b", stub_bytes.hex()

        guest_mixed_dir = work / "guest_mixed"
        mods_dir = guest_mixed_dir / "sce_module"
        mods_dir.mkdir(parents=True)
        (mods_dir / "sample.prx").write_bytes(guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=1, addend=4, slot=0x2058, extra_relocations=[(0x2050, (1 << 32) | 7, 0)]))
        source = guest_mixed_dir / "input.elf"
        source.write_bytes(main_fixture())
        output = guest_mixed_dir / "output.elf"
        result = subprocess.run(
            [str(relinker), str(source), str(output)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        converted = output.parent / "app0" / "sce_module" / "sample.prx.guest.prx"
        image = converted.read_bytes()
        loads = elf_loads(image)
        stub_bytes = elf_bytes_at(image, loads, 0x1040, 13)
        assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
        disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
        assert 0x1040 + 6 + disp32 == 0x2050, hex(disp32)

        guest_mixed_good_dir = work / "guest_mixed_good"
        mods_dir = guest_mixed_good_dir / "sce_module"
        mods_dir.mkdir(parents=True)
        (mods_dir / "sample.prx").write_bytes(guest_module_fixture(STUB_191, import_symbol=b"pathconf", rel_type=7, addend=0, slot=0x2050, extra_relocations=[(0x2058, (1 << 32) | 1, 4)]))
        source = guest_mixed_good_dir / "input.elf"
        source.write_bytes(main_fixture())
        output = guest_mixed_good_dir / "output.elf"
        result = subprocess.run(
            [str(relinker), str(source), str(output)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        converted = output.parent / "app0" / "sce_module" / "sample.prx.guest.prx"
        image = converted.read_bytes()
        loads = elf_loads(image)
        stub_bytes = elf_bytes_at(image, loads, 0x1040, 13)
        assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()
        disp32 = struct.unpack_from("<i", stub_bytes, 2)[0]
        assert 0x1040 + 6 + disp32 == 0x2050, hex(disp32)

        guest_patch_dir = work / "guest_patch_overlap"
        guest_patch_dir.mkdir()
        source = guest_patch_dir / "eboot.bin"
        source.write_bytes(fixture(STUB_191))
        (guest_patch_dir / "relinker-patches.toml").write_text(
            "format = 1\n\n[[patch]]\ntarget = \"eboot.bin\"\nva = 4096\nexpected = \"48\"\nvalue = \"48\"\ndescription = \"keep the routed stub byte\"\n",
            encoding="utf-8",
        )
        output = guest_patch_dir / "output.elf"
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(source), str(output)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode != 0, "Expected failure when a game patch overlaps the routed stub"
        assert "overlaps relinker patch" in result.stderr, result.stderr

        clear_patch_dir = work / "guest_patch_clear"
        clear_patch_dir.mkdir()
        source = clear_patch_dir / "eboot.bin"
        source.write_bytes(fixture(STUB_191))
        (clear_patch_dir / "relinker-patches.toml").write_text(
            "format = 1\n\n[[patch]]\ntarget = \"eboot.bin\"\nva = 4112\nexpected = \"00\"\nvalue = \"01\"\ndescription = \"flip one bit past the stub\"\n",
            encoding="utf-8",
        )
        output = clear_patch_dir / "output.elf"
        result = subprocess.run(
            [str(relinker), "--skip-sce-module", str(source), str(output)],
            capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0, (result.stdout, result.stderr)
        relinked = output.read_bytes()
        loads = elf_loads(relinked)
        code_load = next(header for header in loads if (header[1] & 1))
        stub_bytes = elf_bytes_at(relinked, loads, code_load[3], 13)
        assert stub_bytes[0:2] == b"\xff\x25", stub_bytes.hex()

        check_executable_routes(relinker, work)
        check_module_routes(relinker, work)
        check_review_cases(relinker, work)

    if os.name == "nt":
        with fixture_directory("anyps5-syscall-route-native-") as directory:
            check_native_windows(relinker, Path(directory))

    print("Guest syscall route tests passed")


if __name__ == "__main__":
    main()
