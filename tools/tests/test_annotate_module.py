import contextlib
import os
import io
import re
import shutil
import struct
import sys
import tempfile
import subprocess
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import annotate_module
import nid_names

IMPORT_NAME = "sceKernelGetProcessTime"
EXPORT_NAME = "sceKernelUsleep"
SECOND_IMPORT_NAME = "sceKernelGetTscFrequency"
TLS_NAME = "sceKernelGetCurrentCpu"
GNU_HASH = 0x6FFFFEF5
CODE_ADDRESS = 0x1000
DATA_ADDRESS = 0x2000
SLOT = 0x2800
CALL_ADDRESS = 0x1006
EXPORT_ADDRESS = 0x100B


def nid(name):
    return nid_names.compute_nid(name)


def symbol_name(name):
    return nid(name) + "#A#A"


def code_bytes(prefix=b""):
    stub = prefix + b"\xff\x25" + struct.pack("<i", SLOT - (CODE_ADDRESS + len(prefix) + 6))
    call_address = CODE_ADDRESS + len(stub)
    call = b"\xe8" + struct.pack("<i", CODE_ADDRESS - (call_address + 5))
    return stub + call + b"\xc3"


DEFAULT_SYMBOLS = [(IMPORT_NAME, 0, 0x12, 0), (EXPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
DEFAULT_TAGS = (4, 5, 6, 10, 11, 23, 2, 20)


def hash_bytes(kind, count, bloom_count=1):
    if kind == "sysv":
        return struct.pack("<II", 1, count) + bytes(4 + 4 * count)
    chains = [0] * (count - 1)
    if chains:
        chains[-1] = 1
        bucket = struct.pack("<I", 1)
    else:
        bucket = struct.pack("<I", 0)
    return struct.pack("<IIII", 1, 1, bloom_count, 0) + bytes(8 * bloom_count) + bucket + struct.pack("<%dI" % len(chains), *chains)


def data_bytes(tags, values, symbols, relocations, glob_dats, kind, bloom_count=1):
    strings = b"\0"
    entries = struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0)
    for name, shndx, info, value in symbols:
        entries += struct.pack("<IBBHQQ", len(strings), info, 0, shndx, value, 1)
        strings += symbol_name(name).encode() + b"\0"
    hash_blob = hash_bytes(kind, len(symbols) + 1, bloom_count)
    hash_offset = 0x400 if bloom_count > 4 else 0
    resolved = {4: DATA_ADDRESS, GNU_HASH: DATA_ADDRESS + hash_offset, 5: DATA_ADDRESS + 0x100, 6: DATA_ADDRESS + 0x40, 10: len(strings), 11: 24,
                7: DATA_ADDRESS + 0x200, 8: 24 * len(glob_dats), 23: DATA_ADDRESS + 0x280, 2: 24 * len(relocations), 20: 7,
                9: 24, 17: DATA_ADDRESS + 0x200}
    resolved.update(values)
    dynamic = b"".join(struct.pack("<qQ", tag, resolved[tag]) for tag in tags) + struct.pack("<qQ", 0, 0)
    image = bytearray(max(0x810, hash_offset + len(hash_blob)))
    pack = lambda rows, kind_code: b"".join(struct.pack("<QQq", slot, (index << 32) | kind_code, 0) for slot, index in rows)
    for offset, blob in ((hash_offset, hash_blob), (0x40, entries), (0x100, strings), (0x200, pack(glob_dats, 6)),
                         (0x280, pack(relocations, 7)), (0x300, dynamic)):
        image[offset:offset + len(blob)] = blob
    return bytes(image), len(dynamic)


def build_module(tags=DEFAULT_TAGS, values=None, symbols=DEFAULT_SYMBOLS, relocations=((SLOT, 1),), glob_dats=(), code=None,
                 code_flags=5, extra_code=None, kind="sysv", machine=0x3E, bloom_count=1):
    code = code_bytes() if code is None else code
    data, dynamic_size = data_bytes(tags, values or {}, symbols, relocations, glob_dats, kind, bloom_count)
    headers = [(1, code_flags, 0x1000, CODE_ADDRESS, len(code)), (1, 6, 0x2000, DATA_ADDRESS, len(data)),
               (2, 6, 0x2300, DATA_ADDRESS + 0x300, dynamic_size)]
    if extra_code is not None:
        headers.append((1, 7, 0x3000, 0x3000, len(extra_code)))
    image = bytearray(max(0x3000, 0x2000 + len(data)) + len(extra_code or b""))
    image[:64] = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01" + bytes(9), 3, machine, 1, 0, 64, 0, 0, 64, 56, len(headers), 0, 0, 0)
    for index, (kind_code, flags, offset, vaddr, size) in enumerate(headers):
        image[64 + index * 56:120 + index * 56] = struct.pack("<IIQQQQQQ", kind_code, flags, offset, vaddr, vaddr, size, size, 0x1000)
    image[0x1000:0x1000 + len(code)] = code
    image[0x2000:0x2000 + len(data)] = data
    if extra_code is not None:
        image[0x3000:] = extra_code
    return bytes(image)


def instruction(listing, mnemonic):
    pattern = re.compile(r"^\s*[0-9a-f]+:\s+(?:\w+\s+)*%sq?\b" % mnemonic)
    return next(line for line in listing if pattern.search(line))


def with_relocation(module, table_offset, index, slot, symbol_index, kind):
    image = bytearray(module)
    struct.pack_into("<QQq", image, table_offset + index * 24, slot, (symbol_index << 32) | kind, 0)
    return bytes(image)


def append_dynamic_tags(image, entries):
    image = bytearray(image)
    header = 64 + 2 * 56
    offset = struct.unpack_from("<Q", image, header + 8)[0]
    size = struct.unpack_from("<Q", image, header + 32)[0]
    data = b"".join(struct.pack("<qQ", *entry) for entry in entries) + struct.pack("<qQ", 0, 0)
    image[offset + size - 16:offset + size - 16 + len(data)] = data
    struct.pack_into("<QQ", image, header + 32, size + len(entries) * 16, size + len(entries) * 16)
    return bytes(image)


def unwind_image(addresses, encoding=b"\x01\x1b\x03\x3b", **options):
    image = bytearray(build_module(**options))
    base = DATA_ADDRESS + 0x500
    size = 12 + 8 * len(addresses)
    struct.pack_into("<H", image, 56, 4)
    struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 0x6474e550, 4, 0x2500, base, base, size, size, 4)
    struct.pack_into("<4siI", image, 0x2500, encoding, 0xfc, len(addresses))
    for index, address in enumerate(addresses):
        struct.pack_into("<ii", image, 0x250c + 8 * index, address - base, 0x110 + index * 16)
    return image


class ImportRelocationTests(unittest.TestCase):
    def test_conflicting_load_mappings_cannot_supply_symbol_tables(self):
        for address in (DATA_ADDRESS + 4, DATA_ADDRESS + 0x58, DATA_ADDRESS + 0x110, DATA_ADDRESS + 0x288):
            for reverse in (False, True):
                with self.subTest(address=address, reverse=reverse):
                    image = bytearray(build_module())
                    struct.pack_into("<H", image, 0x38, 4)
                    struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 1, 6, 0x2900, address, 0, 8, 8, 1)
                    if reverse:
                        first, last = 64 + 56, 64 + 3 * 56
                        image[first:first + 56], image[last:last + 56] = image[last:last + 56], image[first:first + 56]
                    with self.assertRaisesRegex(annotate_module.ModuleError, "ambiguous PT_LOAD"):
                        annotate_module.Module(image).imports()

    def test_same_file_load_overlaps_preserve_symbol_tables(self):
        original = annotate_module.Module(build_module())
        for address, offset, size in ((DATA_ADDRESS, 0x2000, 0x810), (DATA_ADDRESS + 0x110, 0x2110, 8),
                                      (DATA_ADDRESS + 0x110, 0x2900, 0), (DATA_ADDRESS + 0x700, 0x2900, 8)):
            with self.subTest(address=address, offset=offset, size=size):
                image = bytearray(build_module())
                struct.pack_into("<H", image, 0x38, 4)
                struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 1, 6, offset, address, 0, size, size, 1)
                module = annotate_module.Module(image)
                self.assertEqual(module.imports(), original.imports())
                self.assertEqual(module.exports(), original.exports())

    def test_ambiguous_loads_do_not_emit_offline_symbol_maps(self):
        image = bytearray(build_module())
        struct.pack_into("<H", image, 0x38, 4)
        struct.pack_into("<IIQQQQQQ", image, 64 + 3 * 56, 1, 6, 0x2900, DATA_ADDRESS + 0x110, 0, 8, 8, 1)
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "module.prx"
            path.write_bytes(image)
            for mode in ("--symbols-json", "--symbols-ghidra"):
                with self.subTest(mode=mode):
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output), self.assertRaisesRegex(SystemExit, "ambiguous PT_LOAD"):
                        annotate_module.main([str(path), "--no-names", mode])
                    self.assertEqual(output.getvalue(), "")

    def test_conflicting_dynamic_metadata_cannot_produce_symbol_maps(self):
        cases = [(10, [(10, 1)]), (5, [(5, DATA_ADDRESS + 0x150)]), (11, [(11, 16)]),
                 (2, [(2, 0)]), (9, [(9, 24), (9, 16)])]
        for tag, entries in cases:
            with self.subTest(tag=tag), self.assertRaisesRegex(annotate_module.ModuleError, "conflicting duplicate"):
                annotate_module.Module(append_dynamic_tags(build_module(), entries))

    def test_equal_and_repeatable_dynamic_tags_preserve_symbol_maps(self):
        data = build_module()
        original = annotate_module.Module(data)
        for entries in ([(10, original.strsz)], [(1, 1), (1, 17)], [(0x60001000, 1), (0x60001000, 2)]):
            with self.subTest(entries=entries):
                repeated = annotate_module.Module(append_dynamic_tags(data, entries))
                self.assertEqual(repeated.imports(), original.imports())
                self.assertEqual(repeated.exports(), original.exports())

    def test_symbols_json_does_not_emit_labels_for_conflicting_tags(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "module.prx"
            path.write_bytes(append_dynamic_tags(build_module(), [(10, 1)]))
            output = io.StringIO()
            with contextlib.redirect_stdout(output), self.assertRaisesRegex(SystemExit, "conflicting duplicate DT_STRSZ"):
                annotate_module.main([str(path), "--no-names", "--symbols-json"])
            self.assertEqual(output.getvalue(), "")

    def test_dynamic_segment_must_contain_complete_terminated_tags(self):
        for size in (113, 128, 0x10000):
            with self.subTest(size=size):
                image = bytearray(build_module())
                struct.pack_into("<QQ", image, 64 + 2 * 56 + 32, size, size)
                with self.assertRaisesRegex(annotate_module.ModuleError, "PT_DYNAMIC"):
                    annotate_module.Module(image)
        self.assertTrue(annotate_module.Module(build_module()).imports())

    def test_symbol_entry_size_must_match_elf64(self):
        for size in (None, 0, 16, 32):
            with self.subTest(size=size):
                tags = tuple(tag for tag in DEFAULT_TAGS if tag != 11 or size is not None)
                data = build_module(tags=tags, values={} if size is None else {11: size})
                with self.assertRaisesRegex(annotate_module.ModuleError, "DT_SYMENT"):
                    annotate_module.Module(data)

    def test_unsupported_elf_header_layout_is_rejected(self):
        for form, offset, value in (("<B", 6, 0), ("<I", 20, 0), ("<H", 52, 63),
                                    ("<H", 54, 48), ("<Q", 32, 63), ("<H", 56, 0xFFFF)):
            with self.subTest(offset=offset, value=value):
                image = bytearray(build_module())
                struct.pack_into(form, image, offset, value)
                with self.assertRaises(annotate_module.ModuleError):
                    annotate_module.Module(image)
        self.assertTrue(annotate_module.Module(build_module()).exports())

    def test_files_that_are_not_elf_are_rejected_by_name(self):
        module = build_module()
        for name, image in (("empty", b""), ("shorter than an ELF header", module[:63]),
                            ("wrong magic", b"MZ\x90\x00" + module[4:])):
            with self.subTest(name=name):
                with self.assertRaisesRegex(annotate_module.ModuleError, "^not an ELF file$"):
                    annotate_module.Module(image)

    def test_32_bit_and_big_endian_elf_files_are_rejected_by_name(self):
        for name, offset, value in (("ELFCLASS32", 4, 1), ("ELFDATA2MSB", 5, 2)):
            with self.subTest(name=name):
                image = bytearray(build_module())
                image[offset] = value
                with self.assertRaisesRegex(annotate_module.ModuleError, "^not a 64-bit little-endian ELF$"):
                    annotate_module.Module(image)

    def test_unsupported_elf_version_and_header_size_name_the_field(self):
        for form, offset, value, message in (("<B", 6, 0, "^unsupported ELF version$"),
                                             ("<I", 20, 2, "^unsupported ELF version$"),
                                             ("<H", 52, 63, "^unsupported ELF header size$")):
            with self.subTest(offset=offset, value=value):
                image = bytearray(build_module())
                struct.pack_into(form, image, offset, value)
                with self.assertRaisesRegex(annotate_module.ModuleError, message):
                    annotate_module.Module(image)

    def test_short_program_headers_cannot_overlap_parser_reads(self):
        image = bytearray(build_module())
        struct.pack_into("<HH", image, 54, 48, 2)
        struct.pack_into("<IIQQQQQQ", image, 64, 1, 7, 0x1000, 0x1000, 0, 0x1810, 0x1810, 1)
        struct.pack_into("<IIQQQQQQ", image, 112, 2, 6, 0x2300, 0x2300, 0, 144, 144, 8)
        with self.assertRaisesRegex(annotate_module.ModuleError, "program header size"):
            annotate_module.Module(image)

    def test_missing_program_headers_report_the_missing_dynamic_header(self):
        for offset in (0, 63, 64):
            with self.subTest(offset=offset):
                image = bytearray(build_module())
                struct.pack_into("<Q", image, 32, offset)
                struct.pack_into("<H", image, 56, 0)
                with self.assertRaisesRegex(annotate_module.ModuleError, "^no PT_DYNAMIC program header$"):
                    annotate_module.Module(image)

    def test_nonempty_program_header_tables_must_fit_outside_the_elf_header(self):
        for offset in (0, 63, len(build_module()) - 55, 1 << 63):
            with self.subTest(offset=offset):
                image = bytearray(build_module())
                struct.pack_into("<Q", image, 32, offset)
                with self.assertRaisesRegex(annotate_module.ModuleError, "program header table is outside"):
                    annotate_module.Module(image)

    def test_tables_cannot_read_file_padding_past_the_load_segment(self):
        for tag in (5, 6, 23):
            with self.subTest(tag=tag):
                data = build_module(values={tag: DATA_ADDRESS + 0x800})
                with self.assertRaisesRegex(annotate_module.ModuleError, "PT_LOAD"):
                    module = annotate_module.Module(data)
                    module.imports()

    def test_an_exact_load_boundary_is_readable(self):
        data = build_module(values={23: DATA_ADDRESS + 0x7F8})
        data = with_relocation(data, 0x27F8, 0, SLOT, 1, 7)
        module = annotate_module.Module(data)
        self.assertEqual(module.imports(), {SLOT: symbol_name(IMPORT_NAME)})

    def test_contiguous_load_segments_can_cover_one_table_without_a_gap(self):
        for gap in (0, 1):
            with self.subTest(gap=gap):
                data = bytearray(build_module())
                struct.pack_into("<H", data, 0x38, 4)
                struct.pack_into("<QQ", data, 64 + 56 + 32, 0x110, 0x110)
                struct.pack_into("<IIQQQQQQ", data, 64 + 3 * 56, 1, 6, 0x2110 + gap,
                                 DATA_ADDRESS + 0x110 + gap, 0, 0x700 - gap, 0x700 - gap, 1)
                if gap:
                    with self.assertRaisesRegex(annotate_module.ModuleError, "PT_LOAD"):
                        annotate_module.Module(bytes(data))
                else:
                    self.assertEqual(annotate_module.Module(bytes(data)).imports(), {SLOT: symbol_name(IMPORT_NAME)})

    def test_defined_symbols_bound_to_this_module_are_not_imports(self):
        for binding, visibility, section, kind, expected in (
                (1, 3, 1, 16, False), (1, 3, 1, 17, False), (1, 2, 1, 6, False),
                (1, 1, 1, 1, False), (0, 0, 1, 1, False), (1, 0, 1, 6, True),
                (2, 0, 0, 6, True), (1, 3, 1, 5, True)):
            with self.subTest(binding=binding, visibility=visibility, section=section, kind=kind):
                symbol_type = 6 if kind in (16, 17) else 1
                image = bytearray(build_module(symbols=[(IMPORT_NAME, section, binding << 4 | symbol_type, 0)]))
                image[0x2040 + 24 + 5] = visibility
                image = with_relocation(image, 0x2280, 0, SLOT, 1, kind)
                self.assertEqual(annotate_module.Module(image).imports(), {SLOT: symbol_name(IMPORT_NAME)} if expected else {})

    def test_none_relocations_do_not_read_the_symbol_or_add_a_slot(self):
        for table in (0x2200, 0x2280):
            for symbol_index in (0, 1, 0xFFFFFFFF):
                with self.subTest(table=table, symbol_index=symbol_index):
                    size_tag = 8 if table == 0x2200 else 2
                    module = build_module(tags=DEFAULT_TAGS + (7, 8), values={size_tag: 24}, relocations=(), glob_dats=())
                    module = with_relocation(module, table, 0, SLOT, symbol_index, 0)
                    self.assertEqual(annotate_module.Module(module).imports(), {})

    def test_none_relocation_does_not_replace_a_real_import(self):
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 0, 0x12, 0)]
        for table, kind in ((0x2200, 6), (0x2280, 7)):
            for none_index in (0, 1):
                with self.subTest(table=table, none_index=none_index):
                    size_tag = 8 if table == 0x2200 else 2
                    module = build_module(tags=DEFAULT_TAGS + (7, 8), values={size_tag: 48}, symbols=symbols,
                                          relocations=(), glob_dats=())
                    module = with_relocation(module, table, none_index, SLOT, 3, 0)
                    module = with_relocation(module, table, 1 - none_index, SLOT, 1, kind)
                    self.assertEqual(annotate_module.Module(module).imports(), {SLOT: symbol_name(IMPORT_NAME)})

    def test_real_import_with_invalid_symbol_still_fails(self):
        for table, kind in ((0x2200, 6), (0x2280, 7)):
            with self.subTest(table=table):
                size_tag = 8 if table == 0x2200 else 2
                module = build_module(tags=DEFAULT_TAGS + (7, 8), values={size_tag: 24}, relocations=(), glob_dats=())
                module = with_relocation(module, table, 0, SLOT, 0xFFFFFFFF, kind)
                with self.assertRaisesRegex(annotate_module.ModuleError, "symbol index .* is outside"):
                    annotate_module.Module(module).imports()

    def test_gnu_hash_bloom_filter_size_must_be_nonzero_power_of_two(self):
        for bloom_count in (0, 3, 1025):
            with self.subTest(bloom_count=bloom_count):
                module = build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), kind="gnu", bloom_count=bloom_count)
                with self.assertRaisesRegex(annotate_module.ModuleError, "GNU hash Bloom filter count %d is not a power of two" % bloom_count):
                    annotate_module.Module(module)

    def test_gnu_hash_accepts_valid_bloom_filter_sizes(self):
        for bloom_count in (1, 2, 4):
            with self.subTest(bloom_count=bloom_count):
                module = annotate_module.Module(build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), kind="gnu", bloom_count=bloom_count))
                self.assertEqual(module.symbol_count, len(DEFAULT_SYMBOLS) + 1)

    def test_gnu_hash_accepts_empty_symbol_table(self):
        module = annotate_module.Module(build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), symbols=[], relocations=(), kind="gnu", bloom_count=1))
        self.assertEqual(module.symbol_count, 1)

    def test_empty_gnu_hash_keeps_imports_from_both_relocation_tables(self):
        symbols = [(IMPORT_NAME, 0, 0x12, 0), (SECOND_IMPORT_NAME, 0, 0x12, 0)]
        image = bytearray(build_module(tags=(GNU_HASH, 5, 6, 10, 11, 7, 8, 23, 2, 20), symbols=symbols,
                                      glob_dats=((SLOT + 8, 2),), kind="gnu"))
        struct.pack_into("<I", image, 0x2018, 0)
        module = annotate_module.Module(image)
        self.assertEqual(module.symbol_count, 3)
        self.assertEqual(module.imports(), {SLOT: symbol_name(IMPORT_NAME), SLOT + 8: symbol_name(SECOND_IMPORT_NAME)})
        self.assertEqual(module.exports(), ({}, {}))
        names = annotate_module.Namer({nid(IMPORT_NAME): IMPORT_NAME, nid(SECOND_IMPORT_NAME): SECOND_IMPORT_NAME})
        self.assertEqual(annotate_module.ghidra_symbols(module, names),
                         ["imp_%s %#x l" % (IMPORT_NAME, SLOT), "imp_%s %#x l" % (SECOND_IMPORT_NAME, SLOT + 8)])

    def test_empty_gnu_hash_ignores_unused_relocation_symbol_indices(self):
        image = build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), symbols=[], kind="gnu")
        image = with_relocation(image, 0x2280, 0, SLOT, 0xFFFFFFFF, 0)
        module = annotate_module.Module(image)
        self.assertEqual(module.symbol_count, 1)
        self.assertEqual(module.imports(), {})

    def test_empty_gnu_hash_still_validates_relocations_and_symbol_ranges(self):
        for values, index, message in (({2: 25}, 1, "multiple"), ({23: DATA_ADDRESS + 0x800}, 1, "PT_LOAD"),
                                       ({}, 0xFFFFFFFF, "PT_LOAD|symbol index .* is outside")):
            with self.subTest(values=values, index=index):
                image = bytearray(build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), values=values,
                                              symbols=[(IMPORT_NAME, 0, 0x12, 0)], kind="gnu"))
                struct.pack_into("<I", image, 0x2018, 0)
                image = with_relocation(image, 0x2280, 0, SLOT, index, 7)
                with self.assertRaisesRegex(annotate_module.ModuleError, message):
                    annotate_module.Module(image).imports()

    def test_nonempty_gnu_hash_keeps_its_symbol_count_limit(self):
        image = build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20),
                             symbols=[(IMPORT_NAME, 0, 0x12, 0)], relocations=((SLOT, 3),), kind="gnu")
        module = annotate_module.Module(image)
        self.assertEqual(module.symbol_count, 2)
        with self.assertRaisesRegex(annotate_module.ModuleError, "symbol index 3 is outside"):
            module.imports()

    def test_dt_hash_precedence_preserves_unused_invalid_gnu_hash(self):
        tags = (4, GNU_HASH, 5, 6, 10, 11, 23, 2, 20)
        module = build_module(tags=tags, values={GNU_HASH: DATA_ADDRESS + 0x400}, kind="sysv", bloom_count=3)
        self.assertEqual(annotate_module.Module(module).symbol_count, len(DEFAULT_SYMBOLS) + 1)


class ObjdumpDiscoveryTests(unittest.TestCase):
    def discover(self, versions, unsupported=(), false_success=()):
        def which(name):
            return "/bin/" + name if name in versions else None

        def run(command, **kwargs):
            name = Path(command[0]).name
            if command[1] == "--version":
                return subprocess.CompletedProcess(command, 0, versions[name], "")
            self.assertIn("i386:x86-64", command)
            instruction = "64-bit address is disabled" if name in false_success else "ret"
            output = f"   0:\t{instruction}\n"
            return subprocess.CompletedProcess(command, int(name in unsupported), output, "")

        annotate_module.gnu_objdump.cache_clear()
        self.addCleanup(annotate_module.gnu_objdump.cache_clear)
        with mock.patch.object(annotate_module.shutil, "which", which), mock.patch.object(annotate_module.subprocess, "run", run):
            return annotate_module.gnu_objdump()

    def test_llvm_objdump_is_passed_over_for_gnu_gobjdump(self):
        found = self.discover({"objdump": "Apple LLVM version 21.0.0\n", "gobjdump": "GNU objdump (GNU Binutils) 2.45\n"})
        self.assertEqual(found, "/bin/gobjdump")

    def test_arm_gnu_objdump_is_passed_over_for_x86_64_cross_objdump(self):
        version = "GNU objdump (GNU Binutils) 2.42\n"
        found = self.discover({"objdump": version, "x86_64-linux-gnu-objdump": version}, unsupported=("objdump",))
        self.assertEqual(found, "/bin/x86_64-linux-gnu-objdump")
        self.assertIsNone(self.discover({"objdump": version}, unsupported=("objdump",)))

    def test_32_bit_objdump_that_exits_successfully_is_skipped(self):
        version = "GNU objdump (GNU Binutils) 2.28\n"
        found = self.discover({"objdump": version, "gobjdump": version}, false_success=("objdump",))
        self.assertEqual(found, "/bin/gobjdump")

    def test_only_llvm_objdump_is_refused_by_name(self):
        self.assertIsNone(self.discover({"objdump": "Apple LLVM version 21.0.0\n"}))
        with mock.patch.object(annotate_module, "gnu_objdump", lambda: None):
            with self.assertRaisesRegex(annotate_module.ModuleError, "GNU binutils objdump with x86-64 support is required"):
                annotate_module.disassemble(b"\xc3", 0x1000)


class AnnotateModuleTests(unittest.TestCase):
    def setUp(self):
        if annotate_module.gnu_objdump() is None:
            self.skipTest("GNU binutils objdump (objdump or gobjdump) is required to run these tests")
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.database = self.root / "db.csv"
        names = (IMPORT_NAME, SECOND_IMPORT_NAME, TLS_NAME, EXPORT_NAME)
        self.database.write_text("".join("%s %s%s\n" % (nid(name), name, "_nid_postfix" if name == EXPORT_NAME else "#A#A") for name in names),
                                 encoding="utf-8")

    def run_tool(self, module, *extra):
        path = self.root / "module.prx"
        path.write_bytes(module)
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            annotate_module.main([str(path), "--out", str(self.root / "out")] + list(extra))
        return stdout.getvalue()

    def annotate(self, module):
        return self.run_tool(module, "--db", str(self.database))

    def read(self, suffix):
        return (self.root / ("out" + suffix)).read_text(encoding="utf-8")

    def assert_fails(self, module, message):
        with self.assertRaises(SystemExit) as raised:
            self.run_tool(module, "--no-names")
        self.assertIn(message, str(raised.exception))

    def test_names_imports_stubs_calls_and_exports(self):
        summary = self.annotate(build_module())
        self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)
        self.assertEqual("%#x %s %s\n" % (SLOT, symbol_name(IMPORT_NAME), IMPORT_NAME), self.read(".imports.txt"))
        self.assertEqual("%#x %s %s\n" % (EXPORT_ADDRESS, symbol_name(EXPORT_NAME), EXPORT_NAME), self.read(".exports.txt"))
        listing = self.read(".asm").splitlines()
        self.assertTrue(instruction(listing, "jmp").endswith("; GOT " + IMPORT_NAME))
        self.assertTrue(instruction(listing, "call").endswith("; -> " + IMPORT_NAME))
        header = listing.index("; ===== export " + EXPORT_NAME)
        self.assertEqual(instruction(listing, "ret"), listing[header + 1])
        self.assertEqual([], [path.name for path in self.root.iterdir() if path.suffix == ".bin"])

    def test_direct_calls_and_tail_jumps_name_exported_functions(self):
        code = b"\xe8\x06\x00\x00\x00\xe9\x01\x00\x00\x00\x90\xc3"
        symbols = [(EXPORT_NAME, 1, 0x12, EXPORT_ADDRESS), (SECOND_IMPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
        self.annotate(build_module(code=code, symbols=symbols, relocations=()))
        listing = self.read(".asm").splitlines()
        names = ", ".join(sorted((EXPORT_NAME, SECOND_IMPORT_NAME)))
        for mnemonic in ("call", "jmp"):
            self.assertTrue(instruction(listing, mnemonic).endswith("; -> " + names), listing)

    def test_lea_names_exported_callback_and_zero_filled_data_aliases(self):
        data = DATA_ADDRESS + 0x910
        symbols = [(EXPORT_NAME, 1, 0x12, CODE_ADDRESS), (SECOND_IMPORT_NAME, 2, 0x11, data),
                   (IMPORT_NAME, 2, 0x21, data), (TLS_NAME, 2, 0x16, data)]
        code = bytearray()
        for opcode, target in ((b"\x48\x8d\x05", CODE_ADDRESS), (b"\x48\x8d\x0d", data),
                               (b"\x48\x8b\x05", data), (b"\x66\x8d\x05", data), (b"\x48\x8d\x05", data + 1)):
            code += opcode
            code += struct.pack("<i", target - (CODE_ADDRESS + len(code) + 4))
        image = bytearray(build_module(code=code + b"\xc3", symbols=symbols, relocations=()))
        struct.pack_into("<Q", image, 64 + 56 + 40, 0x920)
        self.annotate(image)
        notes = [line.split("; address of ")[1] for line in self.read(".asm").splitlines() if "; address of " in line]
        self.assertEqual(notes, [EXPORT_NAME, ", ".join(sorted((IMPORT_NAME, SECOND_IMPORT_NAME)))])

    def test_lea_ignores_non_address_exports_and_preserves_import_slots(self):
        for section, kind, target in ((0xfff1, 0x11, DATA_ADDRESS), (0xfff2, 0x11, DATA_ADDRESS),
                                      (1, 0x16, DATA_ADDRESS), (0, 0x11, DATA_ADDRESS), (1, 0x11, 0x9000),
                                      (1, 0x12, DATA_ADDRESS), (1, 0x11, SLOT)):
            with self.subTest(section=section, kind=kind, target=target):
                code = b"\x48\x8d\x05" + struct.pack("<i", target - CODE_ADDRESS - 7) + b"\xc3"
                symbols = [(IMPORT_NAME, 0, 0x12, 0), (EXPORT_NAME, section, kind, target)]
                self.annotate(build_module(code=code, symbols=symbols))
                line = instruction(self.read(".asm").splitlines(), "lea")
                self.assertNotIn("; address of", line)
                self.assertEqual("; GOT " + IMPORT_NAME in line, target == SLOT)

    def test_direct_branch_target_requires_a_defined_function_in_executable_code(self):
        for section, kind, target in ((1, 0x11, EXPORT_ADDRESS), (1, 0x16, EXPORT_ADDRESS),
                                      (0, 0x12, EXPORT_ADDRESS), (0xfff2, 0x12, EXPORT_ADDRESS),
                                      (1, 0x12, DATA_ADDRESS)):
            with self.subTest(section=section, kind=kind, target=target):
                code = b"\xe8" + struct.pack("<i", target - CODE_ADDRESS - 5) + bytes(6) + b"\xc3"
                self.annotate(build_module(code=code, symbols=[(EXPORT_NAME, section, kind, target)], relocations=()))
                self.assertNotIn("; ->", instruction(self.read(".asm").splitlines(), "call"))

    def test_listing_names_lifecycle_targets_before_unwind_ranges(self):
        code = b"\xe8\x05\x00\x00\x00\xe9\x00\x00\x00\x00\x90\xc3"
        target = CODE_ADDRESS + 10
        image = unwind_image([target], code=code, relocations=())
        self.annotate(append_dynamic_tags(image, [(12, target), (13, EXPORT_ADDRESS)]))
        listing = self.read(".asm").splitlines()
        self.assertEqual(listing[listing.index("; ===== elf_init") + 1], instruction(listing, "nop"))
        for mnemonic in ("call", "jmp"):
            self.assertTrue(instruction(listing, mnemonic).endswith("; -> elf_init"), listing)
        self.assertIn("; ===== export " + EXPORT_NAME, listing)
        self.assertNotIn("elf_fini", self.read(".asm"))
        self.assertNotIn("unwind_", self.read(".asm"))
        self.assertNotIn("elf_init", self.read(".exports.txt"))

    def test_listing_names_relocated_and_stored_lifecycle_aliases(self):
        code = b"\xe8\x00\x00\x00\x00\xc3"
        target = CODE_ADDRESS + 5
        image = build_module(code=code, symbols=(), relocations=(), tags=DEFAULT_TAGS + (7, 8), values={8: 24})
        image = bytearray(append_dynamic_tags(image, [(25, DATA_ADDRESS + 0x600), (27, 16), (13, target)]))
        struct.pack_into("<QQq", image, 0x2200, DATA_ADDRESS + 0x600, 8, target)
        struct.pack_into("<Q", image, 0x2608, target)
        self.annotate(image)
        listing = self.read(".asm").splitlines()
        names = "elf_fini, elf_init_array_0, elf_init_array_1"
        self.assertIn("; ===== " + names, listing)
        self.assertTrue(instruction(listing, "call").endswith("; -> " + names), listing)

    def test_listing_ignores_array_targets_inside_instructions_and_at_stubs(self):
        image = bytearray(append_dynamic_tags(build_module(), [(25, DATA_ADDRESS + 0x600), (27, 16)]))
        struct.pack_into("<QQ", image, 0x2600, CODE_ADDRESS, CALL_ADDRESS + 1)
        self.annotate(image)
        listing = self.read(".asm").splitlines()
        self.assertNotIn("elf_init", self.read(".asm"))
        self.assertTrue(instruction(listing, "call").endswith("; -> " + IMPORT_NAME))

    def test_listing_restarts_at_dynamic_entries_after_padding(self):
        image = build_module(code=b"\x00\x90\xc3\x00\x90\xc3", symbols=(), relocations=())
        self.annotate(append_dynamic_tags(image, [(13, CODE_ADDRESS + 4), (12, CODE_ADDRESS + 1)]))
        listing = self.read(".asm").splitlines()
        for name, address in (("elf_init", CODE_ADDRESS + 1), ("elf_fini", CODE_ADDRESS + 4)):
            line = listing[listing.index("; ===== " + name) + 1]
            self.assertEqual(int(line.split(":")[0], 16), address)
            self.assertIn("nop", line)

    def test_listing_restarts_at_exported_functions_after_data(self):
        first, second = CODE_ADDRESS + 9, CODE_ADDRESS + 18
        code = b"\xe8" + struct.pack("<i", second - CODE_ADDRESS - 5) + b"\xc3\x48\xb8\x01\xb8\x01\x00\x00\x00\xc3\x48\xb8\x01\x90\xc3"
        for kind in (0x12, 0x1a):
            with self.subTest(kind=kind):
                symbols = [(EXPORT_NAME, 1, kind, first), (SECOND_IMPORT_NAME, 1, 0x12, second)]
                self.annotate(build_module(code=code, symbols=symbols, relocations=()))
                listing = self.read(".asm").splitlines()
                for name, address, mnemonic in ((EXPORT_NAME, first, "mov"), (SECOND_IMPORT_NAME, second, "nop")):
                    line = listing[listing.index("; ===== export " + name) + 1]
                    self.assertEqual(int(line.split(":")[0], 16), address)
                    self.assertIn(mnemonic, line)
                self.assertTrue(instruction(listing, "call").endswith("; -> " + SECOND_IMPORT_NAME), listing)

    def test_exported_data_does_not_restart_the_listing(self):
        code = b"\xb8\x01\x00\x00\x00\xc3"
        self.annotate(build_module(code=code, symbols=[(EXPORT_NAME, 1, 0x11, CODE_ADDRESS + 2)], relocations=()))
        listing = self.read(".asm").splitlines()
        addresses = [int(match.group(1), 16) for line in listing if (match := annotate_module.LINE_ADDRESS.match(line))]
        self.assertEqual(addresses, [CODE_ADDRESS, CODE_ADDRESS + 5])

    def test_aligned_exported_functions_need_one_disassembly_per_segment(self):
        symbols = [(EXPORT_NAME, 1, 0x12, CODE_ADDRESS + 1), (SECOND_IMPORT_NAME, 1, 0x12, CODE_ADDRESS + 2)]
        with mock.patch.object(annotate_module, "disassemble", wraps=annotate_module.disassemble) as disassemble:
            self.annotate(build_module(code=b"\xc3\x90\xc3", symbols=symbols, relocations=()))
        disassemble.assert_called_once()

    def test_listing_labels_tlsdesc_and_only_executable_preinit_arrays(self):
        image = build_module(code=b"\x90\xc3", symbols=(), relocations=())
        image = bytearray(append_dynamic_tags(image, [(annotate_module.DT_TLSDESC_PLT, CODE_ADDRESS),
                                                      (32, DATA_ADDRESS + 0x600), (33, 8)]))
        struct.pack_into("<Q", image, 0x2600, CODE_ADDRESS + 1)
        self.annotate(image)
        self.assertIn("; ===== elf_tlsdesc_plt", self.read(".asm"))
        self.assertNotIn("elf_preinit_array", self.read(".asm"))
        struct.pack_into("<H", image, 16, 2)
        self.annotate(image)
        self.assertIn("; ===== elf_preinit_array_0", self.read(".asm"))

    def test_malformed_lifecycle_array_keeps_the_listing(self):
        image = append_dynamic_tags(build_module(), [(12, CALL_ADDRESS), (25, DATA_ADDRESS), (27, 9)])
        warning = io.StringIO()
        with contextlib.redirect_stderr(warning):
            self.annotate(image)
        self.assertIn("DT_INIT_ARRAYSZ", warning.getvalue())
        self.assertIn("; ===== elf_init", self.read(".asm"))
        self.assertIn("; ===== export " + EXPORT_NAME, self.read(".asm"))

    def test_listing_names_calls_and_jumps_to_unnamed_unwind_ranges(self):
        private = CODE_ADDRESS + 10
        code = b"\xe8\x05\x00\x00\x00\xe9\x00\x00\x00\x00\x90\xc3"
        self.annotate(unwind_image([private, private, EXPORT_ADDRESS, DATA_ADDRESS], code=code, relocations=()))
        listing = self.read(".asm").splitlines()
        self.assertEqual([line for line in listing if line.startswith("; ===== unwind")], ["; ===== unwind range unwind_100a"])
        for mnemonic in ("call", "jmp"):
            self.assertTrue(instruction(listing, mnemonic).endswith("; -> unwind_100a"), listing)
        self.assertEqual(listing[listing.index("; ===== unwind range unwind_100a") + 1], instruction(listing, "nop"))
        self.assertIn("; ===== export " + EXPORT_NAME, listing)
        self.assertNotIn("unwind_", self.read(".exports.txt"))

    def test_unwind_range_at_import_stub_keeps_import_name(self):
        self.annotate(unwind_image([CODE_ADDRESS]))
        listing = self.read(".asm").splitlines()
        self.assertFalse(any("unwind_" in line for line in listing))
        self.assertTrue(instruction(listing, "call").endswith("; -> " + IMPORT_NAME))

    def test_linker_values_cannot_name_a_branch_or_hide_an_unwind_range(self):
        symbols = [(IMPORT_NAME, 0xfff1, 0x12, EXPORT_ADDRESS), (SECOND_IMPORT_NAME, 0xfff2, 0x11, EXPORT_ADDRESS),
                   (EXPORT_NAME, 1, 0x12, CODE_ADDRESS)]
        code = b"\xe8\x06\x00\x00\x00" + b"\x90" * 6 + b"\xc3"
        self.annotate(unwind_image([EXPORT_ADDRESS], code=code, symbols=symbols, relocations=()))
        listing = self.read(".asm").splitlines()
        self.assertEqual([line for line in listing if line.startswith("; ===== export")], ["; ===== export " + EXPORT_NAME])
        self.assertIn("; ===== unwind range unwind_100b", listing)
        self.assertTrue(instruction(listing, "call").endswith("; -> unwind_100b"))
        inventory = self.read(".exports.txt")
        for name in (IMPORT_NAME, SECOND_IMPORT_NAME):
            self.assertIn(f"{EXPORT_ADDRESS:#x} {symbol_name(name)} {name}\n", inventory)

    def test_branch_annotation_requires_a_listed_unwind_target_instruction(self):
        code = b"\xe8\x01\x00\x00\x00\xb8\x90\x90\x90\x90\xc3"
        self.annotate(unwind_image([CODE_ADDRESS + 6], code=code, symbols=(), relocations=()))
        self.assertNotIn("unwind_", self.read(".asm"))

    def test_bad_unwind_entry_omits_partial_labels_but_keeps_the_listing(self):
        image = unwind_image([CODE_ADDRESS, CODE_ADDRESS + 6], relocations=())
        struct.pack_into("<i", image, 0x2518, -1)
        warning = io.StringIO()
        with contextlib.redirect_stderr(warning):
            self.annotate(image)
        self.assertIn("skipping unwind labels", warning.getvalue())
        self.assertNotIn("unwind_", self.read(".asm"))
        self.assertIn("; ===== export " + EXPORT_NAME, self.read(".asm"))

    def test_endbr64_stubs_name_branches_to_both_entry_addresses(self):
        for address in (0, CODE_ADDRESS, 0x100001000):
            for prefix in (b"", b"\xf2", b"\x67", b"\xf2\x67"):
                if address > 0xFFFFFFFF and b"\x67" not in prefix:
                    continue
                with self.subTest(address=address, prefix=prefix):
                    code = b"\xf3\x0f\x1e\xfa" + prefix + b"\xff\x25"
                    code += struct.pack("<I", (SLOT - address - len(code) - 4) & 0xFFFFFFFF)
                    branches = []
                    for opcode in (b"\xe8", b"\xe9"):
                        for target in (address, address + 4):
                            location = address + len(code)
                            branches.append(location)
                            code += opcode + struct.pack("<i", target - location - 5)
                    image = bytearray(build_module(code=code + b"\xc3", symbols=[(IMPORT_NAME, 0, 0x12, 0)]))
                    struct.pack_into("<Q", image, 64 + 16, address)
                    self.annotate(image)
                    listing = self.read(".asm").splitlines()
                    lines = {int(match.group(1), 16): line for line in listing
                             if (match := annotate_module.LINE_ADDRESS.match(line))}
                    for location in branches:
                        self.assertTrue(lines[location].endswith("; -> " + IMPORT_NAME), lines[location])
                    self.assertTrue(lines[address + 4].endswith("; GOT " + IMPORT_NAME))

    def test_endbr64_followed_by_other_instructions_is_not_a_stub_alias(self):
        namer = annotate_module.Namer({nid(IMPORT_NAME): IMPORT_NAME})
        for middle in (b"\x90", b"\x50", b"\xcc"):
            with self.subTest(middle=middle):
                code = b"\xf3\x0f\x1e\xfa" + middle + b"\xff\x25"
                code += struct.pack("<i", SLOT - CODE_ADDRESS - len(code) - 4)
                listing = annotate_module.disassemble(code, CODE_ADDRESS)
                self.assertEqual(annotate_module.find_stubs(listing, {SLOT: symbol_name(IMPORT_NAME)}, namer),
                                 {CODE_ADDRESS + 4 + len(middle): IMPORT_NAME})

    def test_endbr64_stub_alias_requires_a_contiguous_listing(self):
        namer = annotate_module.Namer({nid(IMPORT_NAME): IMPORT_NAME})
        for preceding, address in ((["1000: endbr64"], 0x1008), (["1000: endbr64", ""], 0x1004),
                                   (["1000: endbr64", "; ===== segment 0x1004"], 0x1004),
                                   (["1000: data16 endbr64"], 0x1004), (["1000: endbr32"], 0x1004)):
            with self.subTest(preceding=preceding, address=address):
                listing = preceding + ["%x: jmp *0x17f6(%%rip) # 0x2800" % address]
                self.assertEqual(annotate_module.find_stubs(listing, {SLOT: symbol_name(IMPORT_NAME)}, namer),
                                 {address: IMPORT_NAME})
        listing = ["1000: endbr64", "1004: jmp *%rax"]
        self.assertEqual(annotate_module.find_stubs(listing, {SLOT: symbol_name(IMPORT_NAME)}, namer), {})

    def test_unknown_nid_prints_the_nid(self):
        db = self.root / "db.csv"
        db.write_text("AAAAAAAAAAA some_other_name\n", encoding="utf-8")
        self.run_tool(build_module(), "--db", str(db))
        self.assertEqual("%#x %s %s\n" % (SLOT, symbol_name(IMPORT_NAME), nid(IMPORT_NAME)), self.read(".imports.txt"))
        self.assertIn("; -> " + nid(IMPORT_NAME), self.read(".asm"))

    def test_no_names_skips_the_database(self):
        self.run_tool(build_module(), "--no-names")
        self.assertIn("; -> " + nid(IMPORT_NAME), self.read(".asm"))

    def test_database_without_nid_records_is_reported(self):
        db = self.root / "empty.csv"
        db.write_text("# comment only\n", encoding="utf-8")
        with self.assertRaises(SystemExit) as raised:
            self.run_tool(build_module(), "--db", str(db))
        self.assertEqual(raised.exception.code, "%s: %s: database contains no valid NID records" % (self.root / "module.prx", db))
        self.assertEqual([], list(self.root.glob("out*")))

    def test_a_temporary_directory_outside_the_ansi_code_page_is_disassembled(self):
        temporary = self.root / "тест 界 \U0001f3ae"
        temporary.mkdir()
        with mock.patch.object(tempfile, "tempdir", str(temporary)):
            summary = self.annotate(build_module())
        self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)
        self.assertTrue(instruction(self.read(".asm").splitlines(), "call").endswith("; -> " + IMPORT_NAME))
        self.assertEqual([], list(temporary.iterdir()))

    def test_objdump_found_through_a_relative_path_entry_is_disassembled(self):
        found = Path(annotate_module.gnu_objdump()).absolute()
        self.addCleanup(annotate_module.gnu_objdump.cache_clear)
        self.addCleanup(os.chdir, os.getcwd())
        annotate_module.gnu_objdump.cache_clear()
        os.chdir(found.parent.parent)
        with mock.patch.dict(os.environ, {"PATH": found.parent.name}):
            self.assertFalse(Path(annotate_module.gnu_objdump()).is_absolute())
            summary = self.annotate(build_module())
        self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)

    def test_listing_marks_the_elf_entry_instruction(self):
        image = bytearray(build_module(code=b"\xe8\x90\x90\x90\x90\xc3"))
        entry = CODE_ADDRESS + 1
        struct.pack_into("<Q", image, 24, entry)
        self.annotate(image)
        lines = self.read(".asm").splitlines()
        self.assertEqual(lines.count("; ===== ELF entry point"), 1)
        line = lines[lines.index("; ===== ELF entry point") + 1]
        self.assertEqual(int(line.split(":")[0], 16), entry)
        self.assertIn("nop", line)

    def test_direct_jump_to_elf_entry_gets_fallback_name_without_overriding_export(self):
        code = b"\xe9" + struct.pack("<i", 0) + b"\xc3"
        image = bytearray(build_module(code=code, symbols=[], relocations=()))
        struct.pack_into("<Q", image, 24, CODE_ADDRESS + 5)
        self.annotate(image)
        listing = self.read(".asm").splitlines()
        self.assertEqual(listing.count("; ===== ELF entry point"), 1)
        self.assertTrue(instruction(listing, "jmp").endswith("; -> elf_entry"))

        exported = bytearray(build_module(code=code, symbols=[(EXPORT_NAME, 1, 0x12, CODE_ADDRESS + 5)], relocations=()))
        struct.pack_into("<Q", exported, 24, CODE_ADDRESS + 5)
        self.annotate(exported)
        self.assertTrue(instruction(self.read(".asm").splitlines(), "jmp").endswith("; -> " + EXPORT_NAME))

    def test_mismatching_database_name_is_not_used(self):
        wrong = self.root / "wrong.csv"
        wrong.write_text("%s sceKernelOther\n" % nid(IMPORT_NAME), encoding="utf-8")
        self.run_tool(build_module(), "--db", str(wrong))
        self.assertNotIn("sceKernelOther", self.read(".asm"))

    def test_gnu_hash_gives_the_symbol_count(self):
        symbols = [(IMPORT_NAME, 0, 0x12, 0), (SECOND_IMPORT_NAME, 0, 0x12, 0), (EXPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
        self.annotate(build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), symbols=symbols, kind="gnu"))
        self.assertIn(EXPORT_NAME, self.read(".exports.txt"))

    def test_glob_dat_slot_referenced_by_an_indirect_call(self):
        code = b"\xff\x15" + struct.pack("<i", SLOT + 8 - (CODE_ADDRESS + 6)) + b"\xc3"
        symbols = [(IMPORT_NAME, 0, 0x12, 0), (SECOND_IMPORT_NAME, 0, 0x12, 0)]
        self.annotate(build_module(tags=(4, 5, 6, 10, 11, 7, 8, 23, 2, 20), symbols=symbols, relocations=(), glob_dats=((SLOT + 8, 2),), code=code))
        self.assertIn("%#x %s %s\n" % (SLOT + 8, symbol_name(SECOND_IMPORT_NAME), SECOND_IMPORT_NAME), self.read(".imports.txt"))
        self.assertTrue(instruction(self.read(".asm").splitlines(), "call").endswith("; GOT " + SECOND_IMPORT_NAME))

    def test_prefixed_stub_is_recognised(self):
        self.annotate(build_module(code=code_bytes(b"\xf2")))
        self.assertTrue(instruction(self.read(".asm").splitlines(), "call").endswith("; -> " + IMPORT_NAME))

    def test_eip_relative_stubs_and_calls_use_wrapped_got_addresses(self):
        for address in (CODE_ADDRESS, 0xFFFFF000, 0x100001000):
            for prefix in (b"\x67", b"\xf2\x67", b"\x3e\x67", b"\xf2\x3e\x67"):
                with self.subTest(address=address, prefix=prefix):
                    length = len(prefix) + 6
                    code = prefix + b"\xff\x25" + struct.pack("<I", (SLOT - address - length) & 0xFFFFFFFF)
                    code += b"\xe8" + struct.pack("<i", -length - 5) + b"\xc3"
                    module = bytearray(build_module(code=code))
                    struct.pack_into("<Q", module, 64 + 16, address)
                    summary = self.annotate(bytes(module))
                    self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)
                    listing = self.read(".asm").splitlines()
                    self.assertTrue(instruction(listing, "jmp").endswith("; GOT " + IMPORT_NAME))
                    self.assertTrue(instruction(listing, "call").endswith("; -> " + IMPORT_NAME))

    def test_eip_references_do_not_name_the_unwrapped_address(self):
        address = 0x100001000
        for opcode in (b"\xff\x15", b"\x48\x8b\x05"):
            with self.subTest(opcode=opcode):
                length = 1 + len(opcode) + 4
                code = b"\x67" + opcode + struct.pack("<I", (SLOT - address - length) & 0xFFFFFFFF) + b"\xc3"
                symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 0, 0x12, 0)]
                module = bytearray(build_module(code=code, symbols=symbols,
                                               relocations=((SLOT, 1), (0x100000000 + SLOT, 3))))
                struct.pack_into("<Q", module, 64 + 16, address)
                self.annotate(bytes(module))
                line = next(line for line in self.read(".asm").splitlines() if "(%eip)" in line)
                self.assertTrue(line.endswith("; GOT " + IMPORT_NAME), line)
                self.assertNotIn("; GOT " + SECOND_IMPORT_NAME, self.read(".asm"))

    def test_segment_relative_operands_do_not_name_flat_import_slots(self):
        for segment in (b"\x64", b"\x65"):
            for address_prefix in (b"", b"\x67"):
                with self.subTest(segment=segment, address_prefix=address_prefix):
                    summary = self.annotate(build_module(code=code_bytes(segment + address_prefix)))
                    self.assertIn("0 stubs", summary)
                    self.assertNotIn("; GOT ", self.read(".asm"))
                    self.assertNotIn("; -> ", self.read(".asm"))

    def test_lea_destination_width_controls_import_address(self):
        address = 0x100001000
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 0, 0x12, 0)]
        for segment in (b"", b"\x64", b"\x65"):
            for address_prefix in (b"", b"\x67"):
                with self.subTest(segment=segment, address_prefix=address_prefix):
                    code, expected = b"", {}
                    for opcode in (0x8D, 0x8B):
                        for width in (16, 32, 64):
                            for register in range(16):
                                rex = (0x48 if width == 64 else 0x40) | (4 if register >= 8 else 0)
                                prefix = segment + (b"\x66" if width == 16 else b"") + address_prefix
                                if rex != 0x40:
                                    prefix += bytes([rex])
                                encoded = prefix + bytes([opcode, 5 | ((register & 7) << 3)])
                                location = address + len(code)
                                next_address = location + len(encoded) + 4
                                code += encoded + struct.pack("<I", (SLOT - next_address) & 0xFFFFFFFF)
                                if opcode == 0x8D:
                                    name = None if width == 16 else IMPORT_NAME if width == 32 or address_prefix else SECOND_IMPORT_NAME
                                else:
                                    name = None if segment else IMPORT_NAME if address_prefix else SECOND_IMPORT_NAME
                                expected[location] = (opcode, width, register, name)
                    module = bytearray(build_module(code=code + b"\xc3", symbols=symbols,
                                                   relocations=((SLOT, 1), (0x100000000 + SLOT, 3))))
                    struct.pack_into("<Q", module, 64 + 16, address)
                    self.annotate(bytes(module))
                    observed = set()
                    for line in self.read(".asm").splitlines():
                        match = annotate_module.LINE_ADDRESS.match(line)
                        location = int(match.group(1), 16) if match else None
                        if location not in expected:
                            continue
                        observed.add(location)
                        opcode, width, register, name = expected[location]
                        with self.subTest(opcode=opcode, width=width, register=register):
                            if name is None:
                                self.assertNotIn("; GOT ", line)
                            else:
                                self.assertTrue(line.endswith("; GOT " + name), line)
                    self.assertEqual(observed, set(expected))

    def test_lea_ignores_segment_base_when_naming_import_addresses(self):
        address = 0x100001000
        for segment in (b"", b"\x64", b"\x65"):
            for address_prefix in (b"", b"\x67"):
                with self.subTest(segment=segment, address_prefix=address_prefix):
                    code = b""
                    for opcode in (b"\x48\x8d\x05", b"\x48\x8b\x05", b"\xff\x15", b"\xff\x25"):
                        instruction_bytes = segment + address_prefix + opcode
                        next_address = address + len(code) + len(instruction_bytes) + 4
                        code += instruction_bytes + struct.pack("<I", (SLOT - next_address) & 0xFFFFFFFF)
                    symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 0, 0x12, 0)]
                    module = bytearray(build_module(code=code + b"\xc3", symbols=symbols,
                                                   relocations=((SLOT, 1), (0x100000000 + SLOT, 3))))
                    struct.pack_into("<Q", module, 64 + 16, address)
                    summary = self.annotate(bytes(module))
                    listing = self.read(".asm").splitlines()
                    expected = IMPORT_NAME if address_prefix else SECOND_IMPORT_NAME
                    self.assertTrue(instruction(listing, r"lea[wlq]?").endswith("; GOT " + expected))
                    for mnemonic in (r"mov[wlq]?", r"callq?", r"jmpq?"):
                        line = instruction(listing, mnemonic)
                        if segment:
                            self.assertNotIn("; GOT ", line)
                        else:
                            self.assertTrue(line.endswith("; GOT " + expected), line)
                    self.assertIn("0 stubs" if segment else "1 stubs", summary)

    def test_none_relocation_does_not_annotate_a_stub_or_call(self):
        module = with_relocation(build_module(), 0x2280, 0, SLOT, 1, 0)
        summary = self.annotate(module)
        self.assertIn("0 imports, 1 exports, 0 tls, 0 stubs", summary)
        self.assertEqual(self.read(".imports.txt"), "")
        listing = self.read(".asm")
        self.assertNotIn("; GOT ", listing)
        self.assertNotIn("; -> ", listing)
        self.assertIn("; ===== export " + EXPORT_NAME, listing)

    def test_none_relocation_keeps_the_real_import_annotation(self):
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 0, 0x12, 0)]
        module = build_module(symbols=symbols, relocations=((SLOT, 1), (SLOT, 3)))
        module = with_relocation(module, 0x2280, 1, SLOT, 3, 0)
        self.annotate(module)
        self.assertEqual(self.read(".imports.txt"), "%#x %s %s\n" % (SLOT, symbol_name(IMPORT_NAME), IMPORT_NAME))
        listing = self.read(".asm").splitlines()
        self.assertTrue(instruction(listing, "jmp").endswith("; GOT " + IMPORT_NAME))
        self.assertTrue(instruction(listing, "call").endswith("; -> " + IMPORT_NAME))

    def test_tls_symbol_is_listed_but_not_an_address(self):
        symbols = DEFAULT_SYMBOLS + [(TLS_NAME, 1, 0x16, EXPORT_ADDRESS)]
        summary = self.annotate(build_module(symbols=symbols))
        self.assertIn("1 exports, 1 tls", summary)
        self.assertIn("tls+%#x %s %s\n" % (EXPORT_ADDRESS, symbol_name(TLS_NAME), TLS_NAME), self.read(".exports.txt"))
        self.assertNotIn("export " + TLS_NAME, self.read(".asm"))

    def test_private_symbols_are_not_reported_as_exports(self):
        for binding in (0, 1, 2, 10):
            for visibility in (0, 1, 2, 3):
                for kind in (2, 6):
                    with self.subTest(binding=binding, visibility=visibility, kind=kind):
                        symbols = [(EXPORT_NAME, 1, binding << 4 | kind, EXPORT_ADDRESS)]
                        module = bytearray(build_module(symbols=symbols, relocations=()))
                        module[0x2040 + 24 + 5] = visibility
                        summary = self.annotate(bytes(module))
                        visible = binding != 0 and visibility in (0, 3)
                        expected = []
                        if visible:
                            prefix = "tls+" if kind == 6 else ""
                            expected.append("%s%#x %s %s" % (prefix, EXPORT_ADDRESS, symbol_name(EXPORT_NAME), EXPORT_NAME))
                        self.assertEqual(self.read(".exports.txt").splitlines(), expected)
                        self.assertIn("%d exports, %d tls" % (visible and kind == 2, visible and kind == 6), summary)
                        self.assertEqual("; ===== export " + EXPORT_NAME in self.read(".asm"), visible and kind == 2)

    def test_private_alias_does_not_hide_a_public_export(self):
        for hash_kind in ("sysv", "gnu"):
            for visibility in (1, 2):
                with self.subTest(hash_kind=hash_kind, visibility=visibility):
                    symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
                    tags = DEFAULT_TAGS if hash_kind == "sysv" else (GNU_HASH,) + DEFAULT_TAGS[1:]
                    module = bytearray(build_module(symbols=symbols, tags=tags, kind=hash_kind))
                    module[0x2040 + 3 * 24 + 5] = visibility
                    summary = self.annotate(bytes(module))
                    self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)
                    self.assertEqual(self.read(".exports.txt").splitlines(),
                                     ["%#x %s %s" % (EXPORT_ADDRESS, symbol_name(EXPORT_NAME), EXPORT_NAME)])
                    self.assertIn("; ===== export " + EXPORT_NAME, self.read(".asm"))
                    self.assertNotIn("; ===== export " + SECOND_IMPORT_NAME, self.read(".asm"))
                    self.assertIn("; -> " + IMPORT_NAME, self.read(".asm"))

    def test_export_at_address_zero_is_kept(self):
        symbols = [(IMPORT_NAME, 0, 0x12, 0), (EXPORT_NAME, 1, 0x12, 0)]
        self.annotate(build_module(symbols=symbols))
        self.assertEqual("0x0 %s %s\n" % (symbol_name(EXPORT_NAME), EXPORT_NAME), self.read(".exports.txt"))

    def test_export_aliases_are_named_and_counted(self):
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
        for kind in ("sysv", "gnu"):
            with self.subTest(kind=kind):
                tags = DEFAULT_TAGS if kind == "sysv" else (GNU_HASH,) + DEFAULT_TAGS[1:]
                summary = self.annotate(build_module(symbols=symbols, tags=tags, kind=kind))
                self.assertIn("1 imports, 2 exports, 0 tls, 1 stubs", summary)
                expected = ["%#x %s %s" % (EXPORT_ADDRESS, symbol_name(name), name)
                            for name in (EXPORT_NAME, SECOND_IMPORT_NAME)]
                self.assertEqual(self.read(".exports.txt").splitlines(), expected)
                listing = self.read(".asm").splitlines()
                header = listing.index("; ===== export " + EXPORT_NAME)
                self.assertEqual(listing[header + 1], "; ===== export " + SECOND_IMPORT_NAME)
                self.assertEqual(listing[header + 2], instruction(listing, "ret"))

    def test_export_aliases_without_names_keep_each_nid(self):
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 1, 0x12, EXPORT_ADDRESS)]
        self.run_tool(build_module(symbols=symbols), "--no-names")
        for name in (EXPORT_NAME, SECOND_IMPORT_NAME):
            self.assertIn("%#x %s %s\n" % (EXPORT_ADDRESS, symbol_name(name), nid(name)), self.read(".exports.txt"))
            self.assertIn("; ===== export " + nid(name), self.read(".asm"))

    def test_tls_aliases_share_an_offset_without_becoming_code_labels(self):
        symbols = DEFAULT_SYMBOLS + [(TLS_NAME, 1, 0x16, EXPORT_ADDRESS), (SECOND_IMPORT_NAME, 1, 0x16, EXPORT_ADDRESS)]
        summary = self.annotate(build_module(symbols=symbols))
        self.assertIn("1 exports, 2 tls", summary)
        expected = ["%#x %s %s" % (EXPORT_ADDRESS, symbol_name(EXPORT_NAME), EXPORT_NAME)]
        expected += ["tls+%#x %s %s" % (EXPORT_ADDRESS, symbol_name(name), name)
                     for name in (TLS_NAME, SECOND_IMPORT_NAME)]
        self.assertEqual(self.read(".exports.txt").splitlines(), expected)
        for name in (TLS_NAME, SECOND_IMPORT_NAME):
            self.assertNotIn("export " + name, self.read(".asm"))

    def test_export_aliases_at_zero_are_sorted_before_other_addresses(self):
        symbols = DEFAULT_SYMBOLS + [(SECOND_IMPORT_NAME, 1, 0x12, 0), (TLS_NAME, 1, 0x12, 0)]
        summary = self.annotate(build_module(symbols=symbols))
        self.assertIn("1 imports, 3 exports, 0 tls", summary)
        expected = ["0x0 %s %s" % (symbol_name(name), name) for name in (SECOND_IMPORT_NAME, TLS_NAME)]
        expected.append("%#x %s %s" % (EXPORT_ADDRESS, symbol_name(EXPORT_NAME), EXPORT_NAME))
        self.assertEqual(self.read(".exports.txt").splitlines(), expected)

    def test_every_executable_segment_is_disassembled(self):
        self.annotate(build_module(extra_code=b"\xc3"))
        listing = self.read(".asm").splitlines()
        first, second = listing.index("; ===== segment 0x1000"), listing.index("; ===== segment 0x3000")
        self.assertLess(first, second)
        self.assertTrue(any(re.match(r"^\s*3000:\s+retq?\b", line) for line in listing[second:]))

    def test_empty_executable_segments_do_not_abort_other_disassembly(self):
        for memory_size in (0, 0x1000):
            for address in (0, 0x3000):
                with self.subTest(memory_size=memory_size, address=address):
                    module = bytearray(build_module(extra_code=b""))
                    struct.pack_into("<Q", module, 64 + 3 * 56 + 16, address)
                    struct.pack_into("<Q", module, 64 + 3 * 56 + 40, memory_size)
                    if address == 0:
                        module[64:64 + 4 * 56] = module[64 + 3 * 56:64 + 4 * 56] + module[64:64 + 3 * 56]
                    summary = self.annotate(bytes(module))
                    self.assertIn("1 imports, 1 exports, 0 tls, 1 stubs", summary)
                    listing = self.read(".asm")
                    self.assertEqual(listing.count("; ===== segment"), 1)
                    self.assertIn("; ===== segment 0x1000", listing)
                    self.assertIn("; -> " + IMPORT_NAME, listing)
                    self.assertIn("; ===== export " + EXPORT_NAME, listing)

    def test_only_empty_executable_segments_fail_before_writing_reports(self):
        self.assert_fails(build_module(code=b"", extra_code=b"", symbols=[DEFAULT_SYMBOLS[0]]),
                          "no executable PT_LOAD segment with file-backed data")
        for suffix in (".asm", ".imports.txt", ".exports.txt"):
            self.assertFalse((self.root / ("out" + suffix)).exists())

    def test_nonempty_executable_segment_past_end_of_file_is_still_rejected(self):
        module = bytearray(build_module(extra_code=b"\xc3"))
        struct.pack_into("<Q", module, 64 + 3 * 56 + 32, 2)
        self.assert_fails(bytes(module), "extends past the end of the file")

    def test_zero_run_preserves_instructions_and_export_label(self):
        code = b"\x90" + bytes(16) + b"\xc3"
        address = CODE_ADDRESS + 9
        symbols = [(EXPORT_NAME, 1, 0x12, address)]
        self.annotate(build_module(code=code, symbols=symbols, relocations=()))
        listing = self.read(".asm").splitlines()
        addresses = [int(match.group(1), 16) for line in listing
                     if (match := annotate_module.LINE_ADDRESS.match(line))]
        self.assertEqual(addresses, [CODE_ADDRESS] + list(range(CODE_ADDRESS + 1, CODE_ADDRESS + 17, 2)) + [CODE_ADDRESS + 17])
        header = listing.index("; ===== export " + EXPORT_NAME)
        self.assertRegex(listing[header + 1], r"^\s*1009:\s+add\s")
        self.assertIn("%#x %s %s\n" % (address, symbol_name(EXPORT_NAME), EXPORT_NAME), self.read(".exports.txt"))

    def test_all_zero_executable_segment_is_disassembled(self):
        symbols = [(EXPORT_NAME, 1, 0x12, 0x3008)]
        self.annotate(build_module(code=b"\xc3", extra_code=bytes(16), symbols=symbols, relocations=()))
        listing = self.read(".asm").splitlines()
        addresses = [int(match.group(1), 16) for line in listing
                     if (match := annotate_module.LINE_ADDRESS.match(line))]
        self.assertEqual(addresses, [CODE_ADDRESS] + list(range(0x3000, 0x3010, 2)))
        header = listing.index("; ===== export " + EXPORT_NAME)
        self.assertRegex(listing[header + 1], r"^\s*3008:\s+add\s")

    def test_missing_hash_fails(self):
        self.assert_fails(build_module(tags=(5, 6, 10, 11, 23, 2, 20)), "neither DT_HASH nor DT_GNU_HASH")

    def test_missing_symtab_fails(self):
        self.assert_fails(build_module(tags=(4, 5, 10, 11, 23, 2, 20)), "DT_SYMTAB")

    def test_missing_strsz_fails(self):
        self.assert_fails(build_module(tags=(4, 5, 6, 11, 23, 2, 20)), "DT_STRSZ")

    def test_missing_pltrelsz_fails(self):
        self.assert_fails(build_module(tags=(4, 5, 6, 10, 11, 23, 20)), "DT_PLTRELSZ")

    def test_missing_relasz_fails(self):
        self.assert_fails(build_module(tags=(4, 5, 6, 10, 11, 7)), "DT_RELASZ")

    def test_pltrel_must_be_rela(self):
        self.assert_fails(build_module(values={20: 17}), "DT_PLTREL is not DT_RELA")

    def test_dt_rel_is_rejected(self):
        self.assert_fails(build_module(tags=DEFAULT_TAGS + (17,)), "DT_REL relocations are not supported")

    def test_relaent_must_be_24(self):
        self.assert_fails(build_module(tags=DEFAULT_TAGS + (9,), values={9: 16}), "DT_RELAENT")

    def test_name_offset_past_strsz_fails(self):
        self.assert_fails(build_module(values={10: len(symbol_name(IMPORT_NAME)) + 2}), "symbol 2 has a name offset")

    def test_strsz_past_the_end_of_the_file_fails(self):
        self.assert_fails(build_module(values={10: 0x100000}), "string table of DT_STRSZ 0x100000 extends past the end of the file")

    def test_name_unterminated_within_strsz_fails(self):
        self.assert_fails(build_module(values={10: 2}), "unterminated within DT_STRSZ")

    def test_relocation_size_not_a_multiple_of_24_fails(self):
        self.assert_fails(build_module(values={2: 25}), "not a multiple of 24")

    def test_no_executable_segment_fails(self):
        self.assert_fails(build_module(code_flags=6), "no executable PT_LOAD segment")

    def test_wrong_machine_fails(self):
        self.assert_fails(build_module(machine=0xB7), "not an x86-64 ELF")

    def test_invalid_gnu_hash_bloom_filter_size_fails(self):
        for bloom_count in (0, 3, 1025):
            with self.subTest(bloom_count=bloom_count):
                module = build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), kind="gnu", bloom_count=bloom_count)
                self.assert_fails(module, "GNU hash Bloom filter count %d is not a power of two" % bloom_count)


class InputProtectionTests(unittest.TestCase):
    def test_cli_rejects_alias_without_success_or_partial_reports(self):
        if annotate_module.gnu_objdump() is None:
            self.skipTest("GNU binutils objdump (objdump or gobjdump) is required to run this test")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "report.exports.txt"
            original = build_module()
            module.write_bytes(original)
            result = subprocess.run([sys.executable, annotate_module.__file__, str(module), "--out", str(root / "report"), "--no-names"],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("separate from the input", result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")
            self.assertEqual(module.read_bytes(), original)
            self.assertFalse((root / "report.imports.txt").exists())
            self.assertFalse((root / "report.asm").exists())

    def test_cli_rejects_invalid_gnu_bloom_size_without_reports(self):
        if annotate_module.gnu_objdump() is None:
            self.skipTest("GNU binutils objdump (objdump or gobjdump) is required to run this test")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "invalid.prx"
            invalid = build_module(tags=(GNU_HASH, 5, 6, 10, 11, 23, 2, 20), kind="gnu", bloom_count=3)
            module.write_bytes(invalid)
            result = subprocess.run([sys.executable, annotate_module.__file__, str(module), "--out", str(root / "out"), "--no-names"],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("GNU hash Bloom filter count 3 is not a power of two", result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")
            self.assertFalse((root / "out.imports.txt").exists())
            self.assertFalse((root / "out.exports.txt").exists())
            self.assertFalse((root / "out.asm").exists())

    def test_all_report_outputs_are_checked_before_any_write(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for suffix in (".imports.txt", ".exports.txt", ".asm"):
                with self.subTest(suffix=suffix):
                    prefix = root / suffix[1:].replace(".", "_")
                    module = Path(str(prefix) + suffix)
                    original = build_module()
                    module.write_bytes(original)
                    with self.assertRaisesRegex(annotate_module.ModuleError, "separate from the input"):
                        annotate_module.annotate(str(module), str(prefix), annotate_module.Namer({}))
                    self.assertEqual(module.read_bytes(), original)
                    for other in (".imports.txt", ".exports.txt", ".asm"):
                        if other != suffix:
                            self.assertFalse(Path(str(prefix) + other).exists())

    def test_directory_report_destination_preserves_earlier_report(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            module.write_bytes(build_module())
            (root / "report.asm").mkdir()
            first = root / "report.imports.txt"
            first.write_bytes(b"previous report")
            with mock.patch.object(annotate_module, "disassemble", return_value=[]):
                with self.assertRaisesRegex(annotate_module.ModuleError, "output must be a file"):
                    annotate_module.annotate(str(module), str(root / "report"), annotate_module.Namer({}))
            self.assertEqual(first.read_bytes(), b"previous report")
            self.assertFalse((root / "report.exports.txt").exists())

    def test_hardlinked_outputs_preserve_the_input_and_existing_reports(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            original = build_module()
            module.write_bytes(original)
            prefix = root / "report"
            first = root / "report.imports.txt"
            first.write_bytes(b"previous report")
            os.link(module, root / "report.asm")
            with self.assertRaisesRegex(annotate_module.ModuleError, "separate from the input"):
                annotate_module.annotate(str(module), str(prefix), annotate_module.Namer({}))
            self.assertEqual(module.read_bytes(), original)
            self.assertEqual(first.read_bytes(), b"previous report")
            self.assertFalse((root / "report.exports.txt").exists())

    def test_symlinked_output_is_rejected_where_available(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            original = build_module()
            module.write_bytes(original)
            output = root / "report.asm"
            try:
                output.symlink_to(module)
            except OSError as error:
                if os.name == "nt" and getattr(error, "winerror", None) == 1314:
                    self.skipTest("Windows symbolic-link privileges unavailable")
                raise
            with self.assertRaisesRegex(annotate_module.ModuleError, "separate from the input"):
                annotate_module.annotate(str(module), str(root / "report"), annotate_module.Namer({}))
            self.assertEqual(module.read_bytes(), original)


class OutputProtectionTests(unittest.TestCase):
    def test_windows_readlink_target_prefixes(self):
        targets = (("\\\\?\\C:\\reports\\exports.txt", "C:\\reports\\exports.txt"),
                   ("\\\\?\\UNC\\server\\reports\\exports.txt", "\\\\server\\reports\\exports.txt"),
                   ("report.exports.txt", "report.exports.txt"))
        for target, expected in targets:
            with self.subTest(target=target), mock.patch.object(os, "name", "nt"):
                self.assertEqual(annotate_module.link_target(target), expected)
            with self.subTest(posix_target=target), mock.patch.object(os, "name", "posix"):
                self.assertEqual(annotate_module.link_target(target), target)

    def test_dangling_report_aliases_with_nonfollowing_resolve(self):
        for shape in ("relative", "absolute", "chained", "unrelated"):
            with self.subTest(shape=shape), tempfile.TemporaryDirectory() as directory:
                root = Path(directory).resolve()
                module = root / "input.prx"
                original = build_module()
                module.write_bytes(original)
                imports = root / "report.imports.txt"
                exports = root / "report.exports.txt"
                assembly = root / "report.asm"
                assembly.write_bytes(b"previous disassembly")
                target = root / "unrelated.txt" if shape == "unrelated" else exports
                links = {imports: str(target) if shape == "absolute" else target.name}
                if shape == "chained":
                    links = {imports: "intermediate", root / "intermediate": exports.name}
                resolve = Path.resolve
                is_symlink = Path.is_symlink
                readlink = os.readlink
                def nonfollowing_resolve(path, *args, **kwargs):
                    return path.absolute() if path in links else resolve(path, *args, **kwargs)
                def simulated_symlink(path):
                    return path in links or is_symlink(path)
                def simulated_readlink(path):
                    return links[path] if path in links else readlink(path)
                with mock.patch.object(Path, "resolve", nonfollowing_resolve), \
                     mock.patch.object(Path, "is_symlink", simulated_symlink), \
                     mock.patch.object(os, "readlink", simulated_readlink):
                    if shape == "unrelated":
                        self.assertFalse(annotate_module.same_file(imports, exports))
                    else:
                        with self.assertRaisesRegex(annotate_module.ModuleError, "outputs must name different files"):
                            annotate_module.annotate(str(module), str(root / "report"), annotate_module.Namer({}))
                self.assertEqual(module.read_bytes(), original)
                self.assertEqual(assembly.read_bytes(), b"previous disassembly")
                self.assertFalse(exports.exists())

    def test_hardlinked_reports_are_rejected_before_any_write(self):
        suffixes = (".imports.txt", ".exports.txt", ".asm")
        for left, right in ((0, 1), (0, 2), (1, 2)):
            with self.subTest(left=suffixes[left], right=suffixes[right]), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                module = root / "input.prx"
                original = build_module()
                module.write_bytes(original)
                outputs = [root / ("report" + suffix) for suffix in suffixes]
                outputs[left].write_bytes(b"previous linked reports")
                os.link(outputs[left], outputs[right])
                outputs[3 - left - right].write_bytes(b"previous independent report")
                previous = [path.read_bytes() for path in outputs]
                with self.assertRaisesRegex(annotate_module.ModuleError, "outputs must name different files"):
                    annotate_module.annotate(str(module), str(root / "report"), annotate_module.Namer({}))
                self.assertEqual(module.read_bytes(), original)
                self.assertEqual([path.read_bytes() for path in outputs], previous)

    def test_dangling_symlinked_reports_are_rejected_before_any_write(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            original = build_module()
            module.write_bytes(original)
            imports = root / "report.imports.txt"
            exports = root / "report.exports.txt"
            try:
                imports.symlink_to(exports)
            except OSError as error:
                if os.name == "nt" and getattr(error, "winerror", None) == 1314:
                    self.skipTest("Windows symbolic-link privileges unavailable")
                raise
            assembly = root / "report.asm"
            assembly.write_bytes(b"previous disassembly")
            with self.assertRaisesRegex(annotate_module.ModuleError, "outputs must name different files"):
                annotate_module.annotate(str(module), str(root / "report"), annotate_module.Namer({}))
            self.assertEqual(module.read_bytes(), original)
            self.assertTrue(imports.is_symlink())
            self.assertFalse(exports.exists())
            self.assertEqual(assembly.read_bytes(), b"previous disassembly")

    def test_cli_rejects_report_alias_without_success_output(self):
        if annotate_module.gnu_objdump() is None:
            self.skipTest("GNU objdump unavailable")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            original = build_module()
            module.write_bytes(original)
            imports = root / "report.imports.txt"
            imports.write_bytes(b"previous reports")
            exports = root / "report.exports.txt"
            os.link(imports, exports)
            result = subprocess.run([sys.executable, annotate_module.__file__, str(module), "--out", str(root / "report"), "--no-names"],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("outputs must name different files", result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")
            self.assertEqual(module.read_bytes(), original)
            self.assertEqual(imports.read_bytes(), b"previous reports")
            self.assertEqual(exports.read_bytes(), b"previous reports")
            self.assertFalse((root / "report.asm").exists())


class PathResolutionTests(unittest.TestCase):
    def test_resolution_errors_are_controlled_before_writing(self):
        for failure in (RuntimeError("Symlink loop"), OSError("Too many symbolic links")):
            with self.subTest(failure=type(failure).__name__), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                module = root / "input.prx"
                original = build_module()
                module.write_bytes(original)
                report = root / "report.imports.txt"
                report.write_bytes(b"previous report")
                with mock.patch.object(Path, "resolve", side_effect=failure), \
                     mock.patch.object(annotate_module, "gnu_objdump", return_value="objdump"), \
                     contextlib.redirect_stderr(io.StringIO()) as errors:
                    with self.assertRaises(SystemExit) as stopped:
                        annotate_module.main([str(module), "--out", str(root / "report"), "--no-names"])
                self.assertIn("cannot resolve annotation path", str(stopped.exception))
                self.assertNotIn("Traceback", errors.getvalue())
                self.assertEqual(module.read_bytes(), original)
                self.assertEqual(report.read_bytes(), b"previous report")
                self.assertFalse((root / "report.exports.txt").exists())
                self.assertFalse((root / "report.asm").exists())

    def test_looping_report_cli_preserves_existing_files(self):
        if annotate_module.gnu_objdump() is None:
            self.skipTest("GNU objdump unavailable")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            module = root / "input.prx"
            original = build_module()
            module.write_bytes(original)
            report = root / "report.imports.txt"
            report.write_bytes(b"previous report")
            loop = root / "report.asm"
            try:
                loop.symlink_to("loopB")
                (root / "loopB").symlink_to(loop.name)
            except OSError as error:
                if os.name == "nt" and getattr(error, "winerror", None) == 1314:
                    self.skipTest("Windows symbolic-link privileges unavailable")
                raise
            result = subprocess.run([sys.executable, annotate_module.__file__, str(module), "--out", str(root / "report"), "--no-names"],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(str(loop), result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")
            self.assertEqual(module.read_bytes(), original)
            self.assertEqual(report.read_bytes(), b"previous report")
            self.assertFalse((root / "report.exports.txt").exists())
            self.assertTrue(loop.is_symlink())


class ReferencedAddressTests(unittest.TestCase):
    def test_referenced_address_is_none_without_a_reference(self):
        import annotate_module
        self.assertIsNone(annotate_module.referenced_address("    nop"))
        self.assertIsNone(annotate_module.referenced_address("    mov %fs:0x28, %rax"))


class LineNoteTests(unittest.TestCase):
    def test_line_note_is_empty_for_plain_instructions(self):
        import annotate_module
        class Namer:
            def resolve(self, value):
                raise AssertionError("not expected for a plain instruction")
        self.assertEqual(annotate_module.line_note("    nop", {}, {}, Namer()), "")

    def test_line_note_names_a_branch_to_a_stub_and_a_got_reference(self):
        import annotate_module
        class Namer:
            def resolve(self, value):
                return value.upper()
        self.assertEqual(annotate_module.line_note("  10:\tcallq  0x30", {}, {0x30: "TBL"}, Namer()), "   ; -> TBL")
        self.assertEqual(annotate_module.line_note("  10:\tcallq  0x31", {}, {0x30: "TBL"}, Namer()), "")
        self.assertEqual(annotate_module.line_note("  10:\tmov    0x2(%rip),%rax        # 0x20", {0x20: "tbl"}, {}, Namer()),
                         "   ; GOT TBL")
class FakeNamer:
    def resolve(self, name):
        return name.upper()


class ListingHelperTests(unittest.TestCase):
    def test_entry_fallback_requires_a_matching_listing_address_and_preserves_existing_names(self):
        targets = {}
        listing = ["  1000:\tjmp 0x1005", "  1005:\tret"]
        annotate_module.name_entry_branch(listing, targets, 0x1005)
        self.assertEqual(targets, {0x1005: "elf_entry"})
        targets = {0x1005: EXPORT_NAME}
        annotate_module.name_entry_branch(listing, targets, 0x1005)
        self.assertEqual(targets, {0x1005: EXPORT_NAME})
        targets = {}
        annotate_module.name_entry_branch(["  1000:\tjmp 0x1005"], targets, 0x1005)
        self.assertEqual(targets, {})

    def test_export_lines_lists_exports_then_thread_local_offsets(self):
        self.assertEqual(annotate_module.export_lines({0x10: ["a"]}, {0x4: ["tl"]}, FakeNamer()),
                         ["0x10 a A", "tls+0x4 tl TL"])

    def test_write_lines_terminates_each_line_with_lf(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "out.txt"
            annotate_module.write_lines(path, ["a", "b"])
            self.assertEqual(path.read_bytes(), b"a\nb\n")

    def test_annotate_listing_adds_a_header_before_each_export(self):
        listing = ["  10:\tnop", "  14:\tnop"]
        self.assertEqual(annotate_module.annotate_listing(listing, {}, {0x10: ["a"]}, {}, FakeNamer()),
                         ["", "; ===== export A", "  10:\tnop", "  14:\tnop"])

    def test_find_stubs_maps_a_jump_through_a_known_slot_to_its_name(self):
        listing = ["  30:\tjmpq   *0x2(%rip)        # 0x20", "  34:\tnop"]
        self.assertEqual(annotate_module.find_stubs(listing, {0x20: "tbl"}, FakeNamer()), {0x30: "TBL"})
        self.assertEqual(annotate_module.find_stubs(listing, {}, FakeNamer()), {})
class ArgumentAndPathTests(unittest.TestCase):
    def test_parse_arguments_defaults_to_the_disassembly_outputs(self):
        args = annotate_module.parse_arguments(["lib.prx"])
        self.assertEqual(args.module, "lib.prx")
        self.assertIsNone(args.out)
        self.assertIsNone(args.db)
        self.assertFalse(args.no_names)
        self.assertFalse(args.symbols_json)

    def test_parse_arguments_refuses_an_offline_mode_with_out(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            annotate_module.parse_arguments(["lib.prx", "--symbols-json", "--out", "x"])

    def test_parse_arguments_refuses_no_names_with_db(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
            annotate_module.parse_arguments(["lib.prx", "--no-names", "--db", "db.csv"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("--no-names cannot be combined with --db", errors.getvalue())

    def test_resolved_path_follows_a_link_and_accepts_a_missing_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / "real.prx"
            target.write_bytes(b"x")
            self.assertEqual(annotate_module.resolved_path(target), target.resolve())
            link = root / "link.prx"
            try:
                os.symlink(target, link)
            except OSError:
                self.skipTest("symbolic links are not available")
            self.assertEqual(annotate_module.resolved_path(link), target.resolve())
            missing = root / "missing.prx"
            self.assertEqual(annotate_module.resolved_path(missing), missing.resolve())


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "module.prx"
            path.write_bytes(build_module())
            for mode in ("--symbols-json", "--symbols-ghidra"):
                with self.subTest(mode=mode):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, annotate_module.__file__, str(path), "--no-names", mode],
                                                stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_closed_output_pipe_keeps_the_annotate_summary_status(self):
        with tempfile.TemporaryDirectory() as temporary:
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            stream = os.fdopen(write_fd, "w", encoding="utf-8")
            errors = io.StringIO()
            try:
                with mock.patch.object(annotate_module, "gnu_objdump", return_value="objdump"), \
                        mock.patch.object(annotate_module, "annotate", return_value="1 imports, 0 exports"), \
                        mock.patch.object(sys, "stdout", stream), mock.patch.object(sys, "stderr", errors):
                    code = annotate_module.main([str(Path(temporary) / "module.prx"), "--no-names"])
                stream.close()
                self.assertEqual(code, 0)
                self.assertEqual(errors.getvalue(), "")
            finally:
                if not stream.closed:
                    try:
                        stream.close()
                    except OSError:
                        pass

    def test_write_stdout_ignores_absent_stdout(self):
        original = annotate_module.sys.stdout
        try:
            annotate_module.sys.stdout = None
            annotate_module.write_stdout("output")
        finally:
            annotate_module.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = annotate_module.sys.stdout
        try:
            broken = BrokenPipe()
            annotate_module.sys.stdout = broken
            with mock.patch.object(annotate_module.os, "open", side_effect=OSError(24, "too many open files")):
                annotate_module.write_stdout("output")
            self.assertIsNot(annotate_module.sys.stdout, broken)
            annotate_module.sys.stdout.flush()
        finally:
            annotate_module.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = annotate_module.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            annotate_module.sys.stdout = broken
            with mock.patch.object(annotate_module.os, "open", return_value=devnull), \
                    mock.patch.object(annotate_module.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                annotate_module.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(annotate_module.sys.stdout, broken)
            annotate_module.sys.stdout.flush()
        finally:
            annotate_module.sys.stdout = original


if __name__ == "__main__":
    unittest.main(defaultTest=os.environ.get("ANNOTATE_MODULE_TEST"))
