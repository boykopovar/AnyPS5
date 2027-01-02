import contextlib
import importlib.util
import hashlib
import io
import json
import re
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parent.parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, TOOLS / file)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


shader_scan = load("anyps5_shader_scan", "shader_scan.py")
progress = load("anyps5_progress_for_shader_scan", "progress.py")

DECODER = "core/shader/recompiler/RdnaDecoder/src/"
KEYS = {"VOP3:VOP1": "Vop3EncodedVop1", "MIMG": "Image", "VOP3P": "Vop3p"}
ENTRIES = {"SOP1": {3: "SMovB32"}, "VOP2": {0: "VFirstF32", 3: "VAddF32", 5: "VMacF32", 0x3F: "VLastF32", 0x40: "VPastF32"}, "VOP1": {5: "VCvtF32I32"},
           "VOP3:VOP1": {0: "VMovB32", 2: "VCvtF32I32"}, "VOPC": {0xC0: "VCmpEqF32", 0x100: "VCmpNew"}}

ISA_XML = """<Spec><Document><Copyright>Copyright (c) 2026 Advanced Micro Devices, Inc.</Copyright>
<License>MIT</License><ReleaseDate>2026-02-20</ReleaseDate></Document>
<ISA><Architecture><ArchitectureName>AMD RDNA 2</ArchitectureName></Architecture><Instructions>
<Instruction><InstructionName>S_MOV_B32</InstructionName><InstructionEncodings>
  <InstructionEncoding><EncodingName>ENC_SOP1</EncodingName><Opcode Radix="10">3</Opcode></InstructionEncoding>
</InstructionEncodings></Instruction>
<Instruction><InstructionName>V_ADD_F32</InstructionName><InstructionEncodings>
  <InstructionEncoding><EncodingName>ENC_VOP2</EncodingName><Opcode Radix="10">3</Opcode></InstructionEncoding>
  <InstructionEncoding><EncodingName>ENC_VOP3</EncodingName><Opcode Radix="10">259</Opcode></InstructionEncoding>
  <InstructionEncoding><EncodingName>VOP2_VOP_DPP16</EncodingName><Opcode Radix="10">3</Opcode></InstructionEncoding>
  <InstructionEncoding><EncodingName>VOP2_VOP_DPP8</EncodingName><Opcode Radix="10">3</Opcode></InstructionEncoding>
  <InstructionEncoding><EncodingName>VOP2_VOP_SDWA</EncodingName><Opcode Radix="10">3</Opcode></InstructionEncoding>
</InstructionEncodings></Instruction>
<Instruction><InstructionName>GLOBAL_LOAD_DWORD</InstructionName><InstructionEncodings>
  <InstructionEncoding><EncodingName>ENC_FLAT_GLBL</EncodingName><Opcode Radix="10">20</Opcode></InstructionEncoding>
</InstructionEncodings></Instruction>
</Instructions></ISA></Spec>"""

ISA = [
    ("S_MOV_B32", "SOP1", "base", 3),
    ("S_NEW", "SOP1", "base", 9),
    ("V_ADD_F32", "VOP2", "base", 3),
    ("V_ADD_F32", "VOP2", "vop3", 0x103),
    ("V_MAC_F32", "VOP2", "vop3", 0x105),
    ("V_FIRST_F32", "VOP2", "vop3", 0x100),
    ("V_LAST_F32", "VOP2", "vop3", 0x13F),
    ("V_PAST_F32", "VOP2", "vop3", 0x140),
    ("V_ADD_F32", "VOP2", "dpp16", 3),
    ("V_ADD_F32", "VOP2", "dpp8", 3),
    ("V_CVT_F32_I32", "VOP1", "base", 5),
    ("V_CVT_F32_I32", "VOP1", "vop3", 0x182),
    ("V_CVT_F32_I32", "VOP1", "dpp16", 5),
    ("V_MOV_B32", "VOP1", "vop3", 0x180),
    ("V_CMP_EQ_F32", "VOPC", "vop3", 0xC0),
    ("V_CMP_NEW", "VOPC", "vop3", 0x100),
    ("EXP", "EXP", "base", 0),
]


def table_source(encoding):
    key = KEYS.get(encoding, encoding.capitalize())
    cases = ""
    for number, name in ENTRIES.get(encoding, {0: "Placeholder" + key}).items():
        numbers = number if isinstance(number, tuple) else (number,)
        for member in numbers[:-1]:
            cases += f"        case 0x{member:02x}:\n"
        cases += f"        case 0x{numbers[-1]:02x}: return RdnaOpcode::{name};\n"
    return f"RdnaOpcode lookup{key}Opcode(uint32_t op)\n{{\n    switch (op)\n    {{\n{cases}    }}\n}}\n\n"


def write_tree(root, tables=None, throws=True):
    root = Path(root)
    files = {
        f"{DECODER}Tables.cpp": "".join(table_source(e) for e in (tables or shader_scan.REQUIRED_TABLES)),
        f"{DECODER}Rules.cpp": (
            "bool isUnsupportedVop3EncodedVop2Alias(uint32_t op) { return op == 0x05; }\n"
            "bool isVop2LiteralMadOpcode(uint32_t op) { return op == 0x06; }\n"
            "void dispatch(RdnaInstructionFamily f) { switch (f) { case RdnaInstructionFamily::EXP: return; default: return; } }\n"
            "bool hasDppForm(RdnaOpcode op) { switch (op) { case RdnaOpcode::VCvtF32I32: return false; default: return true; } }\n"
            "bool acceptsDpp8(RdnaOpcode op) { switch (op) { case RdnaOpcode::VAddF32: return false; default: return true; } }\n"),
        "core/shader/recompiler/Translation/Translate.cpp": "".join(
            f"void TranslationContext::{emit}(const Instruction& i)\n{{\n    switch (i.op)\n    {{\n{cases}    }}\n}}\n"
            for emit, cases in (("emitScalar", "        case RdnaOpcode::SMovB32: break;\n"),
                                ("emitVector", "        case RdnaOpcode::VCmpEqF32: break;\n"), ("emitMemory", ""),
                                ("emitInterpolation", "        case RdnaOpcode::VCvtF32I32: break;\n")))
        + "void TranslateInstruction(const Instruction& i)\n{\n    switch (i.family)\n    {\n        case RdnaInstructionFamily::EXP: break;\n    }\n}\n",
    }
    if throws:
        files["core/shader/recompiler/Ir/Lower.cpp"] = (
            'void a() { throw std::runtime_error("Unsupported image type"); }\n'
            'void b() { throw std::runtime_error("bad size"); }\n'
            'void c() { try { f(); } catch (...) { throw; } }\n'
            '// throw std::runtime_error("unsupported in a comment");\n'
            '/* throw std::runtime_error("not implemented in a block comment"); */\n'
            'void d() { throw UnsupportedInstructionError(op); }\n'
            'void e() { throw std::runtime_error("semi; colon is not implemented"); }\n')
        files["core/shader/recompiler/Top.cpp"] = 'void f() { throw std::runtime_error("not implemented yet"); }\n'
        files["core/shader/recompiler/Ir/tests/LowerTests.cpp"] = 'void t() { throw std::runtime_error("Unsupported"); }\n'
    for path, text in files.items():
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_text(text, encoding="utf-8")
    formats = {
        "core/libs/prx/libSceAgcDriver/Graphics/src/Formats.cpp": (
            "enum class IrBufferFormat : std::uint32_t { Invalid = 0, R8 = 1, R16 = 2, R32 = 3, Rg8 = 4 };\n"
            "constexpr std::array DefinedImageFormats = { std::pair{1u, 4u}, std::pair{7u, 7u} };\n"
            "constexpr FormatInfo kFormatInfoTable[] = { {IrBufferFormat::R8, true}, {IrBufferFormat::R16, false}, {IrBufferFormat::R32, true} };\n"
            "FormatInfo GetFormatInfo(IrBufferFormat f)\n{\n    switch (f)\n    {\n        case IrBufferFormat::R16: return {};\n        case IrBufferFormat::R32: return {};\n    }\n}\n"),
        "core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp": (
            "constexpr Entry kFormatLookup[] = { {1, VK_FORMAT_R8_UNORM}, {3, VK_FORMAT_R32_UINT}, {9, VK_FORMAT_R8_UINT} };\n"
            "std::uint32_t remapGuestFormat(std::uint32_t f) { return f == 4 || f == 7 ? 3 : f; }\n"),
    }
    for path, text in formats.items():
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_text(text, encoding="utf-8")


class IsaTests(unittest.TestCase):
    def test_xml_forms_are_classified_and_sdwa_is_left_out(self):
        self.assertEqual(shader_scan.parse_isa_xml(ISA_XML), [
            ("S_MOV_B32", "SOP1", "base", 3),
            ("V_ADD_F32", "VOP2", "base", 3),
            ("V_ADD_F32", "VOP2", "vop3", 259),
            ("V_ADD_F32", "VOP2", "dpp16", 3),
            ("V_ADD_F32", "VOP2", "dpp8", 3),
            ("GLOBAL_LOAD_DWORD", "GLOBAL", "base", 20),
        ])

    def test_xml_without_instructions_is_an_error(self):
        with self.assertRaises(shader_scan.ScanError):
            shader_scan.parse_isa_xml("<Spec/>")

    def test_checked_in_table_has_every_form_once(self):
        forms = shader_scan.load_isa_forms(progress.ISA_FORMS)
        self.assertGreater(len(forms), 1000)
        self.assertEqual(len(forms), len(set(forms)))
        self.assertEqual({form for _, _, form, _ in forms}, set(shader_scan.FORMS))

    def test_regenerating_the_table_from_xml_round_trips(self):
        with tempfile.TemporaryDirectory() as directory:
            xml = Path(directory) / "isa.xml"
            xml.write_text(ISA_XML, encoding="utf-8")
            table = Path(directory) / "forms.txt"
            table.write_text(progress.ISA_FORMS.read_text(encoding="utf-8"), encoding="utf-8")
            old = progress.ISA_FORMS
            progress.ISA_FORMS = table
            out = io.StringIO()
            try:
                with contextlib.redirect_stdout(out):
                    self.assertEqual(progress.regenerate_isa_forms(xml), 0)
            finally:
                progress.ISA_FORMS = old
            self.assertIn(f"{table}: ", out.getvalue())
            self.assertEqual(shader_scan.load_isa_forms(table), shader_scan.parse_isa_xml(ISA_XML))
            regenerated = table.read_text(encoding="utf-8")
            self.assertIn(hashlib.sha256(xml.read_bytes()).hexdigest(), regenerated)
            self.assertIn("release 2026-02-20", regenerated)
            self.assertIn("Permission is hereby granted", regenerated)

    def test_wrong_architecture_and_missing_metadata_preserve_the_inventory(self):
        variants = [ISA_XML.replace("AMD RDNA 2", "AMD RDNA 1"), ISA_XML.replace("<License>MIT</License>", ""),
                    ISA_XML.replace("<ReleaseDate>2026-02-20</ReleaseDate>", ""), "<Spec>"]
        with tempfile.TemporaryDirectory() as directory:
            xml, table = Path(directory) / "isa.xml", Path(directory) / "forms.txt"
            table.write_bytes(progress.ISA_FORMS.read_bytes())
            before = table.read_bytes()
            for text in variants:
                with self.subTest(text=text[:70]), patch.object(progress, "ISA_FORMS", table):
                    xml.write_text(text, encoding="utf-8")
                    with self.assertRaises(ValueError):
                        progress.regenerate_isa_forms(xml)
                    self.assertEqual(table.read_bytes(), before)


class Gfx1013ProfileTests(unittest.TestCase):
    def test_pinned_inventory_covers_missing_and_supported_target_forms(self):
        forms = progress.isa_profiles.load_gfx1013_forms()
        rows = set(forms)
        self.assertEqual(len(forms), len(rows))
        self.assertIn(("S_STORE_DWORD", "SMEM", "base", 0x10), rows)
        self.assertIn(("S_BUFFER_ATOMIC_CMPSWAP_X2", "SMEM", "base", 0x61), rows)
        self.assertIn(("DS_ADD_SRC2_U64", "DS", "base", 0xc0), rows)
        self.assertIn(("DS_MIN_SRC2_F32", "DS", "base", 0x92), rows)
        self.assertIn(("S_SETREG_IMM32_B32", "SOPK", "base", 0x15), rows)
        self.assertIn(("V_MADMK_F32", "VOP2", "base", 0x20), rows)
        self.assertIn(("V_FMAMK_F32", "VOP2", "base", 0x2c), rows)
        self.assertIn(("IMAGE_BVH_INTERSECT_RAY", "MIMG", "base", 230), rows)
        self.assertIn(("V_MAC_LEGACY_F32", "VOP2", "base", 6), rows)
        self.assertIn(("V_MAD_LEGACY_F32", "VOP3", "base", 0x140), rows)
        for excluded in ("BUFFER_ATOMIC_CSUB", "GLOBAL_LOAD_DWORD_ADDTID", "V_DOT2_F32_F16", "V_FMAC_LEGACY_F32"):
            self.assertNotIn(excluded, {name for name, _, _, _ in forms})
        self.assertEqual(sum(form in ("base", "vop3") for _, _, form, _ in forms), 1560)

    def test_canonical_literal_forms_collapse_operand_positions(self):
        import xml.etree.ElementTree as ET
        xml = """<Spec><ISA><Instructions><Instruction><InstructionName>V_FMAMK_F32</InstructionName>
        <InstructionEncodings><InstructionEncoding><EncodingName>VOP2_INST_LITERAL</EncodingName><Opcode>44</Opcode></InstructionEncoding>
        <InstructionEncoding><EncodingName>VOP2_INST_LITERAL</EncodingName><Opcode>44</Opcode></InstructionEncoding>
        </InstructionEncodings></Instruction></Instructions></ISA></Spec>"""
        self.assertEqual(progress.isa_profiles.canonical_xml_forms(ET.fromstring(xml)), {("V_FMAMK_F32", "VOP2", "base", 44)})

    def test_conflicting_meanings_cannot_share_a_physical_opcode(self):
        with self.assertRaisesRegex(ValueError, "duplicate ISA encoding"):
            progress.isa_profiles.validate_forms([("V_MAC_LEGACY_F32", "VOP2", "vop3", 0x106),
                                                 ("V_FMAC_LEGACY_F32", "VOP3", "base", 0x106)])

    def test_profile_generation_validates_architecture_and_source_hash(self):
        rdna1 = ISA_XML.replace("AMD RDNA 2", "AMD RDNA 1")
        with self.assertRaisesRegex(ValueError, "expected AMD RDNA 1"):
            progress.isa_profiles.generate_gfx1013_forms(ISA_XML, ISA_XML)
        with self.assertRaisesRegex(ValueError, "hash differs"):
            progress.isa_profiles.generate_gfx1013_forms(rdna1, ISA_XML)
        hashes = {key: hashlib.sha256(text.encode("utf-8")).hexdigest() for key, text in (("rdna1", rdna1), ("rdna2", ISA_XML))}
        with patch.dict(progress.isa_profiles.ISA_HASHES, hashes):
            generated = progress.isa_profiles.generate_gfx1013_forms(rdna1, ISA_XML)
        self.assertIn(("V_ADD_F32", "VOP2", "base", 3), generated)
        self.assertIn(("S_ATOMIC_ADD", "SMEM", "base", 0x82), generated)

    def test_profiles_keep_reference_counts_separate(self):
        with tempfile.TemporaryDirectory() as directory:
            write_tree(directory)
            reference = shader_scan.measure(directory, ISA)
            result = shader_scan.measure(directory, ISA, {"gfx1013": ("LLVM gfx1013 reference", [("S_NEW", "SOP1", "base", 9)])})
        self.assertEqual(result["instructions"], reference["instructions"])
        self.assertEqual(result["profiles"]["gfx1013"]["instructions"], {"total": 1, "decoded": 0, "translated": 0})


class ScanTests(unittest.TestCase):
    def test_raw_literals_keep_braces_and_comment_markers_inside_the_string(self):
        body = 'auto text = u8R"tag(" } // inside\n/* inside */ { \\ )tag"; return 7;'
        source = f'int first() {{ {body} }} // removed\nint second() {{ return 2; }}'
        stripped = shader_scan.strip_comments(source)
        self.assertEqual(len(stripped), len(source))
        self.assertEqual(shader_scan.function_body(stripped, "first").strip(), body)
        self.assertEqual(shader_scan.function_body(stripped, "second").strip(), "return 2;")
        self.assertNotIn("removed", stripped)

    def test_digit_separators_keep_following_braces_and_comments_visible(self):
        source = "int first() { return 0xDEAD'BEEF'CAFE'0001; } // removed\nint second() { return 1'000; }"
        stripped = shader_scan.strip_comments(source)
        self.assertNotIn("removed", stripped)
        self.assertEqual(shader_scan.function_body(stripped, "first").strip(), "return 0xDEAD'BEEF'CAFE'0001;")
        self.assertEqual(shader_scan.function_body(stripped, "second").strip(), "return 1'000;")
        self.assertEqual(shader_scan.function_body("int letter() { return u8'}'; }", "letter").strip(), "return u8'}';")

    def test_known_answers_on_a_small_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            write_tree(directory)
            result = shader_scan.measure(directory, ISA)
        self.assertEqual(result["instructions"], {"total": 14, "decoded": 10, "translated": 5})
        self.assertEqual(result["dpp"], {"total": 3, "decoded": 1})
        self.assertEqual(result["unsupported_throws"], 4)
        self.assertEqual(result["throw_areas"], [{"name": "Ir", "count": 3}, {"name": "Recompiler", "count": 1}])
        self.assertEqual(result["formats"], {"total": 5, "sampled": 2, "buffer": 2, "host": 4})
        self.assertEqual({f["encoding"] + " " + f["form"]: f["missing"] for f in result["forms"] if f["missing"]},
                         {"SOP1 base": ["S_NEW"], "VOP1 dpp16": ["V_CVT_F32_I32"], "VOP2 vop3": ["V_MAC_F32", "V_PAST_F32"], "VOP2 dpp8": ["V_ADD_F32"], "VOPC vop3": ["V_CMP_NEW"]})
        self.assertEqual({f["encoding"] + " " + f["form"]: f["untranslated"] for f in result["forms"] if f["untranslated"]},
                         {"VOP2 base": ["V_ADD_F32"], "VOP2 vop3": ["V_ADD_F32", "V_FIRST_F32", "V_LAST_F32"], "VOP1 vop3": ["V_MOV_B32"], "VOP2 dpp16": ["V_ADD_F32"]})
        self.assertEqual(result["untranslated"], ["V_ADD_F32", "V_FIRST_F32", "V_LAST_F32", "V_MOV_B32"])
        by_form = {(f["encoding"], f["form"]): (f["total"], f["decoded"], f["translated"]) for f in result["forms"]}
        self.assertEqual(by_form, {("SOP1", "base"): (2, 1, 1), ("VOP2", "base"): (1, 1, 0), ("VOP2", "vop3"): (5, 3, 0),
                                   ("VOP2", "dpp16"): (1, 1, 0), ("VOP2", "dpp8"): (1, 0, 0),
                                   ("VOP1", "base"): (1, 1, 1), ("VOP1", "vop3"): (2, 2, 1), ("VOP1", "dpp16"): (1, 0, 0),
                                   ("VOPC", "vop3"): (2, 1, 1), ("EXP", "base"): (1, 1, 1)})

    def test_case_fallthrough_maps_every_label_to_the_result(self):
        isa = ISA + [("S_CB_SYS", "SOPP", "base", 0x17), ("S_CB_USER", "SOPP", "base", 0x18),
                     ("S_CB_OR", "SOPP", "base", 0x19), ("S_CB_AND", "SOPP", "base", 0x1A),
                     ("S_END_SAVED", "SOPP", "base", 0x1B), ("S_END_ORDERED", "SOPP", "base", 0x1E)]
        with tempfile.TemporaryDirectory() as directory:
            with patch.dict(ENTRIES, {"SOPP": {(0x17, 0x18, 0x19, 0x1A): "SCbranchCdbg", (0x1B, 0x1E): "SEndpgm"}}):
                write_tree(directory)
            result = shader_scan.measure(directory, isa)
        sopp = next(f for f in result["forms"] if f["encoding"] == "SOPP")
        self.assertEqual((sopp["total"], sopp["decoded"], sopp["missing"]),
                         (6, 6, []))

    def test_unsupported_throws_skip_comments_rethrows_other_messages_and_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            write_tree(directory)
            sites = shader_scan.unsupported_throws(shader_scan.read_tree(directory))
        self.assertEqual([(s["file"], s["line"]) for s in sites], [("Ir/Lower.cpp", 1), ("Ir/Lower.cpp", 6), ("Ir/Lower.cpp", 7), ("Top.cpp", 1)])
        self.assertEqual(sites[0]["message"], "Unsupported image type")

    def test_unsupported_throws_ignore_throws_quoted_inside_literals(self):
        source = ('const char* example = R"probe(\n'
                  '    throw UnsupportedInstructionError(op);\n'
                  ')probe";\n'
                  'const char* plain = "throw UnsupportedInstructionError(op);";\n'
                  'void b() { throw UnsupportedInstructionError(1'"'"'024); }\n')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "core/shader/recompiler/Ir/Examples.cpp"
            path.parent.mkdir(parents=True)
            path.write_text(source, encoding="utf-8")
            sites = shader_scan.unsupported_throws(shader_scan.read_tree(directory))
        self.assertEqual([(s["file"], s["line"], s["message"]) for s in sites],
                         [("Ir/Examples.cpp", 5, "throw UnsupportedInstructionError(1'024);")])

    def test_unsupported_throws_match_digit_separators(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "core/shader/recompiler/Ir/Separator.cpp"
            path.parent.mkdir(parents=True)
            path.write_text("void a() {}\n"
                            "void b() { throw std::runtime_error(\"unsupported \" + std::to_string(1'024)); }\n",
                            encoding="utf-8")
            sites = shader_scan.unsupported_throws(shader_scan.read_tree(directory))
        self.assertEqual([(s["file"], s["line"]) for s in sites], [("Ir/Separator.cpp", 2)])

    def test_unsupported_throws_keep_digit_separators_apart_from_character_literals(self):
        for call in ("make_error(1'024, ';', \"unsupported\")", "make_error(0xFF'FF, u8';', L';', \"unsupported\")",
                     "make_error(u8'a', 'b', \"unsupported;\")"):
            with self.subTest(call=call), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "core/shader/recompiler/Ir/Separator.cpp"
                path.parent.mkdir(parents=True)
                path.write_text(f"void b() {{ throw {call}; }}\n", encoding="utf-8")
                sites = shader_scan.unsupported_throws(shader_scan.read_tree(directory))
                self.assertEqual([(s["file"], s["line"]) for s in sites], [("Ir/Separator.cpp", 1)])

    def test_throw_scan_of_unterminated_digit_runs_finishes_quickly(self):
        for text in ("throw " + " ".join("0" * 40), "throw " + " ".join(["12'34"] * 40), "throw " + " ".join(["0x1F"] * 40)):
            with self.subTest(text=text[:16]):
                start = time.perf_counter()
                self.assertIsNone(shader_scan.THROW.search(text))
                self.assertLess(time.perf_counter() - start, 1)

    def test_a_missing_opcode_table_stops_the_scan_naming_it(self):
        with tempfile.TemporaryDirectory() as directory:
            write_tree(directory, tables=[e for e in shader_scan.REQUIRED_TABLES if e != "SOP1"])
            with self.assertRaisesRegex(shader_scan.ScanError, "no SOP1 opcode table"):
                shader_scan.measure(directory, ISA)

    def test_a_missing_translator_stops_the_scan(self):
        with tempfile.TemporaryDirectory() as directory:
            write_tree(directory)
            (Path(directory) / "core/shader/recompiler/Translation/Translate.cpp").write_text("", encoding="utf-8")
            with self.assertRaisesRegex(shader_scan.ScanError, r"TranslationContext::emitScalar\(\)"):
                shader_scan.measure(directory, ISA)

    def test_comments_keep_offsets_and_literals(self):
        text = 'a // x\nb /* y\nz */ c "// not a comment"\n'
        stripped = shader_scan.strip_comments(text)
        self.assertEqual(len(stripped), len(text))
        self.assertEqual(stripped.count("\n"), text.count("\n"))
        self.assertIn('"// not a comment"', stripped)
        self.assertNotIn("x", stripped.replace("not a comment", ""))


class ReportTests(unittest.TestCase):
    SOURCE = {"isa": "AMD RDNA 2", "instructions": {"total": 5, "decoded": 3, "translated": 1},
              "dpp": {"total": 2, "decoded": 1}, "unsupported_throws": 3, "untranslated": ["V_ADD_F32"],
              "throw_areas": [{"name": "Translation", "count": 2}, {"name": "Recompiler", "count": 1}], "throw_sites": [],
              "formats": {"total": 10, "sampled": 6, "buffer": 5, "host": 4},
              "forms": [{"encoding": "SOP1", "form": "base", "total": 2, "decoded": 1, "translated": 1, "missing": ["S_NEW"], "untranslated": []},
                        {"encoding": "VOP2", "form": "vop3", "total": 3, "decoded": 2, "translated": 0, "missing": ["V_X"], "untranslated": ["V_A", "V_B"]},
                        {"encoding": "VOP2", "form": "dpp16", "total": 2, "decoded": 1, "translated": 0, "missing": ["V_Y"], "untranslated": ["V_Z"]}]}
    GROUP = {"percent": 100.0, "groups": [], "done": 0, "total": 0, "extra": []}

    def test_gfx1013_reports_badges_and_missing_names_separately(self):
        profile = {key: self.SOURCE[key] for key in ("instructions", "dpp", "forms", "untranslated")}
        source = {**self.SOURCE, "profiles": {"gfx1013": {"isa": "LLVM gfx1013 reference", **profile}}}
        with tempfile.TemporaryDirectory() as directory:
            progress.write_site(Path(directory), dict(self.GROUP), dict(self.GROUP), source)
            html = (Path(directory) / "progress.html").read_text(encoding="utf-8")
            badge = (Path(directory) / "badge-shaders-gfx1013.svg").read_text(encoding="utf-8")
            data = json.loads((Path(directory) / "progress.json").read_text(encoding="utf-8"))
        self.assertIn("gfx1013 reference shader coverage", html)
        self.assertIn("RDNA2 reference: counted from the code", html)
        self.assertIn("not a complete console ISA", html)
        self.assertIn("S_NEW", html)
        self.assertIn("gfx1013 reference", badge)
        self.assertIn("3/5", badge)
        self.assertEqual(data["shader_source"]["profiles"]["gfx1013"]["instructions"], self.SOURCE["instructions"])

    def test_page_lists_the_counts_of_each_form_for_every_measured_profile(self):
        def form_rows(page):
            table = page.partition("<tr><th>Encoding</th>")[2].partition("</table>")[0]
            return [tuple(re.findall(r"<td>(.*?)</td>", row)) for row in table.split("<tr>")[1:]]

        profile = {"instructions": {"total": 9, "decoded": 7, "translated": 6}, "dpp": {"total": 4, "decoded": 0}, "untranslated": ["S_A"],
                   "forms": [{"encoding": "SOP1", "form": "base", "total": 6, "decoded": 5, "translated": 4, "missing": ["S_B"], "untranslated": ["S_A"]},
                             {"encoding": "MIMG", "form": "base", "total": 3, "decoded": 2, "translated": 2, "missing": ["I_B"], "untranslated": []},
                             {"encoding": "VOP1", "form": "dpp8", "total": 4, "decoded": 0, "translated": 0, "missing": ["V_B"], "untranslated": []}]}
        rdna2 = [("SOP1", "base", "1", "1", "2"), ("VOP2", "vop3", "2", "0", "3"), ("VOP2", "dpp16", "1", "0", "2")]
        page = progress.summary(self.GROUP, self.GROUP, {**self.SOURCE, "profiles": {"gfx1013": profile}})
        gfx1013, _, reference = page.partition("<h2>RDNA2 reference: counted from the code</h2>")
        self.assertEqual(form_rows(gfx1013.partition("<h2>gfx1013 reference shader coverage</h2>")[2]),
                         [("SOP1", "base", "5", "4", "6"), ("MIMG", "base", "2", "2", "3"), ("VOP1", "dpp8", "0", "0", "4")])
        self.assertEqual(form_rows(reference), rdna2)
        alone = progress.summary(self.GROUP, self.GROUP, self.SOURCE)
        self.assertNotIn("gfx1013", alone)
        self.assertEqual(alone.count("<th>Encoding</th>"), 1)
        self.assertEqual(form_rows(alone), rdna2)

    def test_page_lists_decoded_forms_without_a_translator_case_for_every_measured_profile(self):
        def listed(page, heading):
            table = page.partition(heading)[2].partition("</table>")[0]
            return re.findall(r"<td>(.*?)</td><td class='names'><code>(.*?)</code>", table)

        forms = [{"encoding": "MIMG", "form": "base", "total": 3, "decoded": 2, "translated": 0, "missing": ["I_MISSING"], "untranslated": ["I_A", "I_B"]},
                 {"encoding": "VOP1", "form": "dpp8", "total": 1, "decoded": 1, "translated": 0, "missing": [], "untranslated": ["V_DPP"]}]
        profile = {"instructions": {"total": 3, "decoded": 2, "translated": 0}, "dpp": {"total": 1, "decoded": 1}, "untranslated": ["I_A"], "forms": forms}
        rdna2 = [("VOP2 vop3", "V_A, V_B"), ("VOP2 dpp16", "V_Z")]
        page = progress.summary(self.GROUP, self.GROUP, {**self.SOURCE, "profiles": {"gfx1013": profile}})
        gfx1013, _, reference = page.partition("<h2>RDNA2 reference: counted from the code</h2>")
        self.assertEqual(listed(gfx1013, "<h3>gfx1013 reference forms decoded, no translator case</h3>"), [("MIMG", "I_A, I_B"), ("VOP1 dpp8", "V_DPP")])
        self.assertEqual(listed(gfx1013, "<h3>gfx1013 reference forms not decoded</h3>"), [("MIMG", "I_MISSING")])
        self.assertEqual(listed(reference, "<h4>Decoded, no translator case (3)</h4>"), rdna2)
        translated = {**profile, "forms": [{**form, "untranslated": []} for form in forms]}
        page = progress.summary(self.GROUP, self.GROUP, {**self.SOURCE, "profiles": {"gfx1013": translated}})
        self.assertIn("<p>Every decoded form has a translator case.</p>", page)
        alone = progress.summary(self.GROUP, self.GROUP, self.SOURCE)
        self.assertNotIn("gfx1013", alone)
        self.assertEqual(listed(alone, "<h4>Decoded, no translator case (3)</h4>"), rdna2)

    def test_profile_tables_are_named(self):
        both = {**self.SOURCE, "profiles": {"gfx1013": self.SOURCE}}
        for source in (None, self.SOURCE, both):
            with self.subTest(profiles=source and list(source.get("profiles", {}))):
                page = progress.summary(self.GROUP, self.GROUP, source)
                names = re.findall(r'<table aria-label="([^"]+)">', page)
                self.assertEqual(len(set(names)), page.count("<table"))
                self.assertIn("System libraries", names)
                if source is None:
                    self.assertIn("GPU shader instructions", names)
                if source is both:
                    for profile in ("gfx1013", "RDNA2"):
                        self.assertIn(f"{profile} instruction forms", names)
                        self.assertIn(f"{profile} coverage", names)

    def test_unavailable_profile_does_not_leave_a_stale_badge(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            (output / "badge-shaders-gfx1013.svg").write_text("old count", encoding="utf-8")
            progress.write_site(output, dict(self.GROUP), dict(self.GROUP))
            self.assertIn("unavailable", (output / "badge-shaders-gfx1013.svg").read_text(encoding="utf-8"))

    def test_profile_comparisons_list_named_changes_when_totals_match(self):
        def form(kind, missing, untranslated=()):
            return {"encoding": "VOP2", "form": kind, "total": 3, "decoded": 1,
                    "translated": 0, "missing": list(missing), "untranslated": list(untranslated)}

        before_forms = [form("base", ("V_A", "V_B"), ("V_U",)),
                        form("dpp8", ("D_A",), ("D_U",))]
        after_forms = [form("dpp8", ("D_B",), ("D_U",)),
                       form("base", ("V_C", "V_B"), ("V_V",))]

        def snapshot(forms):
            profile = {"instructions": {"total": 3, "decoded": 1, "translated": 0},
                       "dpp": {"total": 3, "decoded": 1}, "forms": forms}
            return {"libraries": self.GROUP, "shaders": self.GROUP,
                    "shader_source": {"profiles": {"gfx1013": profile}}}

        before, after = snapshot(before_forms), snapshot(after_forms)
        report = progress.report(before, after)
        self.assertIn("No longer listed as not decoded | VOP2 | base | `V_A`", report)
        self.assertIn("Newly listed as not decoded | VOP2 | base | `V_C`", report)
        self.assertIn("Newly listed as not decoded | VOP2 | dpp8 | `D_B`", report)
        self.assertIn("No longer listed as without translator | VOP2 | base | `V_U`", report)
        self.assertIn("Newly listed as without translator | VOP2 | base | `V_V`", report)

        reordered = snapshot([
            {**item, "missing": list(reversed(item["missing"])),
             "untranslated": list(reversed(item["untranslated"]))}
            for item in reversed(after_forms)])
        self.assertEqual(progress.report(after, reordered), "")

    def test_profile_comparison_separates_form_inventory_changes(self):
        before = {"encoding": "VOP2", "form": "base", "total": 2,
                  "missing": [], "untranslated": []}
        after = [{**before, "total": 3}, {**before, "form": "dpp8"}]

        def snapshot(forms):
            profile = {"instructions": {"total": 3, "decoded": 1, "translated": 1},
                       "dpp": {"total": 2, "decoded": 1}, "forms": forms}
            return {"libraries": self.GROUP, "shaders": self.GROUP,
                    "shader_source": {"profiles": {"gfx1013": profile}}}

        changes = progress.gfx1013_form_changes(snapshot([before]), snapshot(after))
        self.assertEqual(changes, [("Form total changed", "VOP2", "base", "2 → 3"),
                                   ("Form added", "VOP2", "dpp8", "2")])

    def test_profile_comparisons_show_introduction_and_skip_unchanged_counts(self):
        before = {"libraries": self.GROUP, "shaders": self.GROUP}
        profile = {"instructions": self.SOURCE["instructions"], "dpp": self.SOURCE["dpp"]}
        after = {**before, "shader_source": {"profiles": {"gfx1013": profile}}}
        self.assertIn("Not measured | 3/5 (60.0%)", progress.report(before, after))
        self.assertNotIn("gfx1013 reference", progress.report(after, after))
        invalid = {**before, "shader_source": {"profiles": {"gfx1013": {**profile, "dpp": {"total": 1, "decoded": 2}}}}}
        with self.assertRaisesRegex(ValueError, "count exceeds"):
            progress.validate_snapshot(invalid)
        invalid = {**before, "shader_source": {"profiles": {"gfx1013": {
            "instructions": {"total": 10, "decoded": 2, "translated": 9},
            "dpp": {"total": 0, "decoded": 0}}}}}
        with self.assertRaisesRegex(ValueError, "gfx1013.instructions.translated must not exceed decoded"):
            progress.validate_snapshot(invalid)
        for instructions in ({"total": 10, "decoded": 2, "translated": 2},
                             {"total": 0, "decoded": 0, "translated": 0}):
            valid = {**before, "shader_source": {"profiles": {"gfx1013": {
                "instructions": instructions, "dpp": {"total": 0, "decoded": 0}}}}}
            progress.validate_snapshot(valid)
        progress.validate_snapshot(before)

        with tempfile.TemporaryDirectory() as directory:
            baseline = Path(directory) / "baseline.json"
            candidate = Path(directory) / "candidate.json"
            baseline.write_text(json.dumps(before), encoding="utf-8")
            candidate.write_text(json.dumps(invalid), encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOLS / "progress.py"), "--compare", str(baseline), str(candidate)],
                                    capture_output=True, encoding="utf-8", timeout=15)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("translated must not exceed decoded", result.stderr)

    def test_badge_shows_decoded_over_total_and_says_what_it_measures(self):
        svg = progress.shader_source_badge(self.SOURCE)
        self.assertIn("shader forms decoded", svg)
        self.assertIn("3/5", svg)
        self.assertNotIn("100", svg)

    def test_site_files_carry_the_source_numbers_and_the_wording(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            libraries = dict(self.GROUP)
            progress.write_site(output, libraries, dict(self.GROUP), self.SOURCE)
            data = json.loads((output / "progress.json").read_text(encoding="utf-8"))
            html = (output / "progress.html").read_text(encoding="utf-8")
            badge = (output / "badge-shaders.svg").read_text(encoding="utf-8")
        self.assertEqual(data["shader_source"]["instructions"], self.SOURCE["instructions"])
        self.assertEqual(data["shader_source"]["unsupported_throws"], 3)
        self.assertNotIn("untranslated", data["shader_source"])
        self.assertIn("counted from the recompiler's code, not from playing games", html)
        self.assertIn("3/5", badge)
        self.assertNotIn("1166", html)
        self.assertNotIn("GPU shader instructions", html)
        self.assertIn("<td>VOP2</td><td>dpp16</td><td>1</td><td>0</td><td>2</td></tr>", html)

    def test_progress_map_panel_shows_the_forms_not_the_old_instruction_names(self):
        svg = progress.render(dict(self.GROUP), dict(self.GROUP), self.SOURCE)
        self.assertIn("Shader forms decoded: 60.0% (3/5)", svg)
        self.assertIn("SOP1: 1/2", svg)
        self.assertIn("VOP2 in VOP3: 2/3", svg)
        self.assertNotIn("VOP2 dpp16: 1/2", svg)
        self.assertNotIn("GPU shader instructions", svg)
        self.assertIn("GPU shader instructions", progress.render(dict(self.GROUP), dict(self.GROUP)))

    def test_still_needed_groups_names_by_form_kind(self):
        data = progress.still_needed(self.SOURCE)
        self.assertEqual(data["lists"], [
            ("Instruction forms not decoded (2)", [("SOP1", ["S_NEW"]), ("VOP2 vop3", ["V_X"])]),
            ("DPP forms not decoded (1)", [("VOP2 dpp16", ["V_Y"])]),
            ("Decoded, no translator case (3)", [("VOP2 vop3", ["V_A", "V_B"]), ("VOP2 dpp16", ["V_Z"])]),
        ])
        self.assertEqual(data["throws"], (3, [("Translation", 2), ("Recompiler", 1)]))
        self.assertEqual(data["formats"], [("Sampled", 6, 10), ("Typed buffer", 5, 10), ("Vulkan host format", 4, 10)])

    def test_still_needed_drops_empty_lists_and_says_when_none_is_left(self):
        def without(*kinds):
            return {**self.SOURCE, "forms": [{**f, **{k: [] for k in kinds}} for f in self.SOURCE["forms"]]}

        partial = without("missing")
        self.assertEqual(progress.still_needed(partial)["lists"],
                         [("Decoded, no translator case (3)", [("VOP2 vop3", ["V_A", "V_B"]), ("VOP2 dpp16", ["V_Z"])])])
        done = without("missing", "untranslated")
        self.assertEqual(progress.still_needed(done)["lists"], [("Every instruction form is decoded and translated", [])])
        for source in (partial, done):
            svg = progress.render(dict(self.GROUP), dict(self.GROUP), source)
            html = progress.summary(dict(self.GROUP), dict(self.GROUP), source)
            for output in (svg, html):
                self.assertNotIn("not decoded (0)", output)
                self.assertNotIn(">none<", output)
                self.assertNotIn("None.", output)
        self.assertIn("<h4>Every instruction form is decoded and translated</h4>", html)
        self.assertIn(">Every instruction form is decoded and translated</text>", svg)

    def panel(self, svg):
        rows = re.findall(r'<rect x="([\d.]+)" y="([\d.]+)" width="([\d.]+)" height="14" fill="(#[0-9a-f]{6})"/>', svg)
        texts = re.findall(r'<text x="([\d.]+)" y="([\d.]+)" font-family="[\w-]+" font-size="\d+" fill="#ffffff" text-anchor="(\w+)">([^<]*)</text>', svg)
        return [(float(x), float(y), float(w), fill) for x, y, w, fill in rows], [(float(x), float(y), anchor, value) for x, y, anchor, value in texts]

    def test_still_needed_panel_starts_below_both_shader_maps(self):
        profile = {key: self.SOURCE[key] for key in ("instructions", "dpp", "forms", "untranslated")}
        both = {**self.SOURCE, "profiles": {"gfx1013": {"isa": "LLVM gfx1013 reference", **profile}}}

        def heading_y(svg, title):
            return float(re.search(r'<text x="[^"]+" y="([^"]+)"[^>]*>' + re.escape(title), svg).group(1))

        for source, offset in ((both, 0.0), (self.SOURCE, float(progress.HEADER + progress.MAP_HEIGHT))):
            svg = progress.render(dict(self.GROUP), dict(self.GROUP), source)
            self.assertEqual(heading_y(svg, "Unsupported-throw sites by area") - heading_y(svg, "Instruction forms still needed"), offset)

    def test_still_needed_panel_lists_names_and_draws_the_bars(self):
        svg = progress.render(dict(self.GROUP), dict(self.GROUP), self.SOURCE)
        bars, texts = self.panel(svg)
        values = [t[3] for t in texts] + re.findall(r'paint-order="stroke">([^<]*)</text>', svg)
        for expected in ("Unsupported-throw sites by area (3)", "Instruction forms still needed", "Image formats (of 10)",
                         "Instruction forms not decoded (2)", "S_NEW", "V_X", "DPP forms not decoded (1)", "V_Y",
                         "Decoded, no translator case (3)", "V_A, V_B", "V_Z", "Translation", "Recompiler",
                         "Sampled", "6/10", "Typed buffer", "5/10", "Vulkan host format", "4/10",
                         "Still needed (counted from the code, not from playing games)"):
            self.assertIn(expected, values)
        self.assertRegex(svg, r'viewBox="0 0 1000 (\d+)" width="1000" height="\1"')
        track = 495 - 170 - 64 - 8
        fills = {color: [w for x, y, w, c in bars if c == color] for color in ("#d29922", "#2ea043")}
        self.assertEqual(fills["#d29922"], [round(track * 2 / 3, 2), round(track * 1 / 3, 2)])
        self.assertEqual(fills["#2ea043"], [round(track * 6 / 10, 2), round(track * 5 / 10, 2), round(track * 4 / 10, 2)])
        tracks = [(x, y) for x, y, w, c in bars if c == "#6e7681" and w == track]
        self.assertEqual(len(tracks), 5)
        left = [t for t in texts if t[0] < 500]
        for x, y, anchor, value in texts:
            for bx, by, bw, color in bars:
                if color == "#6e7681" and bw == track:
                    self.assertFalse(bx <= x <= bx + bw and by <= y - 3 <= by + 14, f"{value!r} drawn over a bar")
        counts = [t for t in left if t[2] == "end"]
        self.assertEqual([t[3] for t in counts], ["2", "1", "6/10", "5/10", "4/10"])
        self.assertTrue(all(t[0] == 491 for t in counts))

    def test_still_needed_panel_ignores_the_shared_palette(self):
        import shutil
        svg = progress.render(dict(self.GROUP), dict(self.GROUP), self.SOURCE)
        panel = svg[svg.index("Unsupported-throw sites by area"):]
        source = (TOOLS / "progress.py").read_text(encoding="utf-8")
        recolored_source = re.sub(r"^(DONE_COLOR, TODO_COLOR\b.*)$", lambda m: m.group(1) + '\nDONE_COLOR, TODO_COLOR = "#00ff00", "#da3633"', source, count=1, flags=re.M)
        self.assertNotEqual(recolored_source, source)
        with tempfile.TemporaryDirectory() as directory:
            for module in TOOLS.glob("*.py"):
                shutil.copy(module, Path(directory) / module.name)
            (Path(directory) / "progress.py").write_text(recolored_source, encoding="utf-8")
            spec = importlib.util.spec_from_file_location("anyps5_progress_palette", Path(directory) / "progress.py")
            recolored = importlib.util.module_from_spec(spec)
            sys.modules[spec.name] = recolored
            spec.loader.exec_module(recolored)
            other = recolored.render(dict(self.GROUP), dict(self.GROUP), self.SOURCE)
        self.assertEqual(other[other.index("Unsupported-throw sites by area"):], panel)
        self.assertNotIn("#da3633", panel)
        self.assertNotIn("#00ff00", panel)

    def test_still_needed_html_scales_to_the_totals_and_keeps_labels_beside_the_bars(self):
        html = progress.summary(dict(self.GROUP), dict(self.GROUP), self.SOURCE)
        for expected in ("<h2>Still needed</h2>", "<code>S_NEW</code>", "<code>V_A, V_B</code>", '<div class="cols">'):
            self.assertIn(expected, html)
        throws = re.findall(r'<td>(Translation|Recompiler)</td><td><div class="bar"><i style="width:([\d.]+)%;background:#d29922"></i></div></td><td class="n">(\d+)</td>', html)
        self.assertEqual(throws, [("Translation", "66.67", "2"), ("Recompiler", "33.33", "1")])
        formats = re.findall(r'<td>(Sampled|Typed buffer|Vulkan host format)</td><td><div class="bar"><i style="width:([\d.]+)%;background:#2ea043"></i></div></td><td class="n">(\d+/10)</td>', html)
        self.assertEqual(formats, [("Sampled", "60.00", "6/10"), ("Typed buffer", "50.00", "5/10"), ("Vulkan host format", "40.00", "4/10")])
        self.assertEqual(re.findall(r"\.bar\{background:(#[0-9a-f]+)", html), ["#6e7681"])
        section = re.search(r"<h2>Still needed</h2>.*?</div>\n</div>", html, re.S).group(0)
        self.assertNotIn("#da3633", section)

    def test_without_source_numbers_the_old_files_are_written(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "site"
            progress.write_site(output, dict(self.GROUP), dict(self.GROUP))
            data = json.loads((output / "progress.json").read_text(encoding="utf-8"))
        self.assertEqual(set(data), {"libraries", "shaders"})

    def fake_root(self, directory):
        root = Path(directory) / "source"
        (root / "core/libs/prx").mkdir(parents=True)
        opcodes = root / "core/shader/recompiler/RdnaDecoder/include/RdnaDecoder/RdnaOpcode.hpp"
        opcodes.parent.mkdir(parents=True)
        opcodes.write_text("enum class RdnaOpcode {\n    SEndpgm,\n};\n", encoding="utf-8")
        return root

    def run_main(self, *argv):
        import io
        from contextlib import redirect_stderr, redirect_stdout
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            try:
                code = progress.main(list(argv))
            except SystemExit as raised:
                code = raised.code
        return code, out.getvalue(), err.getvalue()

    def test_unreadable_recompiler_leaves_the_numbers_out_unless_required(self):
        with tempfile.TemporaryDirectory() as directory:
            root = self.fake_root(directory)
            code, out, err = self.run_main("--root", str(root), "--json")
            self.assertEqual(code, 0)
            self.assertNotIn("shader_source", json.loads(out))
            self.assertIn("no SOP1 opcode table", err)
            code, out, err = self.run_main("--root", str(root), "--json", "--require-shader-source")
            self.assertEqual(code, 2)
            self.assertEqual(out, "")
            self.assertIn("no SOP1 opcode table", err)


class StripCommentsTests(unittest.TestCase):
    def test_strip_comments_blanks_comments_and_keeps_strings(self):
        source = 'int a; // gone\n/* gone too */ int b; const char* s = "// kept";\n'
        cleaned = shader_scan.strip_comments(source)
        self.assertIn("int a;", cleaned)
        self.assertIn("int b;", cleaned)
        self.assertNotIn("gone", cleaned)
        self.assertIn('"// kept"', cleaned)
        self.assertEqual(cleaned.count("\n"), source.count("\n"))


class SkipLiteralTests(unittest.TestCase):
    def test_skip_literal_honours_escapes(self):
        source = 'x"ab\\"c"y'
        self.assertEqual(source[shader_scan.skip_literal(source, 1)], '"')
        self.assertEqual(shader_scan.skip_literal(source, 1), len(source) - 2)


class FunctionBodyTests(unittest.TestCase):
    def test_function_body_returns_text_between_braces(self):
        source = "int f(int x) { return 1; }\nint g() { }\n"
        self.assertEqual(shader_scan.function_body(source, "f"), " return 1; ")
        self.assertIsNone(shader_scan.function_body(source, "missing"))


class ArrayAndCaseTests(unittest.TestCase):
    def test_array_body_and_case_names(self):
        source = "static const int arr[] = { 1, 2 };"
        self.assertEqual(shader_scan.array_body(source, "arr"), " 1, 2 ")
        body = "case Kind::A: case Kind::B: case Other::C:"
        self.assertEqual(shader_scan.case_names(body, "Kind"), {"A", "B"})
class ValueHelperTests(unittest.TestCase):
    def test_need_returns_a_value_and_refuses_none(self):
        self.assertEqual(shader_scan.need(3, "count"), 3)
        with self.assertRaisesRegex(shader_scan.ScanError, "no count"):
            shader_scan.need(None, "count")

    def test_throw_areas_counts_sites_by_first_path_part_most_first(self):
        sites = [{"file": "a/x.cpp"}, {"file": "a/y.cpp"}, {"file": "b.cpp"}]
        self.assertEqual(shader_scan.throw_areas(sites),
                         [{"name": "a", "count": 2}, {"name": "Recompiler", "count": 1}])

    def test_classify_maps_flat_and_own_encoding_tags(self):
        self.assertEqual(shader_scan.classify("ENC_FLAT_GLBL", "x"), ("GLOBAL", "base"))
        self.assertEqual(shader_scan.classify("ENC_FLAT_SCRATCH", "x"), ("SCRATCH", "base"))
        self.assertEqual(shader_scan.classify("ENC_SMEM", "x"), ("SMEM", "base"))
        self.assertIsNone(shader_scan.classify("OTHER", "x"))

    def test_classify_reads_dpp_forms_of_vector_encodings(self):
        self.assertEqual(shader_scan.classify("VOP2_VOP_DPP16", "x"), ("VOP2", "dpp16"))
        self.assertEqual(shader_scan.classify("VOPC_VOP_DPP8", "x"), ("VOPC", "dpp8"))
class BodyAfterTests(unittest.TestCase):
    def test_body_after_returns_the_text_between_the_matching_braces(self):
        self.assertEqual(shader_scan.body_after('int f() { return 1; }', re.compile(r'int f\(\)')), ' return 1; ')
        self.assertEqual(shader_scan.body_after('int f() { if (a) { b(); } }', re.compile(r'int f\(\)')), ' if (a) { b(); } ')

    def test_body_after_is_none_without_a_header_or_a_body(self):
        self.assertIsNone(shader_scan.body_after('int g();', re.compile(r'int g\(\)')))
        self.assertIsNone(shader_scan.body_after('x', re.compile(r'int h\(')))


if __name__ == "__main__":
    unittest.main()
