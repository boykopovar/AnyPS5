from pathlib import Path
import struct
import subprocess
import sys
import tempfile


DT_NEEDED = 1
DT_PLTRELSZ = 2
DT_PLTGOT = 3
DT_HASH = 4
DT_STRTAB = 5
DT_SYMTAB = 6
DT_RELA = 7
DT_RELASZ = 8
DT_RELAENT = 9
DT_STRSZ = 10
DT_SYMENT = 11
DT_PLTREL = 20
DT_JMPREL = 23
DT_OS_PLTGOT = 0x61000027
DT_OS_JMPREL = 0x61000029
DT_OS_PLTREL = 0x6100002B
DT_OS_PLTRELSZ = 0x6100002D
DT_OS_SYMTAB = 0x61000039
DT_OS_SYMTABSZ = 0x6100003F
DT_GNU_HASH = 0x6FFFFEF5


TARGET_OPTIONS = {
    "windows": ["--windows"],
    "macos": ["--macos"],
    "lazy": ["--lazy-binding"],
    "fixed": ["--linux-fixed-base", "0x10000000"],
}


def fixture(jmprel=0x700, pltrelsz=24, os_tags=True, target=0x300, symtab=0x620,
            symbol_bytes=48, symbol_index=1, relocation_type=None, data_relocations=False, linux=False,
            addend=0, sce_size=0x1000):
    image = bytearray(0x1000)
    if relocation_type is None:
        relocation_type = 6 if data_relocations else 7
    image[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHIQQQIHHHHHH", image, 16,
                     3, 62, 1, 0x200, 64, 0, 0, 64, 56, 8 if linux else 3, 64, 0, 0)
    image[0x200:0x206] = b"\xff\x25\xfa\x00\x00\x00"
    tags = [
        (DT_NEEDED, 1),
        (DT_STRTAB, 0x600),
        (DT_STRSZ, 16),
        (DT_OS_SYMTAB if os_tags else DT_SYMTAB, symtab),
        (DT_SYMENT, 24),
        (DT_OS_SYMTABSZ, symbol_bytes),
        (DT_RELA, 0x700 if data_relocations else 0x7A0),
        (DT_RELASZ, 24 if data_relocations else 0),
        (DT_RELAENT, 24),
        (DT_OS_PLTGOT if os_tags else DT_PLTGOT, 0x300),
        (DT_OS_PLTREL if os_tags else DT_PLTREL, DT_RELA),
        (DT_OS_JMPREL if os_tags else DT_JMPREL, jmprel),
        (DT_OS_PLTRELSZ if os_tags else DT_PLTRELSZ, 0 if data_relocations else pltrelsz),
        (0, 0),
    ]
    if symbol_bytes is None:
        tags = [tag for tag in tags if tag[0] != DT_OS_SYMTABSZ]
    struct.pack_into("<IIQQQQQQ", image, 64,
                     1, 7, 0, 0, 0, len(image), len(image), 0x1000)
    struct.pack_into("<IIQQQQQQ", image, 120,
                     2, 6, 0x400, 0x400, 0x400, len(tags) * 16, len(tags) * 16, 8)
    struct.pack_into("<IIQQQQQQ", image, 176,
                     0x61000000, 0, 0, 0, 0, sce_size, sce_size, 1)
    if linux:
        for index in range(3, 8):
            struct.pack_into("<I", image, 64 + index * 56, 0x6fffff01)
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, 0x400 + index * 16, *tag)
    struct.pack_into("<QQq", image, 0x700, target, (symbol_index << 32) | relocation_type, addend)
    symbol = symtab + symbol_index * 24
    if symbol <= len(image) - 4:
        struct.pack_into("<I", image, symbol, 8)
    if relocation_type == 8 and symbol <= len(image) - 24:
        image[symbol + 4] = 3
    image[0x600:0x610] = b"\x00lib.so\x00symbol\x00\x00"[:16]
    return image


def with_hash(image, tag, table, address=0x7C0):
    image = bytearray(image)
    tags = []
    for position in range(0x400, 0x500, 16):
        entry = struct.unpack_from("<qQ", image, position)
        if entry[0] == 0:
            break
        tags.append(entry)
    tags += [(tag, address), (0, 0)]
    for index, entry in enumerate(tags):
        struct.pack_into("<qQ", image, 0x400 + index * 16, *entry)
    struct.pack_into("<QQ", image, 120 + 32, len(tags) * 16, len(tags) * 16)
    image[address:address + len(table)] = table
    return image


def with_sysv_hash(image, chains):
    return with_hash(image, DT_HASH, struct.pack("<III", 1, chains, 1) + bytes(4 * chains))


def with_gnu_hash(image, symbols):
    chains = [0] * (symbols - 1)
    chains[-1] = 1
    return with_hash(image, DT_GNU_HASH, struct.pack("<IIIIQI", 1, 1, 1, 0, 0, 1) + struct.pack(f"<{len(chains)}I", *chains))


def with_load_file_size(image, file_size, memory_size=None):
    image = bytearray(image)
    if memory_size is None:
        memory_size = len(image)
    struct.pack_into("<QQ", image, 64 + 32, file_size, memory_size)
    return image


def with_second_load(image, first_file_size, second_vaddr, second_offset, second_file_size,
                     first_memory_size=None, second_memory_size=None):
    image = with_load_file_size(image, first_file_size, first_memory_size)
    if second_memory_size is None:
        second_memory_size = second_file_size
    phnum = struct.unpack_from("<H", image, 56)[0]
    if phnum < 4:
        struct.pack_into("<H", image, 56, 4)
    struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56,
                     1, 7, second_offset, second_vaddr, second_vaddr,
                     second_file_size, second_memory_size, 0x1000)
    return image


def with_empty_gnu_hash_and_dynsym(symbol_index, linux):
    image = fixture(os_tags=False, symbol_bytes=None, symbol_index=symbol_index,
                    relocation_type=1, data_relocations=True, linux=linux)
    image = with_hash(image, DT_GNU_HASH, struct.pack("<IIIIQI", 1, 2, 1, 0, 0, 0))
    struct.pack_into("<IBBHQQ", image, 0x620 + 1 * 24, 8, 0x12, 0, 0, 0, 0)
    struct.pack_into("<IBBHQQ", image, 0x620 + 2 * 24, 8, 0x02, 0, 1, 0x200, 6)
    if symbol_index >= 3:
        struct.pack_into("<IBBHQQ", image, 0x620 + symbol_index * 24, 8, 0x02, 0, 1, 0x200, 6)
    shoff = 0xE00
    struct.pack_into("<Q", image, 40, shoff)
    struct.pack_into("<HHH", image, 58, 64, 3, 0)
    struct.pack_into("<IIQQQQIIQQ", image, shoff + 64, 0, 3, 0, 0x600, 0x600, 16, 0, 0, 1, 0)
    struct.pack_into("<IIQQQQIIQQ", image, shoff + 128, 0, 11, 2, 0x620, 0x620, 72, 1, 1, 8, 24)
    return image


def run(relinker, work, name, image, expected_error=None, target="windows", filter_level=None):
    source = work / (name + ".elf")
    output = work / (name + ".out")
    source.write_bytes(image)
    options = list(TARGET_OPTIONS.get(target, []))
    if filter_level is not None:
        options.append(f"unused-filter={filter_level}")
    result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)],
                            capture_output=True, text=True, timeout=20)
    if expected_error is None:
        assert result.returncode == 0 and output.exists(), (name, result.stdout, result.stderr)
    else:
        assert result.returncode == 2 and expected_error in result.stderr and not output.exists(), (
            name, result.returncode, result.stdout, result.stderr)


def main():
    relinker = Path(sys.argv[1]).resolve()
    error = "Jump relocation table is out of bounds"
    with tempfile.TemporaryDirectory(prefix="anyps5-jmprel-table-") as directory:
        work = Path(directory)
        run(relinker, work, "os-valid", fixture())
        run(relinker, work, "sysv-valid", fixture(os_tags=False))
        run(relinker, work, "os-table-inside-sce-dynlibdata", fixture(sce_size=0x718))
        run(relinker, work, "os-table-outside-sce-dynlibdata", fixture(sce_size=0x700),
            "Jump relocation table is outside PT_SCE_DYNLIBDATA")
        run(relinker, work, "empty-table", fixture(pltrelsz=0))
        run(relinker, work, "symbol-entry-outside-sce-segment",
            fixture(symtab=0xFE0, symbol_bytes=None), "Symbol table entry out of bounds")
        run(relinker, work, "symbol-entry-past-sce-segment",
            fixture(symtab=0x780, symbol_bytes=None, sce_size=0x798), "Symbol table entry out of bounds")
        run(relinker, work, "symbol-entry-past-sce-segment-last-byte",
            fixture(symtab=0x780, symbol_bytes=None, sce_size=0x7AF), "Symbol table entry out of bounds")
        for hash_name, hashed in (("sysv", with_sysv_hash), ("gnu", with_gnu_hash)):
            for output_target in ("linux", "windows"):
                for data in (False, True):
                    options = {"os_tags": False, "symbol_bytes": None, "linux": output_target == "linux", "data_relocations": data}
                    prefix = f"{hash_name}-hash-{output_target}-{'data' if data else 'plt'}"
                    run(relinker, work, prefix + "-valid", hashed(fixture(**options), 2), target=output_target)
                    run(relinker, work, prefix + "-past-chain", hashed(fixture(symbol_index=2, **options), 2),
                        "Symbol table entry out of bounds", target=output_target)
        for output_target in ("linux", "windows"):
            base_options = {"os_tags": False, "symbol_bytes": None, "linux": output_target == "linux", "data_relocations": True}
            sysv_header_past_load = with_load_file_size(
                with_hash(fixture(**base_options), DT_HASH, struct.pack("<IIIII", 1, 2, 1, 0, 0), address=0x9FC), 0xA00)
            run(relinker, work, f"sysv-header-past-load-{output_target}", sysv_header_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            sysv_table_past_load = with_load_file_size(
                with_hash(fixture(**base_options), DT_HASH, struct.pack("<IIIII", 1, 2, 1, 0, 0), address=0x9F0), 0xA00)
            run(relinker, work, f"sysv-table-past-load-{output_target}", sysv_table_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            sysv_oob_bucket = with_hash(fixture(**base_options), DT_HASH, struct.pack("<IIIII", 1, 2, 2, 0, 0))
            run(relinker, work, f"sysv-oob-bucket-{output_target}", sysv_oob_bucket,
                "Dynamic symbol table: invalid SysV hash bucket index", target=output_target)
            sysv_oob_chain = with_hash(fixture(**base_options), DT_HASH, struct.pack("<IIIII", 1, 2, 1, 0, 2))
            run(relinker, work, f"sysv-oob-chain-{output_target}", sysv_oob_chain,
                "Dynamic symbol table: invalid SysV hash chain index", target=output_target)
            sysv_symtab_past_load = with_load_file_size(
                with_sysv_hash(fixture(symtab=0x9C0, **base_options), 16), 0xA00)
            run(relinker, work, f"sysv-symtab-past-load-{output_target}", sysv_symtab_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_header_past_load = with_load_file_size(
                with_hash(fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQII", 1, 1, 1, 0, 0, 1, 1), address=0x9F8), 0xA00)
            run(relinker, work, f"gnu-header-past-load-{output_target}", gnu_header_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_buckets_past_load = with_load_file_size(
                with_hash(fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQII", 1, 1, 1, 0, 0, 1, 1), address=0x9E8), 0xA00)
            run(relinker, work, f"gnu-buckets-past-load-{output_target}", gnu_buckets_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_chain_past_load = with_load_file_size(
                with_hash(fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQIII", 1, 1, 1, 0, 0, 1, 0, 1), address=0x9E0), 0xA00)
            run(relinker, work, f"gnu-chain-past-load-{output_target}", gnu_chain_past_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_chain_over_capacity = with_hash(
                fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQII", 1, 200, 1, 0, 0, 200, 1))
            run(relinker, work, f"gnu-chain-over-capacity-{output_target}", gnu_chain_over_capacity,
                "Dynamic symbol table: invalid GNU hash chain", target=output_target)
            gnu_empty_first_oob = with_hash(
                fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQI", 1, 0xFFFFFFFF, 1, 0, 0, 0))
            run(relinker, work, f"gnu-empty-first-oob-{output_target}", gnu_empty_first_oob,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_empty_first_oob_bad_shoff = bytearray(gnu_empty_first_oob)
            struct.pack_into("<Q", gnu_empty_first_oob_bad_shoff, 40, 0xFFFFFFFF)
            struct.pack_into("<HHH", gnu_empty_first_oob_bad_shoff, 58, 64, 3, 0)
            run(relinker, work, f"gnu-empty-first-oob-bad-shoff-{output_target}", gnu_empty_first_oob_bad_shoff,
                "Dynamic symbol table: unmapped address", target=output_target)
            if output_target == "linux":
                gnu_empty_within_first_bad_shoff = with_hash(
                    fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQI", 1, 2, 1, 0, 0, 0))
                struct.pack_into("<Q", gnu_empty_within_first_bad_shoff, 40, 0xFFFFFFFF)
                struct.pack_into("<HHH", gnu_empty_within_first_bad_shoff, 58, 64, 3, 0)
                run(relinker, work, f"gnu-empty-within-first-bad-shoff-{output_target}", gnu_empty_within_first_bad_shoff,
                    target=output_target)
                gnu_empty_dynsym_unrelated_bad_section = bytearray(
                    with_empty_gnu_hash_and_dynsym(2, True))
                struct.pack_into("<HHH", gnu_empty_dynsym_unrelated_bad_section, 58, 64, 3, 99)
                struct.pack_into("<IIQQQQIIQQ", gnu_empty_dynsym_unrelated_bad_section, 0xE00 + 64,
                                 0, 1, 0, 0, 0xFFFFFFFF, 0x100, 0, 0, 3, 0)
                run(relinker, work, f"gnu-empty-dynsym-unrelated-bad-section-{output_target}",
                    gnu_empty_dynsym_unrelated_bad_section, target=output_target)
            gnu_empty_dynsym_extended_shnum = bytearray(
                with_empty_gnu_hash_and_dynsym(2, output_target == "linux"))
            struct.pack_into("<H", gnu_empty_dynsym_extended_shnum, 60, 0)
            struct.pack_into("<Q", gnu_empty_dynsym_extended_shnum, 0xE00 + 32, 3)
            run(relinker, work, f"gnu-empty-dynsym-extended-shnum-{output_target}",
                gnu_empty_dynsym_extended_shnum, target=output_target)
            gnu_empty_dynsym_past_load = with_load_file_size(
                with_empty_gnu_hash_and_dynsym(2, output_target == "linux"), 0xA00)
            struct.pack_into("<Q", gnu_empty_dynsym_past_load, 0xE00 + 128 + 32, 0x600)
            run(relinker, work, f"gnu-empty-dynsym-past-load-{output_target}",
                gnu_empty_dynsym_past_load, "Dynamic symbol table: unmapped address", target=output_target)
            gnu_empty_dynsym_bad_entsize = bytearray(
                with_empty_gnu_hash_and_dynsym(2, output_target == "linux"))
            struct.pack_into("<Q", gnu_empty_dynsym_bad_entsize, 0xE00 + 128 + 56, 16)
            run(relinker, work, f"gnu-empty-dynsym-bad-entsize-{output_target}",
                gnu_empty_dynsym_bad_entsize, "Invalid symbol table entry size", target=output_target)
            sysv_table_split_load = with_second_load(
                with_hash(fixture(**base_options), DT_HASH, struct.pack("<IIIII", 1, 2, 1, 0, 0), address=0x9F0),
                0x9F8, 0x9F0, 0x9F0, 0x20)
            run(relinker, work, f"sysv-table-split-load-{output_target}", sysv_table_split_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            sysv_symtab_split_load = with_second_load(
                with_sysv_hash(fixture(symtab=0x9C0, **base_options), 16),
                0xA00, 0x9C0, 0x9C0, 0x200)
            run(relinker, work, f"sysv-symtab-split-load-{output_target}", sysv_symtab_split_load,
                "Dynamic symbol table: unmapped address", target=output_target)
            gnu_chain_split_load = with_second_load(
                with_hash(fixture(**base_options), DT_GNU_HASH, struct.pack("<IIIIQIII", 1, 1, 1, 0, 0, 1, 0, 1), address=0x9E0),
                0xA00, 0xA00, 0xA00, 0x10, first_memory_size=0xA00)
            run(relinker, work, f"gnu-chain-split-load-{output_target}", gnu_chain_split_load,
                "Dynamic symbol table: unmapped address", target=output_target)
        for output_target in ("linux", "windows", "macos"):
            run(relinker, work, f"gnu-empty-buckets-dynsym-valid-{output_target}",
                with_empty_gnu_hash_and_dynsym(2, output_target == "linux"), target=output_target)
            run(relinker, work, f"gnu-empty-buckets-dynsym-past-end-{output_target}",
                with_empty_gnu_hash_and_dynsym(3, output_target == "linux"),
                "Symbol table entry out of bounds", target=output_target)
        run(relinker, work, "symbol-entry-at-sce-segment-end",
            fixture(symtab=0x780, symbol_bytes=0x30, sce_size=0x7B0))
        run(relinker, work, "offset-max-empty-table",
            fixture(jmprel=0xFFFFFFFFFFFFFFFF, pltrelsz=0), error)
        run(relinker, work, "offset-wrap-empty-table",
            fixture(jmprel=0xFFFFFFFFFFFFFFF0, pltrelsz=0), error)
        run(relinker, work, "offset-past-eof-empty-table",
            fixture(jmprel=0x1001, pltrelsz=0), error)
        run(relinker, work, "offset-max", fixture(jmprel=0xFFFFFFFFFFFFFFFF), error)
        run(relinker, work, "offset-wrap", fixture(jmprel=0xFFFFFFFFFFFFFFF0), error)
        run(relinker, work, "size-past-eof", fixture(jmprel=0xFF0), error)
        run(relinker, work, "size-max", fixture(pltrelsz=0xFFFFFFFFFFFFFFF0), error)
        for target in (0xFFFFFFFFFFFFFFF8, 0xFFFFFFFFFFFFFFFC, 0xFFFFFFFFFFFFFFFF):
            run(relinker, work, f"target-wrap-{target:x}", fixture(target=target),
                "Relocation target range exceeds the address space")
        for output_target in ("linux", "fixed", "lazy", "windows", "macos"):
            prefix = f"{output_target}-relative-addend"
            for addend in (0, 0x200, 0x1000):
                run(relinker, work, f"{prefix}-{addend:x}",
                    fixture(linux=True, data_relocations=True, relocation_type=8, addend=addend), target=output_target)
            for addend in (0x1008, 0x5000, -8):
                run(relinker, work, f"{prefix}-outside-{addend & 0xFFFFFFFFFFFFFFFF:x}",
                    fixture(linux=True, data_relocations=True, relocation_type=8, addend=addend),
                    "Relative relocation addend is outside the ELF image", target=output_target)
        for output_target in ("linux", "windows"):
            for data in (False, True):
                options = {"linux": output_target == "linux", "data_relocations": data}
                prefix = f"{output_target}-{'data' if data else 'plt'}-symbol"
                run(relinker, work, prefix + "-valid", fixture(**options), target=output_target)
                run(relinker, work, prefix + "-past-declared-table", fixture(symbol_bytes=24, **options),
                    "Symbol table entry out of bounds", target=output_target)
                run(relinker, work, prefix + "-truncated", fixture(symtab=0xFE3, symbol_bytes=None, **options),
                    "Symbol table entry out of bounds", target=output_target)
                if data:
                    run(relinker, work, prefix + "-relative-valid", fixture(relocation_type=8, **options),
                        target=output_target)
                    run(relinker, work, prefix + "-relative-past-declared-table",
                        fixture(symbol_bytes=24, relocation_type=8, **options),
                        "Symbol table entry out of bounds", target=output_target)
                    run(relinker, work, prefix + "-none", fixture(symbol_bytes=0, symbol_index=0xFFFFFFFF,
                                                                 relocation_type=0, **options), target=output_target)
                else:
                    run(relinker, work, prefix + "-unsupported-plt-type", fixture(relocation_type=6, **options),
                        "Unsupported PLT relocation type", target=output_target)
                    run(relinker, work, prefix + "-relative-in-plt", fixture(relocation_type=8, **options),
                        "Unsupported PLT relocation type", target=output_target)
                    run(relinker, work, prefix + "-none-in-plt", fixture(relocation_type=0, symbol_index=0, **options),
                        "Unsupported PLT relocation type", target=output_target)
                    for level in (1, 2):
                        run(relinker, work, f"{prefix}-none-in-plt-filter-{level}",
                            fixture(relocation_type=0, symbol_index=0, **options),
                            "Unsupported PLT relocation type", target=output_target, filter_level=level)
        for output_target in ("linux", "fixed", "lazy", "windows", "macos"):
            for data in (False, True):
                prefix = f"{output_target}-{'glob-dat' if data else 'jump-slot'}-addend"
                run(relinker, work, prefix + "-zero", fixture(linux=True, data_relocations=data), target=output_target)
                for addend in (0x10, -8):
                    if data:
                        run(relinker, work, f"{prefix}-{addend:x}", fixture(linux=True, data_relocations=data, addend=addend),
                            target=output_target)
                    else:
                        run(relinker, work, f"{prefix}-{addend:x}", fixture(linux=True, data_relocations=data, addend=addend),
                            "JUMP_SLOT relocation has a nonzero addend", target=output_target)
    print("Jump relocation table bounds tests passed")


if __name__ == "__main__":
    main()
