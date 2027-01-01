"""Check the macOS TLS scan against decodings that start inside another instruction."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_macos_output import MachO
from test_tls_function_coverage import TLS_LOAD, add_alias, make_image


def convert(relinker, directory, name, image):
    source = Path(directory) / f"{name}.elf"
    output = Path(directory) / name
    source.write_bytes(bytes(image))
    result = subprocess.run([str(relinker), "--macos", "--skip-sce-module", str(source), str(output)],
                            capture_output=True, text=True, timeout=60)
    return result, output


def check_split_function(relinker, directory):
    immediate = bytes.fromhex("48 b9 00 00 00 65 2e 62 69 6e")
    body = TLS_LOAD + bytes.fromhex("eb 00 8b 40 f0") + immediate + b"\xc3" * 8
    image = add_alias(make_image("register", "symbol", 0x55, body), 0x0c, 0x1256)
    result, output = convert(relinker, directory, "function-begins-inside-instruction", image)
    if result.returncode != 0:
        raise SystemExit(f"function-begins-inside-instruction: relinker failed: {result.stdout}{result.stderr}")
    data = output.read_bytes()
    code = b"".join(data[lo:hi] for lo, hi in MachO(data).executable_ranges())
    if immediate not in code:
        raise SystemExit("function-begins-inside-instruction: the instruction around the GS-prefixed decoding changed")


def check_fs_prefix_inside_instruction(relinker, directory):
    instruction = bytes.fromhex("48 c7 c0 64 fe c0 90")
    image = make_image("register", "unwind")
    image[0x1209:0x1210] = instruction
    image[0x1210:0x1215] = b"\xe8" + struct.pack("<i", 0x120C - 0x1215)
    result, output = convert(relinker, directory, "fs-prefix-inside-instruction", image)
    if result.returncode != 0:
        raise SystemExit(f"fs-prefix-inside-instruction: relinker failed: {result.stdout}{result.stderr}")
    data = output.read_bytes()
    code = b"".join(data[lo:hi] for lo, hi in MachO(data).executable_ranges())
    if instruction not in code:
        raise SystemExit("fs-prefix-inside-instruction: the instruction around the FS-prefixed decoding changed")


def check_fs_prefix_at_instruction_start_refused(relinker, directory):
    image = make_image("register", "unwind", body=TLS_LOAD + bytes.fromhex("64 fe c0 c3"))
    result, output = convert(relinker, directory, "fs-prefix-at-start", image)
    if result.returncode != 2 or "Unsupported macOS guest TLS instruction" not in result.stderr or output.exists():
        raise SystemExit(f"fs-prefix-at-start: not refused: {result.stdout}{result.stderr}")


def check_gs_access_rewritten(relinker, directory):
    instruction = bytes.fromhex("65 48 8b 04 25 28 00 00 00")
    result, output = convert(relinker, directory, "gs-access", make_image("register", "unwind", body=instruction + b"\xc3"))
    if result.returncode != 0:
        raise SystemExit(f"gs-access: relinker failed: {result.stdout}{result.stderr}")
    data = output.read_bytes()
    code = b"".join(data[lo:hi] for lo, hi in MachO(data).executable_ranges())
    padding = b"\x90" * (len(instruction) - 5) + b"\xc3"
    if instruction in code or not any(code[at - 5] == 0xe9 for at in range(5, len(code)) if code.startswith(padding, at)):
        raise SystemExit("gs-access: a GS access at an instruction start was not rewritten")


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-macos-tls-overlap-") as directory:
        check_split_function(relinker, directory)
        check_fs_prefix_inside_instruction(relinker, directory)
        check_fs_prefix_at_instruction_start_refused(relinker, directory)
        check_gs_access_rewritten(relinker, directory)
    print("macOS TLS overlap checks passed")


if __name__ == "__main__":
    main()
