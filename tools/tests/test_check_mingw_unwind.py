import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_mingw_unwind


def write_coff(path, sections):
    header = bytearray(20)
    header[0:2] = (0x8664).to_bytes(2, "little")
    header[2:4] = len(sections).to_bytes(2, "little")
    string_table = 20 + len(sections) * 40
    header[8:12] = string_table.to_bytes(4, "little")
    names = bytearray()
    section_headers = bytearray()
    for name, size in sections:
        section = bytearray(40)
        encoded = name.encode("ascii")
        if len(encoded) > 8:
            section[:8] = b"/4\0\0\0\0\0\0"
            names.extend(encoded + b"\0")
        else:
            section[:len(encoded)] = encoded
        section[16:20] = size.to_bytes(4, "little")
        section_headers.extend(section)
    string_size = (4 + len(names)).to_bytes(4, "little")
    path.write_bytes(header + section_headers + string_size + names)


class SectionSizeTests(unittest.TestCase):
    def test_repeated_unwind_sections_are_summed_regardless_of_order(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixture.obj"
            for sizes in ((64, 0), (0, 64)):
                with self.subTest(sizes=sizes):
                    write_coff(path, [(".eh_frame", size) for size in sizes])
                    self.assertEqual(check_mingw_unwind.section_sizes(path)[".eh_frame"], 64)

    def test_empty_repeated_unwind_sections_and_present_pdata_are_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixture.obj"
            write_coff(path, [(".eh_frame", 0), (".eh_frame", 0), (".pdata", 0)])
            sizes = check_mingw_unwind.section_sizes(path)
            self.assertEqual(sizes[".eh_frame"], 0)
            self.assertEqual(sizes[".pdata"], 0)


if __name__ == "__main__":
    unittest.main()
