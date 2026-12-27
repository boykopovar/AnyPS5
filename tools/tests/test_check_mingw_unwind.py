import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_mingw_unwind


class SectionPayloadTests(unittest.TestCase):
    def write_object(self, directory, section_name, size, payload=b"", raw_pointer=60):
        path = Path(directory) / "probe.obj"
        data = bytearray(max(60, raw_pointer + len(payload)))
        data[0:2] = (0x8664).to_bytes(2, "little")
        data[2:4] = (1).to_bytes(2, "little")
        name = section_name.encode("ascii")
        data[20:20 + min(8, len(name))] = name[:8]
        data[36:40] = size.to_bytes(4, "little")
        data[40:44] = raw_pointer.to_bytes(4, "little")
        if payload:
            data[raw_pointer:raw_pointer + len(payload)] = payload
        path.write_bytes(data)
        return path

    def test_accepts_payload_ending_at_eof(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write_object(directory, ".pdata", 12, b"x" * 12)
            self.assertEqual(check_mingw_unwind.section_sizes(path), {".pdata": 12})

    def test_rejects_payload_starting_at_eof(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write_object(directory, ".pdata", 12, raw_pointer=60)
            with self.assertRaisesRegex(ValueError, r"probe\.obj: section \.pdata: raw payload range"):
                check_mingw_unwind.section_sizes(path)

    def test_rejects_payload_truncated_at_eof(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write_object(directory, ".eh_frame", 12, b"x" * 11)
            with self.assertRaisesRegex(ValueError, r"probe\.obj: section \.eh_frame: raw payload range"):
                check_mingw_unwind.section_sizes(path)

    def test_does_not_require_raw_bytes_for_uninitialized_sections(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.write_object(directory, ".bss", 12, raw_pointer=0)
            self.assertEqual(check_mingw_unwind.section_sizes(path), {".bss": 12})


if __name__ == "__main__":
    unittest.main()
