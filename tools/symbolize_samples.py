import argparse
import bisect
import collections
import functools
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

DESCRIPTION = """Symbolize the output of the Windows samplers (APS5_SAMPLE_WORKER, APS5_SAMPLE_COMMITTER and
APS5_SAMPLE_THREADS) against the modules that ran. Each sampled frame is written as module+0xRVA; this reads the
COFF symbol table of each module found in --libs (the MinGW-built .prx and .dll files keep one), or its export
table when it has none, and names every frame module!function.

The '# module name size timestamp' header lines the samplers write are compared with the SizeOfImage and
TimeDateStamp of the file that is found; a module whose file does not match is left unsymbolized, since its
addresses would name the wrong functions.
If two loaded modules share a name, their frames stay unsymbolized because the samples cannot distinguish them.

The sampler rewrites its files every 20 s with totals since start-up. --since takes an earlier copy of the same
file and subtracts it, which keeps only the samples taken between the two copies (a steady-state window).
Use complete snapshots for subtraction. Process-thread snapshots may be incomplete when a selected thread
reaches the sampler's 40-address limit.

A module with no such record is also left unsymbolized, since nothing shows which build it was; --unverified
symbolizes it anyway against the file found.

Input: a collapsed-stack file (<file stem>.collapsed.txt, 'frame;...;frame count' lines) or an address file
('module offset self inclusive' lines, under 'thread <id> samples <n>' headings for APS5_SAMPLE_THREADS; --thread
keeps one thread). Output: the hottest functions by self and by inclusive samples, and with --out a symbolized
collapsed-stack file for speedscope.app or flamegraph.pl. For an address file, a function's inclusive count is the
sum of its addresses' counts, which overcounts the samples in which it is on the stack more than once.

--compare takes a second saved capture of the same kind. Give each capture the --libs or --compare-libs
directories for its own build. The report compares recorded counts as percentages of each capture's
sample total and lists the largest absolute percentage-point changes. It matches raw labels by module
and symbol. Use the same workload and sampler settings for both captures. The files do not establish
equal capture durations or workloads. Process-thread files retain only the hottest addresses per thread,
so a zero means a symbol has no recorded count in that capture. Unlisted self counts are leaf samples
omitted from the address rows. Unresolved inclusive counts samples with an unresolved frame in stack
captures, and unresolved address occurrences in address captures."""

IMAGE_SCN_CNT_CODE = 0x20
IMAGE_SYM_CLASS_EXTERNAL = 2
IMAGE_SYM_CLASS_STATIC = 3
PROCESS_THREAD_ADDRESS_LIMIT = 40


def split_frame_offset(frame):
    return frame.rpartition("+0x")


class PeModule:
    def __init__(self, path):
        data = Path(path).read_bytes()
        if data[:2] != b"MZ":
            raise ValueError(f"{path}: not a PE file")
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise ValueError(f"{path}: not a PE file")
        _, sections, self.timestamp, symbol_table, symbol_count, optional_size, _ = struct.unpack_from("<HHIIIHH", data, pe + 4)
        optional = pe + 24
        if optional_size < 112 or optional_size > len(data) - optional:
            raise ValueError(f"{path}: PE32+ optional header is truncated")
        if struct.unpack_from("<H", data, optional)[0] != 0x20B:
            raise ValueError(f"{path}: not a PE32+ image")
        self.image_base = struct.unpack_from("<Q", data, optional + 24)[0]
        self.size = struct.unpack_from("<I", data, optional + 56)[0]
        self.headers_size = struct.unpack_from("<I", data, optional + 60)[0]
        directories = struct.unpack_from("<I", data, optional + 108)[0]
        if directories > (optional_size - 112) // 8:
            raise ValueError(f"{path}: PE data directories exceed the optional header")
        export_rva, export_size = struct.unpack_from("<II", data, optional + 112) if directories else (0, 0)
        self.sections = []
        for index in range(sections):
            entry = optional + optional_size + index * 40
            virtual_size, rva, raw_size, raw_pointer = struct.unpack_from("<IIII", data, entry + 8)
            characteristics = struct.unpack_from("<I", data, entry + 36)[0]
            self.sections.append((rva, max(virtual_size, raw_size), raw_size, raw_pointer, characteristics))
        ranges = [(start, start + size, bool(flags & IMAGE_SCN_CNT_CODE))
                  for start, size, _, _, flags in self.sections if size]
        if self.headers_size:
            ranges.append((0, self.headers_size, False))
        mapped_end = code_end = 0
        for start, end, code in sorted(ranges):
            if start < code_end or code and start < mapped_end:
                raise ValueError(f"{path}: PE code section overlaps another mapped range")
            mapped_end = max(mapped_end, end)
            if code:
                code_end = end
        symbols = self.coff_symbols(data, symbol_table, symbol_count) if symbol_table and symbol_count else []
        self.exported = not symbols
        if self.exported and export_rva:
            symbols = self.export_symbols(data, export_rva, export_size)
        symbols.sort()
        self.code = []
        for start, size, _, _, characteristics in self.sections:
            if not characteristics & IMAGE_SCN_CNT_CODE:
                continue
            inside = [(address, name) for address, name in symbols if start <= address < start + size]
            self.code.append((start, start + size, [address for address, _ in inside], [name for _, name in inside]))
        self.names = [name for _, name in symbols]

    def mapped_range(self, rva):
        matches = [section for section in self.sections if section[0] <= rva < section[0] + section[1]]
        if 0 <= rva < self.headers_size:
            matches.append((0, self.headers_size, self.headers_size, 0, 0))
        if not matches:
            raise ValueError(f"RVA {rva:#x} is in no section")
        if len(matches) != 1:
            raise ValueError(f"RVA {rva:#x} is in overlapping PE sections")
        start, size, raw_size, raw_pointer, _ = matches[0]
        end = min([start + size] + [other for other, length, *_ in self.sections if length and other > rva])
        return rva - start, end - rva, raw_size, raw_pointer

    def read_bytes(self, data, rva, count):
        if rva + count > 0x100000000:
            raise ValueError("RVA exceeds address space")
        result = bytearray()
        while count > 0:
            offset, available, raw_size, raw_pointer = self.mapped_range(rva)
            chunk = min(count, available)
            if offset < raw_size:
                chunk = min(chunk, raw_size - offset)
                if raw_pointer + raw_size > len(data):
                    raise ValueError("Truncated section raw data")
                result.extend(data[raw_pointer + offset:raw_pointer + offset + chunk])
            else:
                result.extend(b"\0" * chunk)
            rva += chunk
            count -= chunk
        return bytes(result)

    def read_string(self, data, rva):
        chunks = []
        while True:
            if rva >= 0x100000000:
                raise ValueError("RVA exceeds address space")
            offset, available, raw_size, raw_pointer = self.mapped_range(rva)
            if offset >= raw_size:
                return b"".join(chunks).decode("utf-8", "replace")
            if raw_pointer + raw_size > len(data):
                raise ValueError("Truncated section raw data")
            scan_len = min(raw_size - offset, available, 4096, 0x100000000 - rva)
            file_offset = raw_pointer + offset
            chunk = data[file_offset:file_offset + scan_len]
            nul = chunk.find(b"\0")
            if nul >= 0:
                chunks.append(chunk[:nul])
                return b"".join(chunks).decode("utf-8", "replace")
            chunks.append(chunk)
            rva += scan_len

    def coff_symbols(self, data, table, count):
        strings = table + count * 18
        if strings > len(data) - 4:
            raise ValueError("COFF string table header is outside the file")
        size = struct.unpack_from("<I", data, strings)[0]
        if size < 4 or size > len(data) - strings:
            raise ValueError("COFF string table size is outside the file")
        result = []
        index = 0
        while index < count:
            entry = table + index * 18
            name, value, section, kind, storage, aux = struct.unpack_from("<8sIhHBB", data, entry)
            if aux > count - index - 1:
                raise ValueError("COFF auxiliary records exceed the symbol count")
            index += 1 + aux
            if storage not in (IMAGE_SYM_CLASS_EXTERNAL, IMAGE_SYM_CLASS_STATIC) or not 1 <= section <= len(self.sections):
                continue
            start, section_size, _, _, characteristics = self.sections[section - 1]
            if not characteristics & IMAGE_SCN_CNT_CODE:
                continue
            if storage == IMAGE_SYM_CLASS_STATIC and (kind >> 4) != 2 and value == 0:
                continue
            if value >= section_size:
                continue
            if name[:4] == b"\0\0\0\0":
                offset = struct.unpack_from("<I", name, 4)[0]
                if not 4 <= offset < size:
                    raise ValueError("COFF string table name offset is out of range")
                at = strings + offset
                end = data.find(b"\0", at, strings + size)
                if end < 0:
                    raise ValueError("COFF string table name is unterminated")
                text = data[at:end]
            else:
                text, terminator, padding = name.partition(b"\0")
                if terminator and padding.strip(b"\0"):
                    raise ValueError("COFF short name has nonzero padding after its terminator")
            result.append((start + value, text.decode("utf-8", "replace")))
        return result

    def export_symbols(self, data, rva, size):
        if size < 40:
            raise ValueError("PE export directory is smaller than its header")
        if rva + size > 0x100000000:
            raise ValueError("PE export directory exceeds address space")
        directory = self.read_bytes(data, rva, 40)
        functions, names, function_rva, name_rva, ordinal_rva = struct.unpack_from("<IIIII", directory, 20)
        if not names:
            return []
        if function_rva + functions * 4 > 0x100000000 or name_rva + names * 4 > 0x100000000 or ordinal_rva + names * 2 > 0x100000000:
            raise ValueError("PE export table exceeds address space")
        result = []
        for index in range(names):
            ordinal = struct.unpack("<H", self.read_bytes(data, ordinal_rva + index * 2, 2))[0]
            if ordinal >= functions:
                raise ValueError("PE export ordinal is outside the export address table")
            address = struct.unpack("<I", self.read_bytes(data, function_rva + ordinal * 4, 4))[0]
            if rva <= address < rva + size:
                continue
            entry_name_rva = struct.unpack("<I", self.read_bytes(data, name_rva + index * 4, 4))[0]
            result.append((address, self.read_string(data, entry_name_rva)))
        return result

    def name(self, rva):
        for start, end, addresses, names in self.code:
            if start <= rva < end:
                index = bisect.bisect_right(addresses, rva) - 1
                return None if index < 0 else ("~" if self.exported else "") + names[index]
        return None


class Symbolizer:
    def __init__(self, libs, headers, demangle=False, warn=print, unverified=False):
        self.files = {}
        for directory in libs:
            for path in Path(directory).iterdir():
                if path.is_file():
                    info = path.stat()
                    identity = (info.st_dev, info.st_ino) if info.st_ino else path.resolve()
                    self.files.setdefault(path.name.lower(), {}).setdefault(identity, path)
        self.headers = {name.lower(): identity for name, identity in headers.items()}
        self.modules = {}
        self.demangle = demangle and shutil.which("c++filt") is not None
        self.demangled = {}
        self.warn = warn
        self.unverified = unverified

    def candidate_path(self, name):
        paths = list(self.files.get(name.lower(), {}).values())
        if len(paths) <= 1:
            return (paths[0], None) if paths else (None, None)
        identity = self.headers.get(name.lower())
        if identity is None and not self.unverified:
            self.warn(f"{name}: the samples have no '# module' record; multiple candidates stay unsymbolized")
            return None, None
        matches = []
        for path in paths:
            try:
                candidate = PeModule(path)
            except (OSError, ValueError, struct.error) as error:
                self.warn(f"{name}: {path}: {error}")
                continue
            if identity is None or identity == (candidate.size, candidate.timestamp):
                matches.append((path, candidate))
        if len(matches) == 1:
            return matches[0]
        if matches:
            self.warn(f"{name}: ambiguous module candidates; matching size and timestamp do not identify one file, so frames stay unsymbolized")
        else:
            self.warn(f"{name}: no module candidate matches the sampled size and timestamp; frames stay unsymbolized")
        return None, None

    def module(self, name):
        if name in self.modules:
            return self.modules[name]
        module = None
        if self.headers.get(name.lower()) is False:
            self.warn(f"{name}: multiple sampled modules share this name, so their frames stay unsymbolized")
            self.modules[name] = None
            return None
        path, module = self.candidate_path(name)
        if path is not None:
            if module is None:
                try:
                    module = PeModule(path)
                except (OSError, ValueError, struct.error) as error:
                    self.warn(f"{name}: {error}")
            if module is not None and name.lower() not in self.headers and not self.unverified:
                self.warn(f"{name}: the samples have no '# module' record for it, so {path} may be another build; its frames stay unsymbolized (--unverified symbolizes them anyway)")
                module = None
            if module is not None and name.lower() in self.headers and self.headers[name.lower()] != (module.size, module.timestamp):
                size, timestamp = self.headers[name.lower()]
                self.warn(f"{name}: the sampled module had size {size:#x} and timestamp {timestamp:#x}, but {path} has {module.size:#x} and {module.timestamp:#x}; its frames stay unsymbolized")
                module = None
        self.modules[name] = module
        return module

    def resolve_frame(self, frame):
        name, separator, offset = split_frame_offset(frame)
        if not separator:
            return None
        module = self.module(name)
        if module is None:
            return None
        try:
            symbol = module.name(int(offset, 16))
        except ValueError:
            return None
        return (name, symbol) if symbol is not None else None

    def frame(self, frame):
        resolved = self.resolve_frame(frame)
        if resolved is None:
            return frame
        name, symbol = resolved
        return f"{name}!{self.pretty(symbol)}"

    def comparison_frame(self, frame):
        resolved = self.resolve_frame(frame)
        if resolved is None:
            return None
        name, symbol = resolved
        return name.lower(), symbol

    def pretty(self, symbol):
        if not self.demangle or not symbol.lstrip("~").startswith("_Z"):
            return symbol
        if symbol not in self.demangled:
            self.demangle_symbols((symbol,))
        return self.demangled[symbol]

    def demangle_symbols(self, symbols):
        pending = sorted({symbol for symbol in symbols
                          if symbol not in self.demangled and symbol.lstrip("~").startswith("_Z")})
        for start in range(0, len(pending), 128):
            batch = pending[start:start + 128]
            plain = [symbol.lstrip("~") for symbol in batch]
            try:
                result = subprocess.run(["c++filt"], input="\n".join(plain), capture_output=True, text=True,
                                        encoding="utf-8", errors="replace")
                output = result.stdout.splitlines() if result.returncode == 0 else []
            except OSError:
                output = []
            for index, symbol in enumerate(batch):
                demangled = output[index].strip() if index < len(output) else ""
                self.demangled[symbol] = ("~" if symbol.startswith("~") else "") + (demangled or plain[index])


def is_ascii_digits(value):
    return value.isascii() and value.isdigit()


MODULE_HEADER_HEX = re.compile(r"(?:0[xX])?[0-9a-fA-F]+")
MODULE_HEADER_PREFIX = re.compile(r"^[ \t]*#[ \t]+module(?=[ \t]|$)")
MODULE_HEADER = re.compile(
    rf"(.*\S)[ \t]+({MODULE_HEADER_HEX.pattern})[ \t]+({MODULE_HEADER_HEX.pattern})[ \t]*", re.ASCII
)
SAMPLE_OFFSET = re.compile(r"0x[0-9a-fA-F]+")
SAMPLE_ADDRESS = re.compile(rf"(.*\S)[ \t]+({SAMPLE_OFFSET.pattern})[ \t]+([0-9]+)[ \t]+([0-9]+)[ \t]*", re.ASCII)


def is_hex(value):
    return MODULE_HEADER_HEX.fullmatch(value) is not None


def read_headers(lines, path=None):
    headers = {}
    for number, line in enumerate(lines, 1):
        prefix = MODULE_HEADER_PREFIX.match(line)
        header = None
        if prefix is not None:
            if line.startswith("# module ") and "\t" not in line:
                record = line[len("# module "):]
            else:
                record = line[prefix.end():].lstrip(" \t")
            header = MODULE_HEADER.fullmatch(record)
        if header is not None:
            fields = header.groups()
        else:
            parts = line.split(None, 2)
            if parts[:2] != ["#", "module"]:
                continue
            fields = parts[2].rsplit(None, 2) if len(parts) == 3 else []
            if len(fields) != 3 or not all(is_hex(value) for value in fields[1:]):
                location = f"{path}:{number}" if path is not None else f"line {number}"
                raise ValueError(f"{location}: expected '# module <name> <size> <timestamp>'")
        name, size, timestamp = fields
        name = name.lower()
        identity = (int(size, 16), int(timestamp, 16))
        headers[name] = False if name in headers else identity
    return headers


class Samples:
    def __init__(self):
        self.headers = {}
        self.capture_format = None
        self.stacks = collections.Counter()
        self.self_counts = collections.Counter()
        self.inclusive = collections.Counter()
        self.total = collections.Counter()
        self.threads = set()
        self.address_rows_by_thread = collections.Counter()
        self.thread_totals = collections.Counter()
        self.thread_self_counts = collections.Counter()
        self.thread_inclusive = collections.Counter()
        self.unheaded_addresses = False
        self.source_path = None


def load(path, thread=None):
    lines = Path(path).read_text(encoding="utf-8-sig").split("\n")
    samples = Samples()
    samples.source_path = str(path)
    samples.headers = read_headers(lines, path)
    current = None

    def record_format(kind, number):
        if samples.capture_format is not None and samples.capture_format != kind:
            raise ValueError(f"{path}:{number}: cannot mix collapsed-stack and address records")
        samples.capture_format = kind

    for number, line in enumerate(lines, 1):
        parts = line.split()
        if len(parts) == 3 and parts[0] == "#" and parts[2] == "samples":
            if not is_ascii_digits(parts[1]):
                raise ValueError(f"{path}:{number}: expected '# <n> samples'")
            samples.total["samples"] += int(parts[1])
            continue
        if line.startswith("#") or not line.strip():
            continue
        if len(parts) == 4 and parts[0] == "thread" and parts[2] == "samples":
            if not (is_ascii_digits(parts[1]) and is_ascii_digits(parts[3])):
                raise ValueError(f"{path}:{number}: expected 'thread <id> samples <n>'")
            record_format("address", number)
            current = parts[1]
            samples.threads.add(current)
            if thread is None or current == thread:
                count = int(parts[3])
                samples.total["threads"] += count
                samples.thread_totals[current] += count
            continue
        record = line
        if "\t" in line or (current is not None and not line.startswith("  ")):
            record = line.lstrip(" \t")
        elif current is not None:
            record = line[2:]
        address = SAMPLE_ADDRESS.fullmatch(record)
        fields = address.groups() if address is not None else line.strip().rsplit(None, 3)
        address_offset = len(fields) == 4 and SAMPLE_OFFSET.fullmatch(fields[1]) is not None
        address_counts = len(fields) == 4 and fields[2].isdigit() and fields[3].isdigit()
        if address_offset or address_counts:
            if not address_offset:
                raise ValueError(f"{path}:{number}: expected a hexadecimal offset after the module name")
            if not (is_ascii_digits(fields[2]) and is_ascii_digits(fields[3])):
                raise ValueError(f"{path}:{number}: expected 'frame;...;frame count', 'module offset self inclusive' or 'thread <id> samples <n>'")
            record_format("address", number)
            if current is None:
                samples.unheaded_addresses = True
                if thread is not None:
                    raise ValueError(f"{path}:{number}: thread filtering requires thread headings in an address capture")
            if thread is None or current == thread:
                if current is not None:
                    samples.address_rows_by_thread[current] += 1
                self_count, inclusive_count = int(fields[2]), int(fields[3])
                samples.self_counts[(fields[0], fields[1])] += self_count
                samples.inclusive[(fields[0], fields[1])] += inclusive_count
                if current is not None:
                    samples.thread_self_counts[(current, fields[0], fields[1])] += self_count
                    samples.thread_inclusive[(current, fields[0], fields[1])] += inclusive_count
            continue
        frames, _, count = line.rpartition(" ")
        if not frames or not is_ascii_digits(count):
            raise ValueError(f"{path}:{number}: expected 'frame;...;frame count', 'module offset self inclusive' or 'thread <id> samples <n>'")
        if any(not frame.strip() for frame in frames.split(";")):
            raise ValueError(f"{path}:{number}: collapsed stack contains an empty frame")
        record_format("collapsed", number)
        if thread is not None:
            raise ValueError(f"{path}:{number}: thread filtering requires an address capture; collapsed stacks have no thread IDs")
        samples.stacks[frames] += int(count)
    return samples


def subtract(later, earlier):
    result = collections.Counter(later)
    result.subtract(earlier)
    return collections.Counter({key: count for key, count in result.items() if count > 0})


def validate_window(later, earlier):
    modules = {name for samples in (earlier, later) for counts in (samples.self_counts, samples.inclusive) for name, _ in counts}
    for samples in (earlier, later):
        for frames in samples.stacks:
            for frame in frames.split(";"):
                name, separator, _ = split_frame_offset(frame)
                if separator:
                    modules.add(name)
    modules.discard("?")
    for name in sorted(modules):
        key = name.lower()
        if key not in later.headers or key not in earlier.headers:
            raise ValueError(f"{name}: matching-window validation needs module records in both captures")
        if later.headers[key] is False or earlier.headers[key] is False:
            raise ValueError(f"{name}: multiple sampled modules share this name, so their identities cannot be matched")
        if later.headers[key] != earlier.headers[key]:
            raise ValueError(f"{name}: module identity differs between captures")
    for thread, count in earlier.thread_totals.items():
        if later.thread_totals[thread] < count:
            raise ValueError(f"thread {thread}: sample total decreased between captures")
    for label, attribute in (("self", "thread_self_counts"), ("inclusive", "thread_inclusive")):
        before_counts = getattr(earlier, attribute)
        after_counts = getattr(later, attribute)
        for (thread, module, offset), count in before_counts.items():
            if after_counts[(thread, module, offset)] < count:
                raise ValueError(f"thread {thread}: {label} count for {module}+{offset} decreased between captures")
    for name in ("stacks", "self_counts", "inclusive", "total"):
        before, after = getattr(earlier, name), getattr(later, name)
        if any(count < 0 for count in after.values()) or any(count < 0 or after[key] < count for key, count in before.items()):
            raise ValueError(f"{name}: cumulative sample counters decreased between captures")


def window(later, earlier, require_matching=False):
    for label, snapshot in (("earlier", earlier), ("later", later)):
        for thread, count in snapshot.address_rows_by_thread.items():
            if count >= PROCESS_THREAD_ADDRESS_LIMIT:
                raise ValueError(f"{label} snapshot: thread {thread} reached the {PROCESS_THREAD_ADDRESS_LIMIT}-address limit; "
                                 "use complete address or collapsed-stack snapshots with --since")
    earlier_kind = capture_kind(earlier)
    later_kind = capture_kind(later)
    if earlier_kind is not None and later_kind is not None and earlier_kind != later_kind:
        earlier_path = earlier.source_path or "earlier capture"
        later_path = later.source_path or "later capture"
        raise ValueError(f"{earlier_path} and {later_path} have different data formats "
                         f"({earlier_kind} vs {later_kind})")
    if require_matching:
        validate_window(later, earlier)
    result = Samples()
    result.headers = dict(later.headers)
    result.capture_format = later.capture_format or earlier.capture_format
    result.source_path = later.source_path
    for name in ("stacks", "self_counts", "inclusive", "total"):
        setattr(result, name, subtract(getattr(later, name), getattr(earlier, name)))
    return result


def validate_capture_consistency(samples, path=None):
    if samples.threads and ("samples" in samples.total or samples.unheaded_addresses):
        location = f"{path}: " if path is not None else ""
        raise ValueError(f"{location}mixes single-thread and process-thread address records")


def capture_kind(samples, path=None):
    validate_capture_consistency(samples, path if path is not None else samples.source_path)
    if samples.capture_format == "collapsed":
        return "collapsed"
    if samples.threads:
        return "process-thread-address"
    if samples.capture_format == "address" or "samples" in samples.total:
        return "single-thread-address"
    return None


def sample_counts(symbolizer, samples, frame_key=None):
    validate_capture_consistency(samples)
    if frame_key is None:
        frame_key = symbolizer.frame
    demangle_symbols = getattr(symbolizer, "demangle_symbols", None)
    if demangle_symbols is not None:
        frames = (frame for stack in samples.stacks for frame in stack.split(";"))
        if not samples.stacks:
            frames = (f"{module}+{offset}" for module, offset in
                      samples.self_counts.keys() | samples.inclusive.keys())
        demangle_symbols(symbol for frame in frames
                         if (resolved := symbolizer.resolve_frame(frame)) is not None
                         for symbol in (resolved[1],))
    self_counts = collections.Counter()
    inclusive = collections.Counter()
    total = 0
    if samples.stacks:
        cached_frame_key = functools.lru_cache(maxsize=8192)(frame_key)
        for frames, count in samples.stacks.items():
            names = [cached_frame_key(frame) for frame in frames.split(";")]
            total += count
            self_counts[names[-1]] += count
            for name in set(names):
                inclusive[name] += count
    else:
        for (module, offset), count in samples.self_counts.items():
            self_counts[frame_key(f"{module}+{offset}")] += count
        for (module, offset), count in samples.inclusive.items():
            inclusive[frame_key(f"{module}+{offset}")] += count
        total = samples.total["threads"] or samples.total["samples"] or sum(samples.self_counts.values())
    return total, self_counts, inclusive


def ranked_counts(counts, top):
    return sorted(counts.items(), key=lambda item: (-item[1], item[0]))[:top]


def self_omitted_coverage(self_counts, top):
    shown = {name for name, _ in ranked_counts(self_counts, top)}
    omitted = [(name, count) for name, count in self_counts.items() if name not in shown]
    return {"symbols": len(omitted), "samples": sum(count for _, count in omitted)}


def summarize(symbolizer, samples, top):
    total, self_counts, inclusive = sample_counts(symbolizer, samples)
    lines = [f"{total} samples"]
    for title, counter in (("self", self_counts), ("inclusive", inclusive)):
        if not counter:
            continue
        lines.append(f"hottest by {title}:")
        for name, count in ranked_counts(counter, top):
            lines.append(f"  {count:8d} {100.0 * count / total if total else 0.0:5.1f}%  {name}")
    omitted = self_omitted_coverage(self_counts, top)
    if omitted["symbols"]:
        lines.append(f"self ranking omitted: {omitted['symbols']} symbols ({omitted['samples']} samples)")
    return lines


def json_report(symbolizer, samples, top):
    total, self_counts, inclusive = sample_counts(symbolizer, samples)
    return {"samples": total,
            "self": [{"symbol": name, "count": count} for name, count in ranked_counts(self_counts, top)],
            "inclusive": [{"symbol": name, "count": count} for name, count in ranked_counts(inclusive, top)],
            "self_omitted": self_omitted_coverage(self_counts, top),
            "modules": [{"name": name, "candidate_accepted": module is not None, "identity_recorded": name.lower() in samples.headers,
                         "identity_matches": module is not None and samples.headers.get(name.lower()) == (module.size, module.timestamp)}
                        for name, module in sorted(symbolizer.modules.items())]}


def comparison_capture(path, libs, label):
    samples = load(path)
    kind = capture_kind(samples, path)
    if kind == "collapsed":
        total = sum(samples.stacks.values())
    elif kind == "process-thread-address":
        total = samples.total["threads"]
    else:
        total = samples.total["samples"]
        kind = kind or "single-thread-address"
    if total <= 0:
        raise ValueError(f"{path}: comparison needs a positive sample total")
    symbolizer = Symbolizer(libs, samples.headers, warn=lambda message: print(f"warning: {label}: {message}", file=sys.stderr))
    _, self_counts, inclusive = sample_counts(symbolizer, samples, symbolizer.comparison_frame)
    unlisted_self = total - sum(self_counts.values())
    if unlisted_self < 0:
        raise ValueError(f"{path}: recorded self counts exceed the sample total")
    coverage = {
        "samples": total,
        "unresolved_self": self_counts.pop(None, 0),
        "unresolved_inclusive": inclusive.pop(None, 0),
        "unlisted_self": unlisted_self,
    }
    return kind, coverage, self_counts, inclusive


def comparison_rows(baseline, candidate, baseline_total, candidate_total, top):
    changes = []
    for key in baseline.keys() | candidate.keys():
        before = baseline[key]
        after = candidate[key]
        if before or after:
            delta = after * baseline_total - before * candidate_total
            changes.append((delta, key))
    changes.sort(key=lambda entry: (-abs(entry[0]), entry[1]))
    rows = []
    for delta, (module, symbol) in changes[:top]:
        before = baseline[(module, symbol)]
        after = candidate[(module, symbol)]
        rows.append({
            "module": module, "symbol": symbol,
            "baseline_count": before, "candidate_count": after,
            "baseline_percent": 100 * before / baseline_total,
            "candidate_percent": 100 * after / candidate_total,
            "delta_percentage_points": 100 * delta / (baseline_total * candidate_total),
        })
    return rows


def print_comparison(report):
    print(f"{report['capture_kind']} comparison")
    for label in ("baseline", "candidate"):
        coverage = report[label]
        print(f"{label}: {coverage['samples']} samples, unresolved self {coverage['unresolved_self']}, "
              f"unresolved inclusive {coverage['unresolved_inclusive']}, unlisted self {coverage['unlisted_self']}")
    if report["capture_kind"] == "process-thread-address":
        print("Process-thread counts cover the recorded hottest addresses.")
    if report["capture_kind"] != "collapsed":
        print("Address inclusive percentages can exceed 100%.")
    for metric in ("self", "inclusive"):
        print(f"{metric} (baseline -> candidate):")
        for row in report[metric]:
            print(f"  {row['baseline_count']:8d} {row['baseline_percent']:6.1f}% -> "
                  f"{row['candidate_count']:8d} {row['candidate_percent']:6.1f}%  "
                  f"{row['delta_percentage_points']:+6.1f} pp  {row['module']}!{row['symbol']}")


def compare_samples(args):
    baseline_kind, baseline, baseline_self, baseline_inclusive = comparison_capture(args.samples, args.libs, "baseline")
    candidate_kind, candidate, candidate_self, candidate_inclusive = comparison_capture(args.compare, args.compare_libs, "candidate")
    if baseline_kind != candidate_kind:
        raise ValueError(f"capture kinds differ: baseline is {baseline_kind}, candidate is {candidate_kind}")
    totals = baseline["samples"], candidate["samples"]
    report = {
        "capture_kind": baseline_kind,
        "baseline": baseline,
        "candidate": candidate,
        "self": comparison_rows(baseline_self, candidate_self, *totals, args.top),
        "inclusive": comparison_rows(baseline_inclusive, candidate_inclusive, *totals, args.top),
    }
    if args.json:
        print(json.dumps(report, ensure_ascii=True))
    else:
        print_comparison(report)
    return 0


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description=DESCRIPTION, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("samples", help="collapsed-stack file or address file written by a Windows sampler")
    parser.add_argument("--libs", action="append", required=True, help="directory holding the modules that ran (repeatable)")
    parser.add_argument("--since", help="an earlier copy of the same file, subtracted to keep the samples taken after it")
    parser.add_argument("--compare", help="compare the positional baseline with this saved candidate capture")
    parser.add_argument("--compare-libs", action="append", help="directory holding the candidate's modules (repeatable)")
    parser.add_argument("--out", help="write the symbolized collapsed stacks to this file")
    parser.add_argument("--top", type=int, default=30, help="functions listed per table (default 30)")
    parser.add_argument("--demangle", action="store_true", help="demangle C++ names with c++filt when it is on PATH")
    parser.add_argument("--thread", help="keep only this thread of an APS5_SAMPLE_THREADS file")
    parser.add_argument("--unverified", action="store_true", help="also symbolize modules the samples have no '# module' record for")
    parser.add_argument("--json", action="store_true", help="write counts, symbols and module identity status as JSON; --out still writes collapsed stacks")

    parser.add_argument("--require-matching-window", action="store_true",
                        help="with --since, require matching module records and nondecreasing cumulative counters; records cannot prove a common process")
    args = parser.parse_args(argv)
    if args.top < 1:
        parser.error("--top must be positive")
    if args.require_matching_window and not args.since:
        parser.error("--require-matching-window needs --since")
    if args.compare is not None and not args.compare_libs:
        parser.error("--compare needs --compare-libs")
    if args.compare is None and args.compare_libs:
        parser.error("--compare-libs needs --compare")
    if args.compare is not None and (args.since is not None or args.out is not None or args.thread is not None or args.unverified or args.demangle):
        parser.error("--compare cannot be used with --since, --out, --thread, --unverified or --demangle")
    try:
        if args.compare is not None:
            return compare_samples(args)
        return symbolize(parser, args)
    except (OSError, ValueError) as error:
        parser.error(str(error))


def symbolize(parser, args):
    if args.out:
        output = Path(args.out)
        for source in (args.samples, args.since):
            if source is not None:
                source = Path(source)
                if os.path.realpath(source) == os.path.realpath(output) or (source.exists() and output.exists() and source.samefile(output)):
                    parser.error("symbolized output must be separate from the sample captures")
    samples = load(args.samples, args.thread)
    if args.thread is not None and samples.threads and args.thread not in samples.threads:
        raise ValueError(f"{args.samples}: thread {args.thread} is not in the capture (threads: {', '.join(sorted(samples.threads, key=int))})")
    if args.out and not samples.stacks:
        parser.error("--out needs a collapsed-stack file")
    if args.since:
        earlier = load(args.since, args.thread)
        if samples.capture_format and earlier.capture_format and samples.capture_format != earlier.capture_format:
            raise ValueError(f"{args.since}: sample captures use different data formats")
        samples = window(samples, earlier, require_matching=args.require_matching_window)
    if args.out and samples.stacks:
        referenced_modules = {name.lower() for name, _ in samples.self_counts}
        referenced_modules.update(name.lower() for name, _ in samples.inclusive)
        for frames in samples.stacks:
            for frame in frames.split(";"):
                name, separator, _ = split_frame_offset(frame)
                if separator:
                    referenced_modules.add(name.lower())
        module_output_alias = False
        for directory in args.libs:
            for source in Path(directory).iterdir():
                if not source.is_file() or not (os.path.realpath(source) == os.path.realpath(output) or
                                                (source.exists() and output.exists() and source.samefile(output))):
                    continue
                if source.name.lower() in referenced_modules or source.suffix.lower() in (".prx", ".dll", ".exe"):
                    module_output_alias = True
                    continue
                try:
                    with source.open("rb") as module:
                        if module.read(2) == b"MZ":
                            module_output_alias = True
                except OSError:
                    module_output_alias = True
        if module_output_alias:
            parser.error("symbolized output must be separate from module inputs")
    symbolizer = Symbolizer(args.libs, samples.headers, args.demangle, warn=lambda text: print("warning: " + text, file=sys.stderr), unverified=args.unverified)
    if args.json:
        lines = [json.dumps(json_report(symbolizer, samples, args.top), ensure_ascii=True)]
    else:
        lines = summarize(symbolizer, samples, args.top)
    if args.out:
        if not samples.stacks:
            parser.error("--out needs a collapsed-stack file")
        with open(args.out, "w", encoding="utf-8") as output:
            for frames, count in samples.stacks.items():
                output.write(";".join(symbolizer.frame(frame) for frame in frames.split(";")) + f" {count}\n")
    for line in lines:
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
