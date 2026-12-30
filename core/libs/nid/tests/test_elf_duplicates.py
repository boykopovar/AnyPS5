import base64
import hashlib
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from test_symbol_versions import (
    IMPORTS,
    NID_NAME,
    PATCHER,
    SHN_UNDEF,
    SHOFF,
    SHT_DYNSYM,
    SHT_GNU_VERSYM,
    STT_FUNC,
    VERSYM_OFFSET,
    build_image,
    patch,
    read_dynsym,
    sections,
)

STT_OBJECT = 1


def nid(name):
    digest = hashlib.sha1(name.encode() + bytes.fromhex("518d64a635ded8c1e6b039b1c3e55230")).digest()
    return base64.b64encode(digest[:8][::-1]).decode().rstrip("=").replace("/", "-")


def image(names, addresses=None, types=None, imports=None, versions=None):
    if addresses is None:
        addresses = [0x1200 + index * 0x20 for index in range(len(names))]
    if types is None:
        types = [STT_FUNC] * len(names)
    if imports is None:
        imports = IMPORTS
    entries = [(None, 0, SHN_UNDEF, 0, 0)]
    entries += [(name, 1, SHN_UNDEF, 0, 0) for name in imports]
    entries += [(name, 1, 9, sym_type, address) for name, sym_type, address in zip(names, types, addresses)]
    data = bytearray(build_image(entries, False))
    if versions is not None:
        for index, version in enumerate(versions):
            struct.pack_into("<H", data, VERSYM_OFFSET + index * 2, version)
        struct.pack_into("<IIQQQQIIQQ", data, SHOFF + 4 * 64, 0, SHT_GNU_VERSYM, 2, 0,
                         VERSYM_OFFSET, len(entries) * 2, 1, 0, 2, 2)
        struct.pack_into("<H", data, 0x3C, 5)
    return bytes(data)


def read_symbols(data):
    headers = sections(data)
    dynsym = next(section for section in headers if section[1] == SHT_DYNSYM)
    strings = headers[dynsym[6]]
    versym = next((section for section in headers if section[1] == SHT_GNU_VERSYM), None)
    entries = []
    for index in range(dynsym[5] // 24):
        name_offset, info, _, shndx, value, size = struct.unpack_from("<IBBHQQ", data, dynsym[4] + index * 24)
        name = None
        if name_offset:
            end = data.index(0, strings[4] + name_offset)
            name = data[strings[4] + name_offset:end].decode("utf-8")
        version = struct.unpack_from("<H", data, versym[4] + index * 2)[0] if versym is not None else None
        entries.append((name, info & 0xF, shndx, value, size, version))
    return entries


@unittest.skipUnless(PATCHER is not None and PATCHER.is_file(), "nid_patcher executable required")
class ElfDuplicateTests(unittest.TestCase):
    def test_exports_patched_to_one_name_are_rejected(self):
        cases = (
            ["sceAlphaComputeLength", "sceAlphaComputeLength_nid_disambig1", "sceBetaCopyString"],
            ["sceAlphaComputeLength_nid_postfix", "sceAlphaComputeLength_nid_disambig12", "sceBetaCopyString"],
            ["sceBetaCopyString", "sceAlphaComputeLength_nid_no_patch", "sceAlphaComputeLength_nid_no_patch_nid_no_patch_cut"],
        )
        for names in cases:
            with self.subTest(names=names):
                before = image(names)
                result, after = patch(PATCHER, before, "duplicates.so")
                self.assertEqual(result.returncode, 2, (result.returncode, result.stderr))
                self.assertIn(b"duplicate patched export name", result.stderr)
                self.assertEqual(after, before)

    def test_aliases_of_one_address_are_patched(self):
        names = ["sceAlphaComputeLength", "sceAlphaComputeLength_nid_postfix", "sceAlphaComputeLength_nid_no_patch_cut", "sceBetaCopyString"]
        result, after = patch(PATCHER, image(names, [0x1200, 0x1200, 0x1200, 0x1220]), "aliases.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        patched = [(entry[0], entry[2]) for entry in read_dynsym(after) if entry[1] == 9]
        self.assertEqual(sorted(name for name, address in patched if address == 0x1200),
                         sorted(["sceAlphaComputeLength", "sceAlphaComputeLength", nid("sceAlphaComputeLength")]))
        self.assertEqual([name for name, address in patched if address == 0x1220], [nid("sceBetaCopyString")])
        self.assertTrue(NID_NAME.match(nid("sceAlphaComputeLength")))

    def test_aliases_of_different_addresses_are_rejected(self):
        names = ["sceAlphaComputeLength", "sceAlphaComputeLength_nid_postfix", "sceAlphaComputeLength_nid_no_patch_cut"]
        before = image(names, [0x1200, 0x1200, 0x1220])
        result, after = patch(PATCHER, before, "aliases.so")
        self.assertEqual(result.returncode, 2, (result.returncode, result.stderr))
        self.assertIn(b"duplicate patched export name: sceAlphaComputeLength", result.stderr)
        self.assertEqual(after, before)

    def test_crlf_preserve_export_list_keeps_named_export(self):
        with tempfile.TemporaryDirectory(prefix="anyps5-nid-crlf-") as directory:
            path = Path(directory) / "exports.so"
            listing = Path(directory) / "preserve.txt"
            path.write_bytes(image(["sceAlphaComputeLength", "sceBetaCopyString"]))
            listing.write_bytes(b"sceAlphaComputeLength\r\n")
            result = subprocess.run([PATCHER, "libTest", "--preserve-export-list", str(listing), str(path)], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            patched = [entry[0] for entry in read_dynsym(path.read_bytes()) if entry[1] == 9]
            self.assertIn("sceAlphaComputeLength", patched)
            self.assertIn(nid("sceBetaCopyString"), patched)

    def test_distinct_exports_are_still_patched(self):
        names = ["sceAlphaComputeLength_nid_disambig1", "sceBetaCopyString_nid_postfix", "sceGammaKeep_nid_no_patch_cut"]
        result, after = patch(PATCHER, image(names), "distinct.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        patched = [entry[0] for entry in read_dynsym(after) if entry[1] == 9]
        self.assertEqual(len(patched), 3)
        self.assertEqual(len(set(patched)), 3)
        self.assertIn("sceGammaKeep", patched)

    def test_data_exports_keep_object_type_and_reject_function_collisions(self):
        before = image(["sceGlobalState", "sceBetaCopyString"], [0x2000, 0x1200], [STT_OBJECT, STT_FUNC])
        result, after = patch(PATCHER, before, "data-exports.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        defined = {entry[3]: entry for entry in read_symbols(after) if entry[2] == 9}
        self.assertEqual(defined[0x2000][:5], (nid("sceGlobalState"), STT_OBJECT, 9, 0x2000, 0x10))
        self.assertEqual(defined[0x1200][:5], (nid("sceBetaCopyString"), STT_FUNC, 9, 0x1200, 0x10))

        colliding = image(
            ["sceAlphaComputeLength", "sceAlphaComputeLength_nid_disambig1"],
            [0x2000, 0x1200],
            [STT_OBJECT, STT_FUNC],
        )
        rejected, untouched = patch(PATCHER, colliding, "data-func-collision.so")
        self.assertEqual(rejected.returncode, 2, (rejected.returncode, rejected.stderr))
        self.assertIn(b"duplicate patched export name", rejected.stderr)
        self.assertEqual(untouched, colliding)

    def test_postfix_sibling_and_sdl_exclusions_preserve_plain_exports(self):
        names = [
            "sceAlphaComputeLength",
            "sceAlphaComputeLength_nid_postfix",
            "SDL_Init",
            "sceCustomHelper_nid_no_patch",
        ]
        addresses = [0x1200, 0x1220, 0x1240, 0x1260]
        result, after = patch(PATCHER, image(names, addresses), "wrapped-exports.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        by_address = {entry[3]: entry[0] for entry in read_symbols(after) if entry[2] == 9}
        self.assertEqual(by_address[0x1200], "sceAlphaComputeLength")
        self.assertEqual(by_address[0x1220], nid("sceAlphaComputeLength"))
        self.assertEqual(by_address[0x1240], "SDL_Init")
        self.assertEqual(by_address[0x1260], "sceCustomHelper_nid_no_patch")

    def test_library_versym_patches_only_unversioned_sce_imports(self):
        before = image(
            ["sceBetaCopyString"],
            [0x1200],
            imports=["sceUnversionedCall", "sceVersionedHostCall"],
            versions=[0, 1, 2, 1],
        )
        result, after = patch(PATCHER, before, "versioned-imports.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        parsed = read_symbols(after)
        self.assertEqual((parsed[1][0], parsed[1][2], parsed[1][5]), (nid("sceUnversionedCall"), SHN_UNDEF, 1))
        self.assertEqual((parsed[2][0], parsed[2][2], parsed[2][5]), ("sceVersionedHostCall", SHN_UNDEF, 2))
        self.assertEqual((parsed[3][0], parsed[3][2], parsed[3][5]), (nid("sceBetaCopyString"), 9, 1))

    def test_executable_only_sce_resets_versym_only_for_patched_imports(self):
        before = image(
            ["sceBetaCopyString"],
            [0x1200],
            imports=["sceVersionedGuestCall", "hostPrintf"],
            versions=[0, 2, 2, 1],
        )
        with tempfile.TemporaryDirectory(prefix="anyps5-exec-versym-") as directory:
            path = Path(directory) / "guest.elf"
            path.write_bytes(before)
            result = subprocess.run([PATCHER, "--exec", "--only-sce", str(path)], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            parsed = read_symbols(path.read_bytes())
        self.assertEqual((parsed[1][0], parsed[1][2], parsed[1][5]), (nid("sceVersionedGuestCall"), SHN_UNDEF, 1))
        self.assertEqual((parsed[2][0], parsed[2][2], parsed[2][5]), ("hostPrintf", SHN_UNDEF, 2))
        self.assertEqual((parsed[3][0], parsed[3][2], parsed[3][5]), ("sceBetaCopyString", 9, 1))


if __name__ == "__main__":
    unittest.main()
