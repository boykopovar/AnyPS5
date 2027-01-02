import argparse
import difflib
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "core/shader/recompiler/tests/DecoderLlvmReference.hpp"
OPCODES = ROOT / "core/shader/recompiler/RdnaDecoder/include/RdnaDecoder/RdnaOpcode.hpp"
TARGET = ("-triple=amdgcn", "-mcpu=gfx1013", "-mattr=+wavefrontsize32,-wavefrontsize64")
ENTRY = re.compile(r'\{Op::(\w+), \d+u, \{([^}]*)\}, "((?:\\.|[^"\\])*)"(?:, "([^"]*)")?\},')
SOURCE = re.compile(r'Source = "([^"]*)"')
RENAMED = {
    "image_sample_lz": "ImageSample",
    "s_addk_i32": "SAddI32",
    "s_setkill": "SEndpgm",
    "s_ttracedata_imm": "STtracedata",
    "v_add_co_ci_u32": "VAddcU32",
    "v_add_co_u32": "VAddI32",
    "v_fma_mix_f32": "VFmaF32",
    "v_fma_mixhi_f16": "VMadMixhiF16",
    "v_fma_mixlo_f16": "VMadMixloF16",
    "v_fmaak_f32": "VMadakF32",
    "v_fmac_f32": "VMacF32",
    "v_fmamk_f32": "VMadmkF32",
    "v_sub_co_u32": "VSubI32",
    "v_subrev_co_u32": "VSubrevI32",
}
SHARED = (("image_sample_", "ImageSample"), ("s_cbranch_cdbg", "SCbranchCdbg"), ("s_endpgm_", "SEndpgm"), ("s_waitcnt_", "SWaitcnt"))
RESPELLED = (("global_", "flat_"), ("s_cmpk_", "s_cmp_"), ("scratch_", "flat_"))


class TableError(Exception):
    pass


def opcode_names(text):
    match = re.search(r"enum class RdnaOpcode[^{]*\{(.*?)\};", text, re.S)
    if match is None:
        raise TableError("missing RdnaOpcode enum")
    body = match.group(1)
    return {name for entry in body.split(",") if (name := entry.partition("=")[0].strip())}


def opcode_name(mnemonic, names):
    base = re.sub(r"_(e32|e64|sdwa|dpp)$", "", mnemonic)
    spellings = [base, *(new + base[len(old):] for old, new in RESPELLED if base.startswith(old))]
    candidates = [RENAMED[base]] if base in RENAMED else ["".join(part[:1].upper() + part[1:] for part in spelling.split("_")) for spelling in spellings]
    candidates += [name for prefix, name in SHARED if base.startswith(prefix)]
    found = next((name for name in candidates if name in names), None)
    if found is None:
        raise TableError(f"no RdnaOpcode for {mnemonic}")
    return found


def parse(text):
    head, start, rest = text.partition("LlvmReadings[] = {\n")
    body, end, _ = rest.partition("};\n")
    if not start or not end:
        raise TableError("cannot locate LlvmReadings initializer")
    entries = []
    for number, row in enumerate(body.splitlines(), head.count("\n") + 2):
        if not row.strip():
            continue
        match = ENTRY.fullmatch(row.strip())
        if not match:
            raise TableError(f"invalid LlvmReadings entry on line {number}")
        op, words, line, ignored = match.groups("")
        try:
            encoded = tuple(int(word.strip(" u"), 16) for word in words.split(","))
        except ValueError as error:
            raise TableError(f"invalid LlvmReadings word on line {number}") from error
        entries.append((op, encoded, line.replace('\\"', '"'), ignored))
    return entries


def render(text, source, entries):
    lines = []
    for op, words, line, ignored in entries:
        quoted = line.replace('"', '\\"')
        encoded = ", ".join(f"0x{word:08x}u" for word in words)
        lines.append(f'    {{Op::{op}, {len(words)}u, {{{encoded}}}, "{quoted}"{f", {chr(34)}{ignored}{chr(34)}" if ignored else ""}}},\n')
    head, marker, rest = text.partition("LlvmReadings[] = {\n")
    if not marker:
        raise TableError("missing LlvmReadings table start")
    _, marker, suffix = rest.partition("};\n")
    if not marker:
        raise TableError("missing LlvmReadings table end")
    tail = marker + suffix
    if SOURCE.search(head) is None:
        raise TableError("missing Source marker")
    return SOURCE.sub(lambda match: f'Source = "{source}"', head) + "LlvmReadings[] = {\n" + "".join(lines) + tail


def encodings(output):
    found = []
    for line_number, line in enumerate(output.splitlines(), 1):
        match = re.match(r"\s*(.*?)\s*(?:;|//) encoding: \[(.*)\]", line)
        if match:
            instruction = " ".join(match.group(1).split())
            try:
                code = bytes(int(byte, 16) for byte in match.group(2).split(","))
            except ValueError as error:
                raise TableError(f"invalid LLVM encoding for '{instruction}' on output line {line_number}") from error
            if not code or len(code) % 4 or len(code) > 20:
                raise TableError(f"LLVM encoding for '{instruction}' on output line {line_number} has {len(code)} bytes; expected one to five complete 32-bit words")
            found.append((instruction, tuple(int.from_bytes(code[at:at + 4], "little") for at in range(0, len(code), 4))))
    return found


def run_llvm(program, arguments, lines):
    result = subprocess.run([program, *arguments, *TARGET, "-show-encoding"], input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", errors="replace")
    if result.returncode != 0 or "error:" in result.stderr:
        raise TableError(result.stderr.strip() or f"{program} exited with {result.returncode}")
    return encodings(result.stdout)


def encode(texts, run):
    assembled = [words for _, words in run((), texts)]
    if len(assembled) != len(texts):
        raise TableError(f"{len(texts)} instructions assembled to {len(assembled)}")
    read = run(("--disassemble",), [",".join(f"0x{byte:02x}" for word in words for byte in word.to_bytes(4, "little")) for words in assembled])
    if len(read) != len(texts):
        raise TableError(f"{len(texts)} instructions disassembled to {len(read)}")
    for text, words, again in zip(texts, assembled, read):
        if again != (text, words):
            raise TableError(f"LLVM reads its own encoding of '{text}' as '{again[0]}'")
    return assembled


def regenerate(text, names, source, run, added=()):
    annotations = {}
    for match in ENTRY.finditer(text):
        instruction = match.group(3).replace('\\"', '"')
        annotation = match.group(4) or ""
        line_number = text.count("\n", 0, match.start()) + 1
        previous = annotations.get(instruction)
        if previous is not None and previous[0] != annotation:
            raise TableError(f"conflicting ignored fields for '{instruction}' on lines {previous[1]} and {line_number}")
        annotations[instruction] = (annotation, line_number)
    ignored = {line: words for _, _, line, words in parse(text)}
    texts = sorted({*ignored, *added}, key=lambda line: (line.split(" ")[0], line))
    return render(text, source, [(opcode_name(line.split(" ")[0], names), words, line, ignored.get(line, "")) for line, words in zip(texts, encode(texts, run))])


def main():
    parser = argparse.ArgumentParser(description="Rebuilds the words and opcodes of DecoderLlvmReference.hpp from its instruction texts with llvm-mc.")
    parser.add_argument("--llvm-mc", default="llvm-mc", help="llvm-mc program")
    parser.add_argument("--check", action="store_true", help="fail if the header differs instead of writing it")
    parser.add_argument("--add", action="append", default=[], metavar="TEXT", help="add an instruction as llvm-mc prints it")
    options = parser.parse_args()
    try:
        text = HEADER.read_text(encoding="utf-8")
        version_output = subprocess.run([options.llvm_mc, "--version"], capture_output=True, text=True, encoding="utf-8", errors="replace", check=True).stdout
        version_match = re.search(r"LLVM version (\S+)", version_output)
        if version_match is None:
            version_line = next((line.strip() for line in version_output.splitlines() if line.strip()), "<empty output>")
            raise TableError(f"{options.llvm_mc}: unrecognized version line: {version_line}")
        version = version_match.group(1)
        source = f"llvm-mc {version} --disassemble {' '.join(TARGET)}"
        names = opcode_names(OPCODES.read_text(encoding="utf-8"))
        new = regenerate(text, names, source, lambda arguments, lines: run_llvm(options.llvm_mc, arguments, lines), options.add)
    except (OSError, UnicodeError, TableError, subprocess.CalledProcessError) as error:
        sys.exit(f"decoder_reference: {error}")
    if options.check:
        if new != text:
            diff = list(difflib.unified_diff(text.splitlines(), new.splitlines(), fromfile=HEADER.name,
                                             tofile=f"{HEADER.name} (generated)", n=3, lineterm=""))
            limit = 60
            if len(diff) > limit:
                diff = [*diff[:limit], f"... {len(diff) - limit} additional diff lines omitted"]
            sys.exit("\n".join([*diff, f"{HEADER.name} differs from what llvm-mc {version} gives"]))
    elif new != text:
        HEADER.write_text(new, encoding="utf-8", newline="\n")
    print(f"{len(parse(new))} instructions, llvm-mc {version}")


if __name__ == "__main__":
    main()
