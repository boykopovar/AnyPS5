import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = 'pe_symbol_inventory.py'
TOOLS = Path(__file__).resolve().parents[1]


class Tests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def run_tool(self, *args):
        return subprocess.run([sys.executable, str(TOOLS / SCRIPT), *map(str, args)], capture_output=True,
                              encoding="utf-8", timeout=10, env={**os.environ, "PATH": "", "PYTHONIOENCODING": "ascii"})

    def test_code_symbols_and_export_fallback(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe, SIZE_OF_IMAGE, TIMESTAMP
        path=self.root/"模块.prx"
        build_pe(path)
        before=path.read_bytes(),path.stat().st_mtime_ns
        r=self.run_tool(path)
        self.assertEqual(r.returncode,0,r.stderr)
        data=json.loads(r.stdout)
        self.assertEqual((data["image_base"],data["size"],data["timestamp"],data["symbol_source"]),(0x140000000,SIZE_OF_IMAGE,TIMESTAMP,"coff"))
        self.assertFalse(data["export_directory_present"])
        self.assertEqual((data["code_symbol_count"], data["empty_code_range_count"]), (3, 0))
        self.assertEqual(data["code"],[{"rva":0x1000,"end":0x1100,"symbols":[
            {"rva":0x1010,"name":"short"},{"rva":0x1040,"name":"AgcDriver_long_function_name"},{"rva":0x1080,"name":"static_f"}]}])
        self.assertEqual(before,(path.read_bytes(),path.stat().st_mtime_ns))
        build_pe(path,with_symbols=False,with_exports=True)
        before=path.read_bytes(),path.stat().st_mtime_ns
        result=self.run_tool(path)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data["symbol_source"],"exports")
        self.assertTrue(data["export_directory_present"])
        self.assertEqual((data["code_symbol_count"], data["empty_code_range_count"]), (2, 0))
        self.assertEqual([x["name"] for x in data["code"][0]["symbols"]],["first_func","second_func"])
        self.assertEqual(before,(path.read_bytes(),path.stat().st_mtime_ns))

    def test_export_directory_presence_is_independent_of_coff_precedence(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe
        path=self.root/"both.prx"
        build_pe(path,with_symbols=True,with_exports=True)
        result=self.run_tool(path)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data["symbol_source"],"coff")
        self.assertTrue(data["export_directory_present"])
        self.assertEqual([item["name"] for item in data["code"][0]["symbols"]],
                         ["short","AgcDriver_long_function_name","static_f"])

        image=bytearray(path.read_bytes())
        struct.pack_into("<I", image, 0x58 + 112, 0xFFFFFF00)
        path.write_bytes(image)
        result=self.run_tool(path)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data["symbol_source"],"coff")
        self.assertTrue(data["export_directory_present"])
        self.assertEqual([item["name"] for item in data["code"][0]["symbols"]],
                         ["short","AgcDriver_long_function_name","static_f"])

    def test_empty_named_export_directory_is_present_without_symbols(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe
        path=self.root/"empty-exports.prx"
        build_pe(path,with_symbols=False,with_exports=True)
        image=bytearray(path.read_bytes())
        struct.pack_into("<I", image, 0x600 + 24, 0)
        path.write_bytes(image)
        result=self.run_tool(path)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertTrue(data["export_directory_present"])
        self.assertEqual(data["symbol_source"],"exports")
        self.assertTrue(all(section["symbols"]==[] for section in data["code"]))

    def test_malformed_images_fail_without_traceback(self):
        path=self.root/"bad.prx"
        for data in (b"",b"MZ",bytes(128)):
            path.write_bytes(data)
            r=self.run_tool(path)
            self.assertEqual(r.returncode,2)
            self.assertEqual(r.stdout,"")
            self.assertNotIn("Traceback",r.stderr)

    def test_missing_file_fails_without_traceback(self):
        r=self.run_tool(self.root/"absent.prx")
        self.assertEqual(r.returncode,2)
        self.assertEqual(r.stdout,"")
        self.assertNotIn("Traceback",r.stderr)

    def test_missing_argument_is_usage_error(self):
        r=self.run_tool()
        self.assertEqual(r.returncode,2)
        self.assertEqual(r.stdout,"")
        self.assertIn("usage",r.stderr)

    def test_leading_unmapped_ranges_follow_symbolizer_lookup_rules(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe
        path=self.root/"leading.prx"
        build_pe(path)
        image=bytearray(path.read_bytes())
        struct.pack_into("<I", image, 0x800 + 36 + 8, 0x40)
        path.write_bytes(image)
        before=path.read_bytes(),path.stat().st_mtime_ns
        result=self.run_tool(path)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data["leading_unmapped_ranges"],[{"section_rva":0x1000,"start":0x1000,"end":0x1040,"size":64}])
        self.assertEqual((data["unmapped_range_count"],data["unmapped_byte_count"]),(1,64))
        self.assertEqual(before,(path.read_bytes(),path.stat().st_mtime_ns))

    def test_image_without_symbols_or_exports(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe
        path=self.root/"plain.prx"
        build_pe(path,with_symbols=False,with_exports=False)
        before=path.read_bytes(),path.stat().st_mtime_ns
        r=self.run_tool(path)
        self.assertEqual(r.returncode,0,r.stderr)
        data=json.loads(r.stdout)
        self.assertEqual(data["symbol_source"],"exports")
        self.assertFalse(data["export_directory_present"])
        self.assertEqual((data["code_symbol_count"], data["empty_code_range_count"]), (0, 1))
        self.assertEqual(data["leading_unmapped_ranges"],[{"section_rva":0x1000,"start":0x1000,"end":0x1100,"size":0x100}])
        self.assertEqual((data["unmapped_range_count"],data["unmapped_byte_count"]),(1,0x100))
        self.assertTrue(all(x["symbols"]==[] for x in data["code"]))
        self.assertEqual(before,(path.read_bytes(),path.stat().st_mtime_ns))


    def test_output_into_a_closed_pipe_exits_cleanly_without_traceback(self):
        sys.path.insert(0,str(Path(__file__).parent))
        from test_symbolize_samples import build_pe
        path=self.root/"piped.prx"
        build_pe(path)
        read_fd,write_fd=os.pipe()
        os.close(read_fd)
        try:
            process=subprocess.Popen([sys.executable,str(TOOLS/SCRIPT),str(path)],stdout=write_fd,stderr=subprocess.PIPE)
        finally:
            os.close(write_fd)
        try:
            _,stderr=process.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.communicate()
            raise
        self.assertEqual(process.returncode,0)
        self.assertEqual(stderr.decode("utf-8",errors="replace"),"")


if __name__ == "__main__":
    unittest.main()
