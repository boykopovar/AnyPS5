#!/usr/bin/env python3
"""unwrap_self -- turn a decrypted SELF or fSELF container into a clean ELF.

The relinker reads a plain ELF executable and skips SELF containers with a warning,
so an eboot.bin or a *.prx taken from a title has to be unwrapped first. Two things
differ inside a container:

  - The inner ELF program headers carry stale offsets. A SELF inserts its own
    metadata blocks between the segments, so the segment data sits at the offsets
    listed in the SELF segment-record table at file offset 0x40, records of 0x20
    bytes holding flags, data offset, size and the size again. A record with flag
    0x800 holds the data of the program header whose index is in flags bits 20
    and up. Segments the table does not cover are placed by the vaddr to file
    mapping of the PT_LOAD that contains them, including a PT_PHDR at vaddr zero.
    A PT_TLS image that runs past the file bytes of its PT_LOAD gets the zeros
    the load maps there, the bytes a loader reads from p_vaddr.
    A PT_DYNAMIC without a vaddr whose stale range lies inside a recorded
    segment without a vaddr, as in a PS4 executable that keeps it in
    PT_SCE_DYNLIBDATA, is read from that segment instead.
    Other segments without a vaddr that follow the last recorded one in the ELF
    are stored right after it, back to back in ELF order, except a PT_NOTE, which
    the container leaves out and which is emitted without file bytes. Some dumps
    end right after the recorded ones and leave out the version segment as well,
    so one that would run past the end of the file is emitted without file bytes
    too. Other segments without a vaddr carry the shift of the last placed one.
  - The segments are packed without honouring p_align, while ELF requires
    p_offset % p_align == p_vaddr % p_align. Every region is copied to an offset
    that satisfies it, which the relinker enforces on guest modules. The ELF
    header points to the rewritten table at the mapped PT_PHDR offset, when
    present. A PT_PHDR mapping different bytes from the input table is refused.

Only decrypted containers are handled. A container whose load segments all look
encrypted is refused instead of copied. So is one with an executable load segment
that looks encrypted, when such segments of 0x1000 bytes or more hold more than
half of the load bytes; without one, high-entropy bytes are taken for compressed
data. The entropy of each load segment is measured at its start, middle and end,
and the segments near eight bits per byte at all three are reported.

usage: unwrap_self.py <input.self> <output.elf> [--verbose]
"""

import argparse
import errno
import io
import math
import os
import secrets
import struct
import sys
from collections import Counter
from pathlib import Path

SELF_MAGIC = 0x1D3D154F
SELF_MAGIC_KERNEL = 0xEEF51454
RECORD_OFFSET = 0x40
RECORD_SIZE = 0x20
RECORD_HAS_SEGMENT = 0x800
RECORD_SEGMENT_SHIFT = 20
FIRST_REGION = 0x400
MAX_ALIGNMENT_PADDING = 64 * 1024 * 1024
MAX_OUTPUT_FACTOR = 4
MIN_OUTPUT_LIMIT = 256 * 1024 * 1024
PT_NULL = 0
PT_LOAD = 1
PT_DYNAMIC = 2
PT_INTERP = 3
PT_NOTE = 4
PT_PHDR = 6
PF_X = 1
ENTROPY_LIMIT = 7.5
ENTROPY_SAMPLE = 0x10000
ENTROPY_LARGE = 0x1000

PHDR_NAMES = {
    PT_LOAD: "PT_LOAD",
    2: "PT_DYNAMIC",
    PT_INTERP: "PT_INTERP",
    4: "PT_NOTE",
    PT_PHDR: "PT_PHDR",
    7: "PT_TLS",
    0x6474E550: "PT_GNU_EH_FRAME",
    0x6474E551: "PT_GNU_STACK",
    0x6474E552: "PT_GNU_RELRO",
    0x61000000: "PT_SCE_DYNLIBDATA",
    0x61000001: "PT_OS_PROCPARAM",
    0x61000002: "PT_OS_0x61000002",
    0x6FFFFF00: "PT_OS_0x6fffff00",
    0x6FFFFF01: "PT_OS_0x6fffff01",
}

PT_TLS = 7
PT_SCE_VERSION = 0x6FFFFF01


class Refused(Exception):
    pass


def entropy(data):
    if not data:
        return 0.0
    counts = Counter(data)
    length = len(data)
    return -sum((count / length) * math.log2(count / length) for count in counts.values())


def read_records(data):
    records = []
    offset = RECORD_OFFSET
    while offset + RECORD_SIZE <= FIRST_REGION:
        flags, segment, size, size_again = struct.unpack_from("<QQQQ", data, offset)
        if size == 0 or size != size_again:
            break
        if segment >= len(data) or segment < 0x350 or segment % 0x10 != 0:
            break
        if size > len(data):
            break
        records.append((flags, segment, size))
        offset += RECORD_SIZE
    return records


def parse_elf_at(data, inner):
    if inner + 0x40 > len(data):
        raise Refused("inner ELF header is truncated")
    header = bytearray(data[inner:inner + 0x40])
    if header[4] != 2 or header[5] != 1:
        raise Refused("inner ELF is not 64-bit little-endian")
    version = struct.unpack_from("<I", header, 0x14)[0]
    if header[6] != 1 or version != 1:
        raise Refused("unsupported inner ELF version (identification %d, object %d)" % (header[6], version))
    program_offset = struct.unpack_from("<Q", header, 0x20)[0]
    machine = struct.unpack_from("<H", header, 0x12)[0]
    if machine != 62:
        raise Refused("unsupported inner ELF machine %d (expected 62)" % machine)
    header_size = struct.unpack_from("<H", header, 0x34)[0]
    if header_size != 64:
        raise Refused("invalid inner ELF header size %d (expected 64)" % header_size)
    entry_size = struct.unpack_from("<H", header, 0x36)[0]
    count = struct.unpack_from("<H", header, 0x38)[0]
    if entry_size != 56 or count == 0:
        raise Refused("program header table is %d entries of %d bytes" % (count, entry_size))
    if program_offset < len(header):
        raise Refused("ELF program header table overlaps the ELF header")
    if inner + program_offset + count * entry_size > len(data):
        raise Refused("ELF program header table does not fit the file")
    headers = []
    for index in range(count):
        offset = inner + program_offset + index * 56
        kind, flags, file_offset, vaddr, _, file_size, memory_size, alignment = struct.unpack_from(
            "<IIQQQQQQ", data, offset)
        if kind != PT_NULL and alignment and alignment & (alignment - 1):
            raise Refused("segment %d alignment is not a power of two" % index)
        if kind in (PT_LOAD, PT_TLS):
            if file_size > memory_size:
                raise Refused("segment %d file size exceeds memory size" % index)
        if kind == PT_TLS:
            if alignment > 8192:
                raise Refused("segment %d TLS alignment exceeds 8192" % index)
            if memory_size > 0x7FFF0000:
                raise Refused("segment %d TLS memory size exceeds 0x7fff0000" % index)
        if kind in (PT_LOAD, PT_TLS) and memory_size > (1 << 64) - vaddr:
            raise Refused("segment %d memory range exceeds ELF64" % index)
        headers.append({
            "index": index, "type": kind, "flags": flags, "offset": file_offset,
            "vaddr": vaddr, "size": file_size, "memory": memory_size,
            "align": alignment, "source": file_offset, "host": None, "container": None,
        })
    return inner, header, headers



def parse_elf(data):
    inner = data.find(b"\x7fELF")
    if inner < 0:
        raise Refused("no inner ELF header")
    first_error = None
    while inner >= 0:
        try:
            return parse_elf_at(data, inner)
        except Refused as error:
            if first_error is None:
                first_error = error
        inner = data.find(b"\x7fELF", inner + 1)
    raise first_error


def place_segments(data, headers, records):
    for header in headers:
        if header["type"] == PT_NULL:
            header.update(flags=0, offset=0, vaddr=0, size=0, memory=0, align=0, source=0)
    loads = [header for header in headers if header["type"] == PT_LOAD]
    zero_filled = b""
    used = set()
    placed = set()
    for flags, segment, size in records:
        target = flags >> RECORD_SEGMENT_SHIFT
        if flags & RECORD_HAS_SEGMENT and target < len(headers) and target not in placed and headers[target]["size"] == size:
            headers[target]["source"] = segment
            placed.add(target)
    recorded = [header for header in headers if header["index"] in placed and header["vaddr"] == 0 and header["type"] != PT_LOAD]
    for header in headers:
        if header["type"] != PT_INTERP or header["vaddr"] != 0 or not header["size"] or header["index"] in placed:
            continue
        containers = [load for load in loads if load["offset"] <= header["offset"]
                      and header["offset"] + header["size"] <= load["offset"] + load["size"]]
        if containers:
            host = min(containers, key=lambda load: load["size"])
            header["host"] = host
            placed.add(header["index"])
    for header in headers:
        if header["type"] != PT_DYNAMIC or header["vaddr"] != 0 or not header["size"] or header["index"] in placed:
            continue
        containers = [other for other in recorded if other["offset"] <= header["offset"]
                      and header["offset"] + header["size"] <= other["offset"] + other["size"]]
        if containers:
            container = min(containers, key=lambda other: other["size"])
            header["source"] = container["source"] + header["offset"] - container["offset"]
            header["container"] = container
            placed.add(header["index"])
    if recorded:
        last = max(recorded, key=lambda header: header["offset"])
        cursor = last["source"] + last["size"]
        trailing = [header for header in headers if header["index"] not in placed and header["vaddr"] == 0
                    and header["type"] != PT_LOAD and header["size"] and header["offset"] > last["offset"]]
        for header in sorted(trailing, key=lambda header: header["offset"]):
            placed.add(header["index"])
            if header["type"] == PT_NOTE:
                header["source"] = 0
                header["size"] = 0
                continue
            header["source"] = cursor
            cursor += header["size"]
            if cursor > len(data):
                if header["type"] != PT_SCE_VERSION:
                    raise Refused("segment %d does not fit the file" % header["index"])
                header["source"] = 0
                header["size"] = 0
    for header in loads:
        if header["size"] == 0 or header["index"] in placed:
            continue
        for index, (flags, segment, size) in enumerate(records):
            if flags & RECORD_HAS_SEGMENT or index in used:
                continue
            if size == header["size"]:
                used.add(index)
                header["source"] = segment
                break

    for header in loads:
        if header["size"] and (header["source"] < 0 or header["source"] > len(data)
                               or header["size"] > len(data) - header["source"]):
            raise Refused("segment %d does not fit the file" % header["index"])

    def load_for(vaddr, size):
        found = None
        for header in loads:
            end = header["vaddr"] + header["memory"]
            if header["memory"] and header["vaddr"] <= vaddr and (vaddr < end or (size == 0 and vaddr == end)):
                found = header
        return found

    tail = None
    for header in headers:
        if header["type"] == PT_LOAD:
            continue
        if header["host"] is not None:
            host = header["host"]
            header["source"] = host["source"] + header["offset"] - host["offset"]
        if header["index"] in placed:
            host = load_for(header["vaddr"], header["size"])
            if host is not None:
                offset = header["vaddr"] - host["vaddr"]
                if (host["size"] and offset <= host["size"] and header["size"] <= host["size"] - offset
                        and header["source"] == host["source"] + offset):
                    header["host"] = host
            if header["size"] and (tail is None or header["offset"] > tail[0]):
                tail = (header["offset"], header["source"] - header["offset"])
            continue
        if header["vaddr"] != 0 or header["type"] in (PT_PHDR, PT_DYNAMIC, PT_TLS):
            host = load_for(header["vaddr"], header["size"])
            if host is None:
                if header["size"] == 0:
                    header["source"] = 0
                    continue
                raise Refused("segment %d vaddr %#x is in no PT_LOAD" % (header["index"], header["vaddr"]))
            offset = header["vaddr"] - host["vaddr"]
            if header["size"] and (offset > host["size"] or header["size"] > host["size"] - offset):
                if header["type"] != PT_TLS or header["size"] > host["memory"] - offset:
                    raise Refused("segment %d does not fit the file-backed range of PT_LOAD %d"
                                  % (header["index"], host["index"]))
                if len(zero_filled) + header["size"] > max(MAX_OUTPUT_FACTOR * len(data), MIN_OUTPUT_LIMIT):
                    raise Refused("segment %d needs %d bytes of output, more than the %d allowed for a %d byte container"
                                  % (header["index"], header["size"], max(MAX_OUTPUT_FACTOR * len(data), MIN_OUTPUT_LIMIT),
                                     len(data)))
                backed = data[host["source"] + offset:host["source"] + host["size"]] if offset < host["size"] else b""
                header["source"] = len(data) + len(zero_filled)
                zero_filled += backed + bytes(header["size"] - len(backed))
                continue
            if host["size"] == 0 or offset > host["size"]:
                header["source"] = 0
                continue
            header["host"] = host
            header["source"] = host["source"] + offset
            if tail is None or header["offset"] > tail[0]:
                tail = (header["offset"], header["source"] - header["offset"])
        elif header["size"]:
            header["source"] = header["offset"] + (tail[1] if tail else 0)
            if header["source"] > len(data):
                header["source"] = len(data)
            keep = max(0, len(data) - header["source"])
            if header["size"] > keep and header["type"] not in (PT_SCE_VERSION, PT_NOTE):
                raise Refused("segment %d does not fit the file" % header["index"])
            header["size"] = min(header["size"], keep)
            header["memory"] = min(header["memory"], keep)

    end = len(data) + len(zero_filled)
    for header in headers:
        if header["type"] == PT_LOAD and header["size"] == 0:
            continue
        if header["source"] < 0 or header["source"] > end or header["size"] > end - header["source"]:
            raise Refused("segment %d does not fit the file" % header["index"])
    return zero_filled


def segment_entropy(data, header):
    start, size = header["source"], header["size"]
    if size <= ENTROPY_SAMPLE:
        return entropy(data[start:start + size])
    offsets = (0, (size - ENTROPY_SAMPLE) // 2, size - ENTROPY_SAMPLE)
    return min(entropy(data[start + offset:start + offset + ENTROPY_SAMPLE]) for offset in offsets)


def check_decrypted(data, headers):
    encrypted = []
    encrypted_large = 0
    encrypted_code = False
    total = 0
    for header in headers:
        if header["type"] != PT_LOAD or header["size"] == 0:
            continue
        total += header["size"]
        value = segment_entropy(data, header)
        if value >= ENTROPY_LIMIT:
            encrypted.append((header["index"], header["source"], value))
            encrypted_code = encrypted_code or bool(header.get("flags", 0) & PF_X)
            if header["size"] >= ENTROPY_LARGE:
                encrypted_large += header["size"]
    every = len(encrypted) == len([h for h in headers if h["type"] == PT_LOAD and h["size"]])
    if encrypted and (every or (encrypted_code and encrypted_large * 2 > total)):
        listed = ", ".join("segment %d at %#x (%.2f bits per byte)" % item for item in encrypted)
        if every:
            raise Refused("every load segment looks encrypted: " + listed)
        raise Refused("most load bytes look encrypted: " + listed)


def unwrap(path, output, verbose=False):
    source, destination = Path(path), Path(os.path.realpath(output))
    try:
        aliased = source.samefile(destination)
    except FileNotFoundError:
        aliased = False
    if os.path.realpath(source) == str(destination) or aliased:
        raise Refused("output aliases the input container")
    data = bytes(source.read_bytes())
    if len(data) < FIRST_REGION:
        raise Refused("file is smaller than the SELF header area")
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic not in (SELF_MAGIC, SELF_MAGIC_KERNEL):
        raise Refused("not a SELF container (magic %#x)" % magic)

    records = read_records(data)
    inner, elf_header, headers = parse_elf(data)
    phdrs = [header for header in headers if header["type"] == PT_PHDR]
    if len(phdrs) > 1:
        raise Refused("more than one PT_PHDR segment")
    phdr = phdrs[0] if phdrs else None
    if phdr is not None:
        if phdr["size"] < len(headers) * 56 or phdr["memory"] < len(headers) * 56:
            raise Refused("PT_PHDR does not cover the program header table")
        if any(header["type"] == PT_LOAD and header["index"] < phdr["index"] for header in headers):
            raise Refused("PT_PHDR must precede the load segments")
    zero_filled = place_segments(data, headers, records)
    if phdr is not None:
        if phdr["host"] is None:
            raise Refused("PT_PHDR is not in a file-backed load segment")
        table = inner + struct.unpack_from("<Q", elf_header, 0x20)[0]
        table_size = len(headers) * 56
        if data[phdr["source"]:phdr["source"] + table_size] != data[table:table + table_size]:
            raise Refused("PT_PHDR does not map the program header table")
    check_decrypted(data, headers)

    regions = []
    load_regions = {}
    for header in headers:
        if header["type"] == PT_LOAD and header["size"]:
            region = {"old": header["source"], "size": header["size"],
                      "vaddr": header["vaddr"], "align": header["align"]}
            regions.append(region)
            load_regions[header["index"]] = region

    def region_for(offset, size):
        for region in regions:
            if region["old"] <= offset and offset + size <= region["old"] + region["size"]:
                return region
        return None

    for header in headers:
        if header["type"] == PT_LOAD or header["size"] == 0 or header["container"] is not None:
            continue
        if region_for(header["source"], header["size"]) is None:
            regions.append({"old": header["source"], "size": header["size"],
                            "vaddr": header["vaddr"], "align": header["align"]})

    regions.sort(key=lambda region: region["old"])

    def output_region(header):
        host = header if header["type"] == PT_LOAD else header["host"]
        region = load_regions.get(host["index"]) if host is not None else None
        return region if region is not None else region_for(header["source"], header["size"])

    for header in headers:
        if header["size"] == 0 and (header["type"] == PT_LOAD or header["source"] == 0):
            continue
        region = output_region(header)
        alignment = header["align"]
        if region is None or alignment <= 1 or alignment & (alignment - 1):
            continue
        current = region["align"]
        current = current if current and (current & (current - 1)) == 0 else 1
        address = header["vaddr"] - (header["source"] - region["old"])
        if (address - region["vaddr"]) % min(current, alignment):
            raise Refused("segment %d has incompatible alignment within its output region" % header["index"])
        if alignment > current:
            region["align"] = alignment
            region["vaddr"] = address

    program_offset = struct.unpack_from("<Q", elf_header, 0x20)[0]
    cursor = max(FIRST_REGION, program_offset + len(headers) * 56)
    padding = 0
    for region in regions:
        alignment = region["align"] if region["align"] and (region["align"] & (region["align"] - 1)) == 0 else 1
        placed = cursor + (region["vaddr"] - cursor) % alignment
        padding += placed - cursor
        region["new"] = placed
        cursor = placed + region["size"]

    empty_end = cursor
    for header in headers:
        if header["type"] == PT_LOAD and header["size"] == 0:
            empty_end = max(empty_end, header["vaddr"] % max(header["align"], 1))
    padding += empty_end - cursor
    if padding > MAX_ALIGNMENT_PADDING:
        raise Refused("segment alignment requires more than %d bytes of output padding" % MAX_ALIGNMENT_PADDING)
    cursor = empty_end
    output_limit = max(MAX_OUTPUT_FACTOR * len(data), MIN_OUTPUT_LIMIT)
    if cursor > output_limit:
        raise Refused("the load segments need %d bytes of output, more than the %d allowed for a %d byte container"
                      % (cursor, output_limit, len(data)))

    result = bytearray(cursor)
    output_bytes = memoryview(result)
    input_bytes = memoryview(data)
    tail_bytes = memoryview(zero_filled)
    for region in regions:
        start = region["old"]
        end = start + region["size"]
        target = region["new"]
        destination_bytes = output_bytes[target:target + region["size"]]
        file_part = input_bytes[start:end]
        destination_bytes[:len(file_part)] = file_part
        if len(file_part) < len(destination_bytes):
            tail_start = max(0, start - len(data))
            destination_bytes[len(file_part):] = tail_bytes[tail_start:end - len(data)]

    for header in headers:
        if header["size"] == 0 and (header["type"] == PT_LOAD or header["source"] == 0):
            header["new"] = header["vaddr"] % max(header["align"], 1) if header["type"] == PT_LOAD else 0
            continue
        region = output_region(header)
        header["new"] = header["source"] if region is None else region["new"] + (header["source"] - region["old"])
        if header["new"] + header["size"] > len(result):
            raise Refused("segment %d escaped the output" % header["index"])

    if phdr is not None:
        program_offset = phdr["new"]
        struct.pack_into("<Q", elf_header, 0x20, program_offset)
    result[0:0x40] = elf_header
    struct.pack_into("<Q", result, 0x28, 0)
    struct.pack_into("<H", result, 0x3C, 0)
    struct.pack_into("<H", result, 0x3E, 0)
    for item in headers:
        struct.pack_into("<IIQQQQQQ", result, program_offset + item["index"] * 56,
                         item["type"], item["flags"], item["new"], item["vaddr"], item["vaddr"],
                         item["size"], item["memory"], item["align"])

    if verbose:
        write_stdout("%s: %#x bytes, inner ELF at %#x, %d program headers, %d SELF records\n"
                     % (Path(path).name, len(data), inner, len(headers), len(records)))
        for item in headers:
            name = PHDR_NAMES.get(item["type"], "PT_%#x" % item["type"])
            moved = "" if item["new"] == item["offset"] else ", was %#x" % item["offset"]
            write_stdout("  [%2d] %-18s vaddr=%#011x filesz=%#010x offset=%#010x%s\n"
                         % (item["index"], name, item["vaddr"], item["size"], item["new"], moved))

    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary_path = destination.parent / (".unwrap-self-" + secrets.token_hex(16))
    temporary = io.open(temporary_path, "xb")
    try:
        with temporary:
            temporary.write(result)
        if sys.platform != "win32" and destination.exists():
            temporary_path.chmod(destination.stat().st_mode)
        temporary_path.replace(destination)
    finally:
        temporary_path.unlink(missing_ok=True)
    return len(result)


def write_stdout(text):
    if sys.stdout is None:
        return
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        redirected = False
        try:
            devnull = os.open(os.devnull, os.O_WRONLY)
        except OSError:
            devnull = None
        if devnull is not None:
            try:
                os.dup2(devnull, sys.stdout.fileno())
                redirected = True
            except (AttributeError, OSError, ValueError):
                pass
            finally:
                os.close(devnull)
        if not redirected:
            sys.stdout = io.StringIO()


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="unwrap a decrypted SELF or fSELF container into a clean ELF")
    parser.add_argument("input", help="SELF container to read")
    parser.add_argument("output", help="ELF executable to write")
    parser.add_argument("--verbose", action="store_true", help="print the program header mapping")
    arguments = parser.parse_args(argv)
    try:
        size = unwrap(arguments.input, arguments.output, arguments.verbose)
    except Refused as error:
        print("FAIL: %s: %s" % (arguments.input, error), file=sys.stderr)
        return 2
    except OSError as error:
        print("FAIL: %s: %s" % (arguments.input, error), file=sys.stderr)
        return 2
    write_stdout("wrote %s, %d bytes\n" % (arguments.output, size))
    return 0


if __name__ == "__main__":
    sys.exit(main())
