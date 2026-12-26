"""Check nid_patcher on small byte-built Mach-O dylibs: the export trie, the chained imports and what it refuses."""

import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from test_symbol_versions import find_patcher, PATCHER

SUFFIX = bytes([0x51, 0x8D, 0x64, 0xA6, 0x35, 0xDE, 0xD8, 0xC1, 0xE6, 0xB0, 0x39, 0xB1, 0xC3, 0xE5, 0x52, 0x30])
BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"

LC_SEGMENT_64 = 0x19
LC_LOAD_DYLIB = 0x0C
LC_CODE_SIGNATURE = 0x1D
LC_DYLD_INFO_ONLY = 0x80000022
LC_DYLD_EXPORTS_TRIE = 0x80000033
LC_DYLD_CHAINED_FIXUPS = 0x80000034
EXPORT_WEAK = 0x04
PAGE = 0x1000


def nid(name):
    digest = hashlib.sha1(name.encode() + SUFFIX).digest()
    reversed_bytes = digest[:8][::-1]
    text = ""
    for index in (0, 3):
        triple = (reversed_bytes[index] << 16) | (reversed_bytes[index + 1] << 8) | reversed_bytes[index + 2]
        text += BASE64[(triple >> 18) & 63] + BASE64[(triple >> 12) & 63] + BASE64[(triple >> 6) & 63] + BASE64[triple & 63]
    tail = (reversed_bytes[6] << 16) | (reversed_bytes[7] << 8)
    return text + BASE64[(tail >> 18) & 63] + BASE64[(tail >> 12) & 63] + BASE64[(tail >> 6) & 63]


def uleb(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def read_uleb(data, position):
    value = shift = 0
    while True:
        byte = data[position]
        position += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, position
        shift += 7


def build_trie(entries):
    offsets = [0] * len(entries)
    for _ in range(8):
        root = bytearray(b"\0") + bytes([len(entries)])
        for (name, _, _), offset in zip(entries, offsets):
            root += name.encode() + b"\0" + uleb(offset)
        nodes = []
        for name, flags, address in entries:
            terminal = uleb(flags) + uleb(address)
            nodes.append(uleb(len(terminal)) + terminal + b"\0")
        position, expected = len(root), []
        for node in nodes:
            expected.append(position)
            position += len(node)
        if expected == offsets:
            break
        offsets = expected
    trie = bytes(root) + b"".join(nodes)
    return trie + bytes(-len(trie) % 8)


def parse_trie(data, start, size):
    found = {}

    def walk(node, prefix):
        position = start + node
        terminal, position = read_uleb(data, position)
        children = position + terminal
        if terminal:
            flags, position = read_uleb(data, position)
            address, position = read_uleb(data, position)
            found[prefix] = (flags, address)
        count = data[children]
        position = children + 1
        for _ in range(count):
            end = data.index(0, position)
            label = data[position:end].decode()
            child, position = read_uleb(data, end + 1)
            walk(child, prefix + label)

    if size:
        walk(0, "")
    return found


def build_fixups(imports):
    symbols = bytearray(b"\0")
    entries = []
    for name, ordinal in imports:
        entries.append(ordinal | (len(symbols) << 9))
        symbols += name.encode() + b"\0"
    imports_offset = 32
    header = struct.pack("<7I", 0, 28, imports_offset, imports_offset + 4 * len(imports), len(imports), 1, 0)
    blob = header + struct.pack("<I", 0) + b"".join(struct.pack("<I", entry) for entry in entries) + bytes(symbols)
    return blob + bytes(-len(blob) % 8)


def dylib_command(path):
    name = path.encode() + b"\0"
    size = (24 + len(name) + 7) & ~7
    return struct.pack("<IIIIII", LC_LOAD_DYLIB, size, 24, 2, 0x10000, 0x10000) + name.ljust(size - 24, b"\0")


def build_dylib(exports, imports, signed=False, bind_opcodes=False, trie=None):
    trie = build_trie(exports) if trie is None else trie
    fixups = build_fixups(imports)
    linkedit = bytearray(trie + fixups)
    trie_command = (struct.pack("<IIII", LC_DYLD_EXPORTS_TRIE, 16, PAGE, len(trie)))
    fixups_command = struct.pack("<IIII", LC_DYLD_CHAINED_FIXUPS, 16, PAGE + len(trie), len(fixups))
    if bind_opcodes:
        trie_command = struct.pack("<IIIIIIIIIIII", LC_DYLD_INFO_ONLY, 48, 0, 0, PAGE, 8, 0, 0, 0, 0, PAGE, len(trie))
    extra = [trie_command, fixups_command, dylib_command("@rpath/libkernel.prx"), dylib_command("/usr/lib/libSystem.B.dylib")]
    if signed:
        extra.append(struct.pack("<IIII", LC_CODE_SIGNATURE, 16, PAGE + len(linkedit), 0))
    text = struct.pack("<II16sQQQQiiII", LC_SEGMENT_64, 72, b"__TEXT", 0, PAGE, 0, PAGE, 5, 5, 0, 0)
    link = struct.pack("<II16sQQQQiiII", LC_SEGMENT_64, 72, b"__LINKEDIT", PAGE, PAGE, PAGE, len(linkedit), 1, 1, 0, 0)
    body = text + link + b"".join(extra)
    header = struct.pack("<IIIIIIII", 0xFEEDFACF, 0x01000007, 3, 6, 2 + len(extra), len(body), 0, 0)
    image = bytearray(header + body)
    image += bytes(PAGE - len(image))
    image += linkedit
    return bytes(image)


def command_fields(data):
    offset, found = 32, {}
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        cmd, size = struct.unpack_from("<II", data, offset)
        found.setdefault(cmd, []).append(offset)
        offset += size
    return found


def segment(data, name):
    for offset in command_fields(data)[LC_SEGMENT_64]:
        fields = struct.unpack_from("<16sQQQQ", data, offset + 8)
        if fields[0].rstrip(b"\0").decode() == name:
            return offset, fields[1:]
    raise AssertionError(name)


def chained_imports(data):
    offset = command_fields(data)[LC_DYLD_CHAINED_FIXUPS][0]
    base, size = struct.unpack_from("<II", data, offset + 8)
    _, _, imports_offset, symbols_offset, count, _, _ = struct.unpack_from("<7I", data, base)
    result = []
    for index in range(count):
        raw, = struct.unpack_from("<I", data, base + imports_offset + 4 * index)
        start = base + symbols_offset + (raw >> 9)
        result.append((data[start:data.index(0, start)].decode(), raw & 0xFF))
    return result


def patch(patcher, directory, name, image):
    path = Path(directory) / name
    path.write_bytes(image)
    result = subprocess.run([str(patcher), "libtest", str(path)], capture_output=True, text=True, timeout=30)
    return result, path


def exports_of(data):
    offset = command_fields(data)[LC_DYLD_EXPORTS_TRIE][0]
    start, size = struct.unpack_from("<II", data, offset + 8)
    return parse_trie(data, start, size)


def check_shrinking(patcher, directory):
    exports = [("_puts_nid_postfix", 0, 0x100), ("_exit_nid_postfix", 0, 0x108), ("_weak_inline", EXPORT_WEAK, 0x110)]
    imports = [("_malloc", 2), ("_puts_nid_postfix", 1), ("_sceKernelFoo", 1), ("_helper", 1), ("_exit_nid_postfix", 2)]
    result, path = patch(patcher, directory, "shrink.dylib", build_dylib(exports, imports))
    assert result.returncode == 0, (result.stdout, result.stderr)
    data = path.read_bytes()
    assert exports_of(data) == {"_" + nid("puts"): (0, 0x100), "_" + nid("exit"): (0, 0x108), "_weak_inline": (EXPORT_WEAK, 0x110)}, exports_of(data)
    assert chained_imports(data) == [("_malloc", 2), ("_" + nid("puts"), 1), ("_" + nid("sceKernelFoo"), 1), ("_helper", 1), ("_exit_nid_postfix", 2)], chained_imports(data)
    assert len(data) == len(build_dylib(exports, imports)), "the image changed size"


def check_growing(patcher, directory):
    original = build_dylib([("_ab", 0, 0x100), ("_cd", 0, 0x108)], [])
    result, path = patch(patcher, directory, "grow.dylib", original)
    assert result.returncode == 0, (result.stdout, result.stderr)
    data = path.read_bytes()
    assert exports_of(data) == {"_" + nid("ab"): (0, 0x100), "_" + nid("cd"): (0, 0x108)}, exports_of(data)
    offset, (vmaddr, vmsize, fileoff, filesize) = segment(data, "__LINKEDIT")
    assert fileoff + filesize == len(data) and vmsize >= filesize and len(data) > len(original), (fileoff, filesize, len(data))
    trie_offset, trie_size = struct.unpack_from("<II", data, command_fields(data)[LC_DYLD_EXPORTS_TRIE][0] + 8)
    assert trie_offset >= len(original) and trie_offset + trie_size <= len(data) and trie_offset % 8 == 0, (trie_offset, trie_size)


def check_preserved(patcher, directory):
    reference = Path(directory) / "reference.dylib"
    reference.write_bytes(build_dylib([("_puts", 0, 0x100)], []))
    path = Path(directory) / "preserve.dylib"
    path.write_bytes(build_dylib([("_puts_nid_postfix", 0, 0x100), ("_exit_nid_postfix", 0, 0x108)], []))
    result = subprocess.run([str(patcher), "libtest", "--preserve-exports", str(reference), str(path)], capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert exports_of(path.read_bytes()) == {"_puts_nid_postfix": (0, 0x100), "_" + nid("exit"): (0, 0x108)}, exports_of(path.read_bytes())


def write_export_list(patcher, reference, listing):
    return subprocess.run([str(patcher), "--write-export-list", str(reference), str(listing)], capture_output=True, text=True, timeout=30)


def check_export_list(patcher, directory):
    reference = Path(directory) / "listed.dylib"
    listing = Path(directory) / "listed.exports"
    reference.write_bytes(build_dylib([("_puts_nid_postfix", 0, 0x100), ("_exit", 0, 0x108)], []))
    result = write_export_list(patcher, reference, listing)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listing.read_bytes() == b"exit\nputs\n", listing.read_bytes()

    os.utime(listing, ns=(1_000_000_000_000_000_000, 1_000_000_000_000_000_000))
    reference.write_bytes(build_dylib([("_exit", 0, 0x110), ("_puts_nid_postfix", 0, 0x118)], []))
    result = write_export_list(patcher, reference, listing)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listing.stat().st_mtime_ns == 1_000_000_000_000_000_000, "an unchanged export list was rewritten"

    reference.write_bytes(build_dylib([("_puts", 0, 0x100)], []))
    result = write_export_list(patcher, reference, listing)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert listing.read_bytes() == b"puts\n", listing.read_bytes()
    assert listing.stat().st_mtime_ns != 1_000_000_000_000_000_000, "a changed export list kept its time"

    path = Path(directory) / "listed-preserve.dylib"
    path.write_bytes(build_dylib([("_puts_nid_postfix", 0, 0x100), ("_exit_nid_postfix", 0, 0x108)], []))
    result = subprocess.run([str(patcher), "libtest", "--preserve-export-list", str(listing), str(path)], capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert exports_of(path.read_bytes()) == {"_puts_nid_postfix": (0, 0x100), "_" + nid("exit"): (0, 0x108)}, exports_of(path.read_bytes())

    malformed_lists = [
        ("unterminated", b"puts", "malformed export list"),
        ("blank", b"puts\n\nexit\n", "empty name in export list"),
        ("twice", b"puts\nputs\n", "duplicate name in export list"),
        ("empty", b"", "malformed export list"),
    ]
    for name, content, message in malformed_lists:
        malformed = Path(directory) / (name + ".exports")
        malformed.write_bytes(content)
        target = Path(directory) / (name + ".dylib")
        target.write_bytes(build_dylib([("_puts_nid_postfix", 0, 0x100)], []))
        result = subprocess.run([str(patcher), "libtest", "--preserve-export-list", str(malformed), str(target)], capture_output=True, text=True, timeout=30)
        assert result.returncode != 0 and message in result.stdout + result.stderr, (name, result.stdout, result.stderr)
    result = subprocess.run([str(patcher), "libtest", "--preserve-exports", str(reference), "--preserve-export-list", str(listing), str(path)], capture_output=True, text=True, timeout=30)
    assert result.returncode != 0 and "exactly one reference" in result.stdout + result.stderr, (result.stdout, result.stderr)


def check_refusals(patcher, directory):
    growing = [("_ab", 0, 0x100), ("_cd", 0, 0x108)]
    result, _ = patch(patcher, directory, "signed.dylib", build_dylib(growing, [], signed=True))
    assert result.returncode != 0 and "signed Mach-O images cannot grow linkedit data" in result.stdout + result.stderr, (result.stdout, result.stderr)
    image = bytearray(build_dylib(growing, [], signed=True))
    struct.pack_into("<I", image, 16, struct.unpack_from("<I", image, 16)[0] - 1)
    original = bytes(image)
    result, path = patch(patcher, directory, "hidden-code-signature.dylib", original)
    assert result.returncode != 0 and "load command count" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == original
    check_linkedit_bounds(patcher, directory)
    check_chained_fixups_bounds(patcher, directory)
    result, _ = patch(patcher, directory, "opcodes.dylib", build_dylib([("_puts_nid_postfix", 0, 0x100)], [], bind_opcodes=True))
    assert result.returncode != 0 and "bind opcodes are not supported" in result.stdout + result.stderr, (result.stdout, result.stderr)
    result, _ = patch(patcher, directory, "signed-short.dylib", build_dylib([("_puts_nid_postfix", 0, 0x100)], [("_sceXy", 1)], signed=True))
    assert result.returncode != 0 and "signed Mach-O images cannot grow linkedit data" in result.stdout + result.stderr, (result.stdout, result.stderr)


def chain_trie(depth):
    def fixed_uleb(value):
        return bytes([((value >> (7 * index)) & 0x7F) | 0x80 for index in range(4)] + [(value >> 28) & 0x7F])

    node_size = 9
    nodes = [b"\x00\x01a\x00" + fixed_uleb(node_size * (index + 1)) for index in range(depth - 1)]
    nodes.append(b"\x02\x00\x00\x00")
    return b"".join(nodes) + bytes(-sum(map(len, nodes)) % 8)


def check_freetype_library_version(patcher, directory):
    assert nid("FT_Library_Version") == "5qqbXOGlHw4"
    leaked = [
        ("_FT_Library_Version", 0, 0x100),
        ("_5qqbXOGlHw4_nid_no_patch_cut", 0, 0x200),
        ("_sceFreeTypeOtLibraryVersion_nid_no_patch", 0, 0x200),
    ]
    result, _ = patch(patcher, directory, "freetype-leak.dylib", build_dylib(leaked, []))
    assert result.returncode != 0 and "duplicate patched export name: _5qqbXOGlHw4" in result.stdout + result.stderr, (result.returncode, result.stdout, result.stderr)
    kept = [
        ("_5qqbXOGlHw4_nid_no_patch_cut", 0, 0x200),
        ("_sceFreeTypeOtLibraryVersion_nid_no_patch", 0, 0x200),
    ]
    result, path = patch(patcher, directory, "freetype-kept.dylib", build_dylib(kept, []))
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert exports_of(path.read_bytes()) == {
        "_5qqbXOGlHw4": (0, 0x200),
        "_sceFreeTypeOtLibraryVersion_nid_no_patch": (0, 0x200),
    }, exports_of(path.read_bytes())


def check_deep_trie(patcher, directory):
    image = build_dylib([("_puts_nid_postfix", 0, 0x100)], [], trie=chain_trie(200000))
    result, _ = patch(patcher, directory, "deep-trie.dylib", image)
    assert result.returncode != 0 and "export trie nesting too deep" in result.stdout + result.stderr, (result.returncode, result.stdout, result.stderr)


def check_short_chained_fixups_command(patcher, directory):
    image = bytearray(build_dylib([], [("_sceKernelFoo", 1)]))
    fixups = command_fields(image)[LC_DYLD_CHAINED_FIXUPS][0]
    struct.pack_into("<I", image, fixups + 4, 8)
    struct.pack_into("<I", image, 16, 4)
    struct.pack_into("<I", image, 20, fixups + 8 - 32)
    path = Path(directory) / "short-fixups-command.dylib"
    path.write_bytes(image)
    result = subprocess.run([str(patcher), "--exec", str(path)], capture_output=True, text=True, timeout=30)
    assert result.returncode != 0 and "load command" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == image

def check_dylib_name_bounds(patcher, directory):
    boundary = bytearray(build_dylib([], [("_sceKernelFoo", 1)]))
    boundary_command = command_fields(boundary)[LC_LOAD_DYLIB][0]
    boundary_size, boundary_name_offset = struct.unpack_from("<II", boundary, boundary_command + 4)
    boundary_name = b"/usr/lib/libc++.1.dylib\0"
    assert len(boundary_name) == boundary_size - boundary_name_offset
    boundary[boundary_command + boundary_name_offset:boundary_command + boundary_size] = boundary_name
    boundary_path = Path(directory) / "dylib-command-name-ends-at-boundary.dylib"
    boundary_path.write_bytes(boundary)
    boundary_result = subprocess.run([str(patcher), "--exec", str(boundary_path)], capture_output=True, text=True, timeout=30)
    assert boundary_result.returncode == 0, (boundary_result.stdout, boundary_result.stderr)

    image = bytearray(build_dylib([], [("_sceKernelFoo", 1)]))
    command = command_fields(image)[LC_LOAD_DYLIB][-1]
    size, name_offset = struct.unpack_from("<II", image, command + 4)
    image[command + name_offset:command + size] = b"A" * (size - name_offset)
    path = Path(directory) / "unterminated-dylib-command-name.dylib"
    path.write_bytes(image)
    result = subprocess.run([str(patcher), "--exec", str(path)], capture_output=True, text=True, timeout=30)
    assert result.returncode != 0 and "dylib name" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == image

    for invalid_offset in (0, 8, 12, 16, 20, 23):
        image = bytearray(build_dylib([], [("_sceKernelFoo", 1)]))
        command = command_fields(image)[LC_LOAD_DYLIB][-1]
        struct.pack_into("<I", image, command + 8, invalid_offset)
        path = Path(directory) / f"dylib-command-name-offset-{invalid_offset}.dylib"
        path.write_bytes(image)
        result = subprocess.run([str(patcher), "--exec", str(path)], capture_output=True, text=True, timeout=30)
        assert result.returncode != 0 and "dylib name out of bounds" in result.stdout + result.stderr, (invalid_offset, result.stdout, result.stderr)
        assert path.read_bytes() == image


def check_short_imports(patcher, directory):
    imports = [("_sceXy", 1), ("_malloc", 2), ("_sceKernelFoo", 1), ("_sceNetRecv", 1)]
    result, path = patch(patcher, directory, "short.dylib", build_dylib([("_puts_nid_postfix", 0, 0x100)], imports))
    assert result.returncode == 0, (result.stdout, result.stderr)
    data = path.read_bytes()
    assert exports_of(data) == {"_" + nid("puts"): (0, 0x100)}, exports_of(data)
    assert chained_imports(data) == [("_" + nid("sceXy"), 1), ("_malloc", 2), ("_" + nid("sceKernelFoo"), 1), ("_" + nid("sceNetRecv"), 1)], chained_imports(data)
    result, path = patch(patcher, directory, "one-byte.dylib", build_dylib([("_puts_nid_postfix", 0, 0x100)], [("_sceNetRecv", 1), ("_sceKernelFoo", 1)]))
    assert result.returncode == 0, (result.stdout, result.stderr)
    assert chained_imports(path.read_bytes()) == [("_" + nid("sceNetRecv"), 1), ("_" + nid("sceKernelFoo"), 1)], chained_imports(path.read_bytes())


def main():
    if len(sys.argv) > 1:
        patcher = Path(sys.argv[1]).resolve()
    else:
        patcher = PATCHER or find_patcher()
        if patcher is None:
            print("nid_patcher executable required")
            sys.exit(0)
    with tempfile.TemporaryDirectory(prefix="anyps5-macho-nid-a\u00e7\u00e3o-\u65e5\u672c-") as directory:
        check_shrinking(patcher, directory)
        check_growing(patcher, directory)
        check_short_chained_fixups_command(patcher, directory)
        check_dylib_name_bounds(patcher, directory)
        check_short_imports(patcher, directory)
        check_preserved(patcher, directory)
        check_export_list(patcher, directory)
        check_refusals(patcher, directory)
        check_freetype_library_version(patcher, directory)
        check_deep_trie(patcher, directory)
    print("NID patcher Mach-O tests passed")


def check_linkedit_bounds(patcher, directory):
    image = bytearray(build_dylib([("_ab", 0, 0x100), ("_cd", 0, 0x108)], []))
    linkedit = command_fields(image)[LC_SEGMENT_64][1]
    struct.pack_into("<Q", image, linkedit + 40, (1 << 64) - PAGE)
    struct.pack_into("<Q", image, linkedit + 48, len(image) + PAGE)
    original = bytes(image)
    result, path = patch(patcher, directory, "overflow-linkedit.dylib", original)
    assert result.returncode != 0 and "__LINKEDIT does not end the file" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == original


def check_chained_fixups_bounds(patcher, directory):
    image = bytearray(build_dylib([("_puts_nid_postfix", 0, 0x100)], []))
    fixups = command_fields(image)[LC_DYLD_CHAINED_FIXUPS][0]
    data_offset, data_size = struct.unpack_from("<II", image, fixups + 8)
    assert data_size >= 28
    struct.pack_into("<7I", image, data_offset, 0, 0, 0, 0, 0, 1, 0)
    struct.pack_into("<I", image, fixups + 12, 16)
    original = bytes(image)
    result, path = patch(patcher, directory, "short-fixups-data.dylib", original)
    assert result.returncode != 0 and "chained fixups header out of bounds" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == original

    image = bytearray(build_dylib([("_puts_nid_postfix", 0, 0x100)], [("_sceKernelFoo", 1)]))
    fixups = command_fields(image)[LC_DYLD_CHAINED_FIXUPS][0]
    command_end = 32 + struct.unpack_from("<I", image, 20)[0]
    command_count = struct.unpack_from("<I", image, 16)[0]
    image[command_end:command_end + 16] = image[fixups:fixups + 16]
    struct.pack_into("<I", image, 16, command_count + 1)
    struct.pack_into("<I", image, 20, struct.unpack_from("<I", image, 20)[0] + 16)
    original = bytes(image)
    result, path = patch(patcher, directory, "duplicate-fixups-commands.dylib", original)
    assert result.returncode != 0 and "more than one chained fixups command" in result.stdout + result.stderr, (result.stdout, result.stderr)
    assert path.read_bytes() == original


if __name__ == "__main__":
    main()
