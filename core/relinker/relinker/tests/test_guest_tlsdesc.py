from concurrent.futures import ThreadPoolExecutor
import _ctypes
import ctypes
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_game_patches import patch_text
from test_guest_intel_trampolines import elf_loads, main_fixture
from test_guest_symbol_names import dynamic_tags, file_offset, symbol_name


TLSDESC = 36
JUMP_SLOT = 7
RELATIVE = 8
LIFECYCLE_ARRAYS = ((25, 27), (26, 28))
DT_VERSYM = 0x6ffffff0
MODULE = """
static _Thread_local unsigned guard = 77;
static _Thread_local unsigned counter = 41;
_Thread_local unsigned visible_count = 5;
static unsigned *finalized;

__attribute__((constructor)) static void initialize(void) {
    counter += 3;
    visible_count += 3;
}

__attribute__((destructor)) static void finalize(void) {
    if (finalized) *finalized = guard + counter;
}

void observe_finalization(unsigned *value) {
    finalized = value;
}

__attribute__((noinline)) int check_guard(unsigned value) {
    return value == 77;
}

int next_value(void) {
    if (!check_guard(guard) || visible_count != counter - 36) return -1;
    ++visible_count;
    return ++counter;
}
"""


def run(*command):
    return subprocess.run(command, capture_output=True, text=True, timeout=10)


def checked_run(*command):
    result = run(*command)
    assert result.returncode == 0, (command, result.returncode, result.stdout, result.stderr)


def relocations(image, address_tag, size_tag):
    tags = dynamic_tags(image)
    size = tags.get(size_tag, 0)
    if not size:
        return []
    offset = file_offset(image, tags[address_tag])
    return [struct.unpack_from("<QQq", image, position) for position in range(offset, offset + size, 24)]


def tls_descriptors(image):
    tags = dynamic_tags(image)
    result = []
    for address, size in ((7, 8), (23, 2)):
        for index, entry in enumerate(relocations(image, address, size)):
            if entry[1] & 0xffffffff == TLSDESC:
                result.append((file_offset(image, tags[address]) + index * 24, entry))
    return result


def check_tls(module, suffix):
    finalized = ctypes.c_uint()
    with ThreadPoolExecutor(max_workers=1) as worker:
        worker.submit(lambda: None).result()
        library = ctypes.CDLL(module)
        advance = getattr(library, "next_value" + suffix)
        advance.restype = ctypes.c_int
        observe_finalization = getattr(library, "observe_finalization" + suffix)
        observe_finalization.argtypes = [ctypes.POINTER(ctypes.c_uint)]
        observe_finalization.restype = None
        observe_finalization(ctypes.byref(finalized))
        assert advance() == 45
        assert worker.submit(lambda: (advance(), advance())).result() == (42, 43)
        assert advance() == 46
        assert finalized.value == 0
    _ctypes.dlclose(library._handle)
    assert finalized.value == 77 + 46


def lifecycle_arrays(image):
    tags = dynamic_tags(image)
    relative = {target: addend for target, info, addend in relocations(image, 7, 8) if info == RELATIVE}
    for address, size in LIFECYCLE_ARRAYS:
        assert tags[size] == 8
        assert tags[address] in relative
    return [(tags[address], relative[tags[address]]) for address, _ in LIFECYCLE_ARRAYS]



def local_tls_symbol(image):
    tags = dynamic_tags(image)
    [index] = [info >> 32 for _, (_, info, _) in tls_descriptors(image) if info >> 32 != 0]
    assert index == 1 and symbol_name(image, tags, index) == "visible_count"
    result = bytearray(image)
    symbol = file_offset(image, tags[6]) + index * 24
    assert result[symbol + 4] == 0x16
    result[symbol + 4] = 6
    struct.pack_into("<H", result, file_offset(image, tags[DT_VERSYM]) + index * 2, 0)
    section_table, = struct.unpack_from("<Q", image, 40)
    section_size, section_count = struct.unpack_from("<HH", image, 58)
    [dynsym] = [offset for offset in range(section_table, section_table + section_size * section_count, section_size)
                if struct.unpack_from("<I", image, offset + 4)[0] == 11]
    struct.pack_into("<I", result, dynsym + 44, index + 1)
    hash_table = file_offset(image, tags[4])
    bucket_count, chain_count = struct.unpack_from("<II", image, hash_table)
    buckets = hash_table + 8
    chain = buckets + 4 * (bucket_count + index)
    successor, = struct.unpack_from("<I", image, chain)
    for position in range(buckets, buckets + 4 * (bucket_count + chain_count), 4):
        if struct.unpack_from("<I", image, position)[0] == index:
            struct.pack_into("<I", result, position, successor)
    struct.pack_into("<I", result, chain, 0)
    return result


def convert(relinker, case, module, *options):
    guest = case / "sce_module" / "counter.prx"
    guest.parent.mkdir(parents=True)
    guest.write_bytes(module)
    source = case / "input.elf"
    source.write_bytes(main_fixture())
    output = case / "output"
    result = run(relinker, *options, source, output)
    assert guest.read_bytes() == module
    artifact = case / "app0" / "sce_module" / "counter.prx.guest.prx"
    return result, output, artifact


def reject(relinker, case, module, error, *options):
    result, output, artifact = convert(relinker, case, module, *options)
    assert result.returncode == 2 and error in result.stderr, (case.name, result.stdout, result.stderr)
    assert not output.exists() and not artifact.exists()


def main():
    if sys.argv[1] == "--load":
        check_tls(sys.argv[2], sys.argv[3])
        return
    relinker = Path(sys.argv[1]).resolve()
    compiler = sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="anyps5-guest-tlsdesc-") as directory:
        work = Path(directory)
        source = work / "counter.c"
        source.write_text(MODULE)
        library = work / "counter.prx"
        build_module = (compiler, "-x", "c", "-O0", "-shared", "-fPIC", "-mtls-dialect=gnu2", "-fuse-ld=bfd",
                        "-nostdlib", "-Wl,-soname,counter.prx", source)
        checked_run(*build_module, "-o", library)
        checked_run(sys.executable, __file__, "--load", library, "")
        image = library.read_bytes()
        plt = relocations(image, 23, 2)
        positions = [position for position, _ in tls_descriptors(image)]
        descriptors = [entry for _, entry in tls_descriptors(image)]
        jump_slots = [entry for entry in plt if entry[1] & 0xffffffff == JUMP_SLOT]
        assert len(descriptors) == 3 and len(jump_slots) == 1, plt
        local_offsets = {addend for _, info, addend in descriptors if info >> 32 == 0}
        assert len(local_offsets) == 2 and max(local_offsets) > 0, descriptors
        [(_, info, addend)] = [entry for entry in descriptors if entry[1] >> 32 != 0]
        tags = dynamic_tags(image)
        assert addend == 0 and symbol_name(image, tags, info >> 32) == "visible_count"

        result, output, artifact = convert(relinker, work / "linux", image)
        assert result.returncode == 0 and output.exists() and artifact.exists(), (result.stdout, result.stderr)
        converted = artifact.read_bytes()
        assert [entry for entry in relocations(converted, 7, 8) if entry[1] & 0xffffffff == TLSDESC] == descriptors
        assert relocations(converted, 23, 2) == jump_slots
        assert lifecycle_arrays(converted) == lifecycle_arrays(image)
        checked_run(sys.executable, __file__, "--load", artifact, "#guest")

        version_script = work / "counter.map"
        for symbol in ("next_value", "visible_count"):
            version_script.write_text(f"COUNTER_1 {{ global: {symbol}; }};\n")
            checked_run(*build_module, f"-Wl,--version-script={version_script}", "-o", library)
            checked_run(sys.executable, __file__, "--load", library, "")
            versioned = library.read_bytes()
            assert DT_VERSYM in dynamic_tags(versioned)
            case = work / f"versioned-{symbol}"
            if symbol == "visible_count":
                reject(relinker, case, versioned, "Versioned guest TLS descriptors are not supported")
            else:
                result, output, artifact = convert(relinker, case, versioned)
                assert result.returncode == 0 and output.exists() and artifact.exists(), (result.stdout, result.stderr)
                checked_run(sys.executable, __file__, "--load", artifact, "#guest")

        version_script.write_text("COUNTER_1 { global: next_value; };\n")
        checked_run(*build_module, "-Wl,--hash-style=sysv", f"-Wl,--version-script={version_script}", "-o", library)
        local = local_tls_symbol(library.read_bytes())
        library.write_bytes(local)
        checked_run(sys.executable, __file__, "--load", library, "")
        result, output, artifact = convert(relinker, work / "local-version-index", local)
        assert result.returncode == 0 and output.exists() and artifact.exists(), (result.stdout, result.stderr)
        checked_run(sys.executable, __file__, "--load", artifact, "#guest")

        for target_name in ("windows", "macos"):
            reject(relinker, work / target_name, image, "TLS descriptors in guest modules require Linux output",
                   "--" + target_name)

        writable_end = max(header[3] + header[6] for header in elf_loads(image) if header[1] & 2)
        short = bytearray(image)
        struct.pack_into("<Q", short, positions[-1], (writable_end - 8) // 8 * 8)
        reject(relinker, work / "short", short, "Unmapped or inaccessible guest address")
        overlap = bytearray(image)
        struct.pack_into("<Q", overlap, positions[1], descriptors[0][0] + 8)
        reject(relinker, work / "overlap", overlap, "Overlapping guest relocations")
        second_word = descriptors[0][0] + 8
        offset = file_offset(image, second_word)
        patch = work / "descriptor.toml"
        patch.write_text(patch_text(second_word, image[offset], target="sce_module/counter.prx"))
        reject(relinker, work / "patched", image, "overlaps RelaData relocation target", "--patches", patch)
    print("Guest TLS descriptor tests passed")


if __name__ == "__main__":
    main()
