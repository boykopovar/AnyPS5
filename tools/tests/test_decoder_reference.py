import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import decoder_reference as tool

HEADER = tool.HEADER.read_text(encoding="utf-8")
NAMES = tool.opcode_names(tool.OPCODES.read_text(encoding="utf-8"))


class FakeLlvm:
    def __init__(self, words, misread=None):
        self.words = words
        self.misread = misread or {}

    def __call__(self, arguments, lines):
        if not arguments:
            return [(line, self.words[line]) for line in lines]
        texts = {",".join(f"0x{byte:02x}" for word in words for byte in word.to_bytes(4, "little")): (text, words) for text, words in self.words.items()}
        return [(self.misread.get(texts[line][0], texts[line][0]), texts[line][1]) for line in lines]


class DecoderReferenceTests(unittest.TestCase):
    def test_every_opcode_follows_from_the_mnemonic(self):
        entries = tool.parse(HEADER)
        self.assertGreater(len(entries), 1900)
        wrong = [(op, text) for op, _, text, _ in entries if op != tool.opcode_name(text.split(" ")[0], NAMES)]
        self.assertEqual(wrong, [])

    def test_header_is_in_generated_form(self):
        source = tool.SOURCE.search(HEADER).group(1)
        self.assertEqual(HEADER.count("{Op::"), len(tool.parse(HEADER)))
        self.assertEqual(tool.render(HEADER, source, tool.parse(HEADER)), HEADER)
        words = {text: words for _, words, text, _ in tool.parse(HEADER)}
        self.assertEqual(tool.regenerate(HEADER, NAMES, source, FakeLlvm(words)), HEADER)

    def test_regeneration_preserves_reindented_reading(self):
        words = {text: words for _, words, text, _ in tool.parse(HEADER)}
        edited = HEADER.replace("    {Op::", "  {Op::", 1)
        regenerated = tool.regenerate(edited, NAMES, tool.SOURCE.search(HEADER).group(1), FakeLlvm(words))
        self.assertEqual(len(tool.parse(regenerated)), len(words))
        self.assertEqual(regenerated, HEADER)

    def test_regeneration_rejects_unparsed_reading(self):
        entries = tool.parse(HEADER)
        words = {text: words for _, words, text, _ in entries}
        edited = HEADER.replace("{Op::" + entries[1][0], "{Op ::" + entries[1][0], 1)
        with self.assertRaisesRegex(tool.TableError, "LlvmReadings"):
            tool.regenerate(edited, NAMES, "llvm", FakeLlvm(words))

    def test_wrong_words_and_opcodes_are_replaced(self):
        words = {text: words for _, words, text, _ in tool.parse(HEADER)}
        op, encoded, text, _ = tool.parse(HEADER)[0]
        damaged = HEADER.replace(f"0x{encoded[0]:08x}u", f"0x{encoded[0] ^ 1:08x}u", 1).replace("{Op::" + op + ",", "{Op::SNop,", 1)
        self.assertNotEqual(damaged, HEADER)
        self.assertEqual(tool.regenerate(damaged, NAMES, tool.SOURCE.search(HEADER).group(1), FakeLlvm(words)), HEADER)

    def test_added_text_is_sorted_and_ignored_words_stay(self):
        words = {text: words for _, words, text, _ in tool.parse(HEADER)}
        words["s_nop 0"] = (0xBF800000,)
        entries = tool.parse(tool.regenerate(HEADER, NAMES, "llvm", FakeLlvm(words), ["s_nop 0"]))
        self.assertIn(("SNop", (0xBF800000,), "s_nop 0", ""), entries)
        self.assertEqual({entry for entry in entries if entry[3]}, {entry for entry in tool.parse(HEADER) if entry[3]})
        self.assertEqual([entry[2].split(" ")[0] for entry in entries], sorted(entry[2].split(" ")[0] for entry in entries))
        existing = tool.parse(HEADER)[0][2]
        source = tool.SOURCE.search(HEADER).group(1)
        self.assertEqual(tool.regenerate(HEADER, NAMES, source, FakeLlvm(words), [existing, existing]), HEADER)

    def test_conflicting_annotations_name_both_entries_before_assembling(self):
        text = ('Source = "old"\nLlvmReadings[] = {\n'
                '    {Op::SNop, 1u, {0xbf800000u}, "s_nop 0", "ignored-one"},\n'
                '    {Op::SNop, 1u, {0xbf800000u}, "s_nop 0", "ignored-two"},\n};\n')
        run = mock.Mock()
        with self.assertRaisesRegex(tool.TableError, "s_nop 0.*lines 3 and 4"):
            tool.regenerate(text, {"SNop"}, "llvm", run)
        run.assert_not_called()

    def test_text_that_llvm_misreads_is_refused(self):
        text = "v_fmaak_f32 v118, v115, v127, 0xc1"
        misread = FakeLlvm({text: (0x5AECFF73, 0xC1)}, {text: "v_fmaak_f32 v118, v115, v127, 0xffffffff"})
        with self.assertRaisesRegex(tool.TableError, "reads its own encoding"):
            tool.encode([text], misread)

    def test_unknown_mnemonic_is_refused(self):
        with self.assertRaisesRegex(tool.TableError, "no RdnaOpcode for v_unknown_f32"):
            tool.opcode_name("v_unknown_f32", NAMES)

    def test_encodings_are_read_from_llvm_output(self):
        output = "\t.text\n\tds_add_u32 v1, v2 offset:4 ; encoding: [0x04,0x00,0x00,0xd8,0x01,0x02,0x00,0x00]\n"
        self.assertEqual(tool.encodings(output), [("ds_add_u32 v1, v2 offset:4", (0xD8000004, 0x00000201))])


if __name__ == "__main__":
    unittest.main()
