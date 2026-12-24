import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import relinker_benchmark as benchmark

CODE_MIB = 0.02
HEADER = struct.Struct("<HHIQQQIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIQQQQQQ")


class ImageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = benchmark.generate(CODE_MIB)
        cls.header = HEADER.unpack_from(cls.image, 16)
        offset, size, count = cls.header[4], cls.header[8], cls.header[9]
        cls.segments = [PROGRAM_HEADER.unpack_from(cls.image, offset + size * index) for index in range(count)]

    def segment(self, kind):
        return next(segment for segment in self.segments if segment[0] == kind)

    def contents(self, kind):
        _, _, offset, _, _, size, _, _ = self.segment(kind)
        return self.image[offset:offset + size]

    def test_the_seed_decides_the_image(self):
        self.assertEqual(benchmark.generate(CODE_MIB), self.image)
        self.assertNotEqual(benchmark.generate(CODE_MIB, 1), self.image)

    def test_rejects_sizes_without_a_function(self):
        for size in (0, -1, 0.0001):
            with self.subTest(size=size), self.assertRaisesRegex(ValueError, "code size"):
                benchmark.generate(size)

    def test_header_describes_a_ps5_executable(self):
        self.assertEqual(self.image[:7], b"\x7fELF\x02\x01\x01")
        self.assertEqual(self.header[:3], (benchmark.ET_SCE_DYNEXEC, 62, 1))
        self.assertEqual(self.header[8], PROGRAM_HEADER.size)
        code = self.segments[0]
        self.assertEqual(code[:2], (benchmark.PT_LOAD, 5))
        self.assertLess(self.header[3], code[5])

    def test_segments_fit_in_the_file(self):
        self.assertEqual([segment[0] for segment in self.segments],
                         [benchmark.PT_LOAD, benchmark.PT_LOAD, benchmark.PT_DYNAMIC, benchmark.PT_SCE_DYNLIBDATA,
                          benchmark.PT_GNU_EH_FRAME, benchmark.PT_TLS])
        for kind, _, offset, address, _, file_size, memory_size, alignment in self.segments:
            with self.subTest(kind=kind):
                self.assertLessEqual(offset + file_size, len(self.image))
                self.assertLessEqual(file_size, memory_size)
                if kind == benchmark.PT_LOAD:
                    self.assertEqual(offset % alignment, address % alignment)

    def test_dynamic_tables_fit_in_the_dynlib_segment(self):
        entries = list(struct.iter_unpack("<qQ", self.contents(benchmark.PT_DYNAMIC)))
        tags = dict(entries[:[tag for tag, _ in entries].index(0)])
        size = len(self.contents(benchmark.PT_SCE_DYNLIBDATA))
        for start, length in ((0x61000035, 0x61000037), (0x61000039, 0x6100003F), (0x6100002F, 0x61000031),
                              (0x61000029, 0x6100002D)):
            with self.subTest(tag=hex(start)):
                self.assertGreater(tags[length], 0)
                self.assertLessEqual(tags[start] + tags[length], size)

    def test_frame_table_is_sorted_and_points_into_the_code(self):
        table = self.contents(benchmark.PT_GNU_EH_FRAME)
        address = self.segment(benchmark.PT_GNU_EH_FRAME)[3]
        count = struct.unpack_from("<I", table, 8)[0]
        starts = [address + start for start, _ in struct.iter_unpack("<ii", table[12:])]
        self.assertEqual(len(starts), count)
        self.assertEqual(starts, sorted(set(starts)))
        self.assertGreaterEqual(starts[0], 0)
        self.assertLess(starts[-1], self.segments[0][5])


if __name__ == "__main__":
    unittest.main()
