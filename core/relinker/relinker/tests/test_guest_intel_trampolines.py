from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_linux_load_alignment import fixture as executable_fixture


SITE = bytes.fromhex("f2 0f 78 db 08 08")
SITE_ADDRESSES = (0x1002, 0x1012)
PLAIN_SITE = b"\x90" * len(SITE)
RIP_DISPLACEMENT = 0x10F6
RIP_SITE = bytes.fromhex("0f 38 cc 15") + struct.pack("<i", RIP_DISPLACEMENT)
EXTRQ_SITE = bytes.fromhex("66 0f 78 c0 07 03")
SHORT_EXTRQ = bytes.fromhex("66 0f 79 c1")
ISLAND_ENTRY = bytes.fromhex("74 02 eb 04")
ISLAND_SITE = ISLAND_ENTRY + SHORT_EXTRQ + bytes.fromhex("48 83 c0 01") * 4
SHORT_TLS_LOAD = bytes.fromhex("64 48 8b 00")
CLZERO = bytes.fromhex("0f 01 fc")
CASES = (("plain", PLAIN_SITE), ("stub", SITE), ("rip", RIP_SITE), ("symbolic", SITE), ("extrq", EXTRQ_SITE), ("island", ISLAND_SITE))


def guest_fixture(site, symbolic=False, spacing=0x10):
    image = bytearray(0xA00)
    image[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHIQQQIHHHHHH", image, 16,
                     3, 62, 1, 0x1000, 64, 0, 0, 64, 56, 3, 64, 0, 0)
    struct.pack_into("<IIQQQQQQ", image, 64,
                     1, 5, 0x400, 0x1000, 0x1000, 0x100, 0x100, 0x100)
    struct.pack_into("<IIQQQQQQ", image, 120,
                     1, 6, 0x600, 0x2000, 0x2000, 0x400, 0x400, 0x100)
    tags = [(5, 0x2200), (10, 1), (6, 0x2220), (11, 24),
            (4, 0x2240), (7, 0x2300), (8, 0), (9, 24)]
    if symbolic:
        tags.append((30, 2))
    tags.append((0, 0))
    struct.pack_into("<IIQQQQQQ", image, 176,
                     2, 6, 0x600, 0x2000, 0x2000, len(tags) * 16, len(tags) * 16, 8)
    image[0x400:0x500] = b"\x90" * 0x100
    code = bytes((0xEB, len(site))) + site + b"\xc3"
    image[0x400:0x400 + len(code)] = code
    image[0x400 + spacing:0x400 + spacing + len(code)] = code
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x600 + index * 16, *tag)
    struct.pack_into("<II", image, 0x840, 1, 1)
    return image


def main_fixture():
    image = executable_fixture()
    struct.pack_into("<Q", image, 24, 0x4000)
    struct.pack_into("<QQ", image, 64 + 16, 0x4000, 0x4000)
    struct.pack_into("<QQ", image, 120 + 16, 0x4600, 0x4600)
    for index in (0, 2, 4):
        address, = struct.unpack_from("<Q", image, 0x4600 + index * 16 + 8)
        struct.pack_into("<Q", image, 0x4600 + index * 16 + 8, address + 0x4000)
    return image


def elf_loads(data):
    offset, = struct.unpack_from("<Q", data, 32)
    size, count = struct.unpack_from("<HH", data, 54)
    headers = [struct.unpack_from("<IIQQQQQQ", data, offset + index * size)
               for index in range(count)]
    return [header for header in headers if header[0] == 1]


def elf_bytes_at(data, loads, address, size):
    for header in loads:
        _, flags, offset, mapped, _, file_size, _, _ = header
        if flags & 1 and mapped <= address and address + size <= mapped + file_size:
            start = offset + address - mapped
            return data[start:start + size]
    raise AssertionError(f"Executable ELF address is unmapped: {address:#x}")


def pe_sections(data):
    header, = struct.unpack_from("<I", data, 0x3C)
    count, = struct.unpack_from("<H", data, header + 6)
    optional_size, = struct.unpack_from("<H", data, header + 20)
    offset = header + 24 + optional_size
    sections = []
    for index in range(count):
        current = offset + index * 40
        name = data[current:current + 8].split(b"\0", 1)[0]
        _, rva, raw_size, raw_offset = struct.unpack_from("<IIII", data, current + 8)
        flags, = struct.unpack_from("<I", data, current + 36)
        sections.append((name, rva, raw_size, raw_offset, flags))
    return sections


def pe_bytes_at(data, sections, address, size):
    for _, rva, raw_size, raw_offset, flags in sections:
        if flags & 0x20000000 and rva <= address and address + size <= rva + raw_size:
            start = raw_offset + address - rva
            return data[start:start + size]
    raise AssertionError(f"Executable PE RVA is unmapped: {address:#x}")


def check_trampoline(read, site_address):
    patched = read(site_address, len(SITE))
    assert patched[0] == 0xE9 and patched[5] == 0x90, patched.hex()
    target = site_address + 5 + struct.unpack_from("<i", patched, 1)[0]
    body = read(target, 14)
    assert body[:5] == bytes.fromhex("66 0f 38 00 1d"), body.hex()
    assert body[9] == 0xE9, body.hex()
    continuation = target + 14 + struct.unpack_from("<i", body, 10)[0]
    assert continuation == site_address + len(SITE), (target, continuation)


def check_rip_trampoline(read, site_address):
    patched = read(site_address, len(RIP_SITE))
    assert patched[0] == 0xE9 and patched[5:] == b"\x90" * (len(RIP_SITE) - 5), patched.hex()
    target = site_address + 5 + struct.unpack_from("<i", patched, 1)[0]
    body = read(target, 21)
    assert body[13:17] == bytes.fromhex("f3 0f 6f 0d"), body.hex()
    operand = target + 21 + struct.unpack_from("<i", body, 17)[0]
    assert operand == site_address + len(RIP_SITE) + RIP_DISPLACEMENT, (site_address, operand)


def check_extrq_trampoline(read, site_address):
    patched = read(site_address, len(EXTRQ_SITE))
    assert patched[0] == 0xE9 and patched[5] == 0x90, patched.hex()
    target = site_address + 5 + struct.unpack_from("<i", patched, 1)[0]
    body = read(target, 24)
    assert body[:19] == bytes.fromhex("66 0f 73 d0 03 66 0f 73 f0 39 66 0f 73 d0 39 f3 0f 7e c0"), body.hex()
    assert body[19] == 0xE9, body.hex()
    continuation = target + 24 + struct.unpack_from("<i", body, 20)[0]
    assert continuation == site_address + len(EXTRQ_SITE), (target, continuation)


def check_island(read, site_address):
    jump = site_address + len(ISLAND_ENTRY)
    patched = read(jump, len(SHORT_EXTRQ))
    assert patched[0] == 0xEB and patched[2:] == b"\xcc\xcc", patched.hex()
    island = jump + 2 + struct.unpack_from("<b", patched, 1)[0]
    patched = read(island, 5)
    assert patched[0] == 0xE9, patched.hex()
    target = island + 5 + struct.unpack_from("<i", patched, 1)[0]
    body = read(target, 160)
    continuations = [target + at + 5 + struct.unpack_from("<i", body, at + 1)[0]
                     for at in range(len(body) - 4) if body[at] == 0xE9]
    assert jump + len(SHORT_EXTRQ) in continuations, body.hex()


def short_tls_fixture(amd_only, skipped, guest):
    code = SHORT_TLS_LOAD + amd_only
    if skipped:
        code = bytes((0x85, 0xFF, 0x74, len(code))) + code
    code += bytes.fromhex("48 83 c0 01") * 4 + b"\xc3"
    if guest:
        image = guest_fixture(PLAIN_SITE)
        struct.pack_into("<H", image, 56, 4)
        header, offset = 232, 0x400
        tls = (0x900, 0x2300)
    else:
        image = main_fixture()
        header, offset = 176, 0x4000
        tls = (0x4700, 0x4700)
    image[offset:offset + 0x100] = code.ljust(0x100, b"\x90")
    struct.pack_into("<IIQQQQQQ", image, header, 7, 4, tls[0], tls[1], tls[1], 0x10, 0x10, 0x10)
    return image


def jump_targets(read, address, size):
    body = read(address, size)
    return [address + at + 5 + struct.unpack_from("<i", body, at + 1)[0]
            for at in range(size - 4) if body[at] == 0xE9]


def check_short_tls(data, amd_only, skipped):
    sections = pe_sections(data)
    read = lambda address, size: pe_bytes_at(data, sections, address, size)
    bounds = {name: (rva, rva + size) for name, rva, size, _, _ in sections}
    inside = lambda name, address: bounds[name][0] <= address < bounds[name][1]
    code = next(rva for name, rva, _, _, flags in sections if name.startswith(b".elf") and flags & 0x20000000)
    access = code + (4 if skipped else 0)
    instruction = access + len(SHORT_TLS_LOAD)
    patched = read(access, 5)
    assert patched[0] == 0xE9, patched.hex()
    tls_stub = access + 5 + struct.unpack_from("<i", patched, 1)[0]
    assert inside(b".gtcode", tls_stub), hex(tls_stub)
    targets = jump_targets(read, tls_stub, bounds[b".gtcode"][1] - tls_stub)
    stubs = [target for target in targets if inside(b".amdstub", target)]
    for target in targets:
        if code < target < code + 0x40 and read(target, 1) == b"\xe9":
            stubs += [stub for stub in jump_targets(read, target, 5) if inside(b".amdstub", stub)]
    assert len(stubs) == 1, ([hex(target) for target in targets], read(code, 0x20).hex())
    returns = jump_targets(read, stubs[0], min(160, bounds[b".amdstub"][1] - stubs[0]))
    assert any(instruction + len(amd_only) <= target <= code + 0x20 for target in returns), [hex(target) for target in returns]


def check_short_tls_before_trampolines(relinker, work):
    for guest in (False, True):
        for name, amd_only in (("clzero", CLZERO), ("extrq register", SHORT_EXTRQ), ("extrq", EXTRQ_SITE), ("insertq", SITE)):
            for skipped in (False, True):
                case = work / "short-tls" / f"{guest}-{name}-{skipped}"
                case.mkdir(parents=True)
                source = case / "input.elf"
                output = case / "output.exe"
                arguments = [str(relinker), "--to-intel", "--windows"]
                if guest:
                    (case / "sce_module").mkdir()
                    (case / "sce_module" / "sample.prx").write_bytes(short_tls_fixture(amd_only, skipped, True))
                    source.write_bytes(main_fixture())
                else:
                    arguments.append("--skip-sce-module")
                    source.write_bytes(short_tls_fixture(amd_only, skipped, False))
                result = subprocess.run(arguments + [str(source), str(output)], capture_output=True, text=True, timeout=30)
                assert result.returncode == 0, f"a short TLS access before {name} was not converted: guest module {guest}, skipped {skipped}: {result.stderr}"
                module = case / "app0" / "sce_module" / "sample.prx.guest.prx" if guest else output
                check_short_tls(module.read_bytes(), amd_only, skipped)


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-guest-intel-") as directory:
        work = Path(directory)
        for windows in (False, True):
            for kind, site in CASES:
                has_stub = kind != "plain"
                spacing = 0x20 if kind == "island" else 0x10
                case = work / ("windows" if windows else "linux") / kind
                module_dir = case / "sce_module"
                module_dir.mkdir(parents=True)
                source = case / "input.elf"
                output = case / ("output.exe" if windows else "output.elf")
                source.write_bytes(main_fixture())
                (module_dir / "sample.prx").write_bytes(guest_fixture(site, symbolic=kind == "symbolic", spacing=spacing))
                arguments = [str(relinker), "--to-intel"]
                if windows:
                    arguments.append("--windows")
                result = subprocess.run(arguments + [str(source), str(output)],
                                        capture_output=True, text=True, timeout=30)
                assert result.returncode == 0, (windows, has_stub, result.stdout, result.stderr)
                module = case / "app0" / "sce_module" / "sample.prx.guest.prx"
                data = module.read_bytes()
                if windows:
                    assert data[:2] == b"MZ", (windows, has_stub)
                    sections = pe_sections(data)
                    code = next(section for section in sections if section[0] == b".elf0")
                    site_addresses = (code[1] + 2, code[1] + 2 + spacing)
                    read = lambda address, size: pe_bytes_at(data, sections, address, size)
                    assert any(section[0] == b".amdstub" for section in sections) == has_stub
                else:
                    assert data[:4] == b"\x7fELF", (windows, has_stub)
                    loads = elf_loads(data)
                    site_addresses = (SITE_ADDRESSES[0], SITE_ADDRESSES[0] + spacing)
                    read = lambda address, size: elf_bytes_at(data, loads, address, size)
                if kind == "rip":
                    for site_address in site_addresses:
                        check_rip_trampoline(read, site_address)
                elif kind == "extrq":
                    for site_address in site_addresses:
                        check_extrq_trampoline(read, site_address)
                elif kind == "island":
                    for site_address in site_addresses:
                        check_island(read, site_address)
                elif has_stub:
                    for site_address in site_addresses:
                        check_trampoline(read, site_address)
                else:
                    for site_address in site_addresses:
                        assert read(site_address, len(SITE)) == PLAIN_SITE
        check_short_tls_before_trampolines(relinker, work)
    print("Guest Intel trampoline integration tests passed")


if __name__ == "__main__":
    main()
