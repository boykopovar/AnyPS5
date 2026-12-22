import struct
import sys
import unittest
from pathlib import Path

from test_symbol_versions import build_image, symbols, patch, DYNSTR_OFFSET, HASH_OFFSET, SHOFF, PATCHER


@unittest.skipUnless(PATCHER is not None and PATCHER.is_file(), "nid_patcher executable required")
class ElfLayoutTests(unittest.TestCase):
    def test_declared_layout_must_match_supported_tables(self):
        changes = ((5, "B", 2), (0x3a, "H", 32),
                   (SHOFF + 64 + 56, "Q", 8),
                   (SHOFF + 64 + 32, "Q", len(symbols(False)) * 24 + 1),
                   (SHOFF + 128 + 4, "I", 1))
        for offset, kind, value in changes:
            with self.subTest(offset=offset, value=value):
                image = build_image(symbols(False), False)
                struct.pack_into("<" + kind, image, offset, value)
                self.reject(image)

    def test_table_ranges_and_links_are_checked(self):
        changes = ((0x28, "Q", 0x10000),
                   (SHOFF + 64 + 24, "Q", 0xff0),
                   (SHOFF + 64 + 40, "I", 100),
                   (SHOFF + 128 + 24, "Q", 0xff0),
                   (SHOFF + 128 + 32, "Q", 0xffffffffffffffff))
        for offset, kind, value in changes:
            with self.subTest(offset=offset, value=value):
                image = build_image(symbols(False), False)
                struct.pack_into("<" + kind, image, offset, value)
                self.reject(image)

    def test_dynamic_section_layout_is_checked(self):
        for size, entry_size in ((16, 0), (16, 8), (16, 24), (17, 16)):
            with self.subTest(size=size, entry_size=entry_size):
                image = build_image(symbols(False), False)
                struct.pack_into("<H", image, 0x3c, 5)
                struct.pack_into("<IIQQQQIIQQ", image, SHOFF + 4 * 64,
                                 0, 6, 2, 0, 0x680, size, 2, 0, 8, entry_size)
                self.reject(image)

    def test_valid_dynamic_section_layout_still_patches(self):
        image = build_image(symbols(False), False)
        struct.pack_into("<H", image, 0x3c, 5)
        struct.pack_into("<IIQQQQIIQQ", image, SHOFF + 4 * 64,
                         0, 6, 2, 0, 0x680, 16, 2, 0, 8, 16)
        result, after = patch(PATCHER, bytes(image), "dynamic-layout.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotEqual(after, image)

    def reject(self, image):
        result, after = patch(PATCHER, bytes(image), "layout.so")
        self.assertEqual(result.returncode, 2, (result.returncode, result.stderr))
        self.assertRegex(result.stderr.decode(), "ELF|dynsym|dynstr")
        self.assertEqual(after, image)

    def test_valid_supported_layout_still_patches(self):
        image = build_image(symbols(False), False)
        result, after = patch(PATCHER, bytes(image), "valid-layout.so")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotEqual(after, image)

    def image_with_section_after_dynstr(self, string_size, section_type, flags):
        image = build_image(symbols(False), False)
        struct.pack_into("<Q", image, SHOFF + 2 * 64 + 32, string_size)
        image[0x480:0x490] = bytes(range(1, 17))
        struct.pack_into("<H", image, 0x3c, 5)
        struct.pack_into("<IIQQQQIIQQ", image, SHOFF + 4 * 64,
                         0, section_type, flags, 0, 0x480, 16, 0, 0, 1, 0)
        return image

    def test_string_table_overlapping_gnu_hash_is_rejected(self):
        image = build_image(symbols(False), False)
        struct.pack_into("<Q", image, SHOFF + 2 * 64 + 32, HASH_OFFSET - DYNSTR_OFFSET + 1)
        self.reject(image)

    def test_string_table_overlapping_loaded_section_is_rejected(self):
        self.reject(self.image_with_section_after_dynstr(0x188, 1, 2))

    def test_string_table_beside_other_sections_still_patches(self):
        for string_size, section_type, flags in ((0x180, 1, 2), (0x188, 8, 2)):
            with self.subTest(string_size=string_size, section_type=section_type):
                image = self.image_with_section_after_dynstr(string_size, section_type, flags)
                result, after = patch(PATCHER, bytes(image), "adjacent-layout.so")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotEqual(after, image)

    def test_relocation_layout_linked_to_dynsym_is_checked(self):
        for size, entry_size in ((25, 24), (24, 0), (24, 8), (24, 16)):
            with self.subTest(size=size, entry_size=entry_size):
                image = build_image(symbols(False), False)
                rela_offset = 0x600
                struct.pack_into("<QQq", image, rela_offset, 0x1234, (3 << 32) | 1, 0)
                if size > 24:
                    image[rela_offset + 24] = 0x7f
                struct.pack_into("<H", image, 0x3c, 5)
                struct.pack_into("<IIQQQQIIQQ", image, SHOFF + 4 * 64,
                                 0, 4, 2, 0, rela_offset, size, 1, 0, 8, entry_size)
                self.reject(image)


if __name__ == "__main__":
    unittest.main()
