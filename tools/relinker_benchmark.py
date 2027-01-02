import argparse
import base64
import hashlib
import json
import math
import os
import random
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

PT_LOAD = 1
PT_DYNAMIC = 2
PT_TLS = 7
PT_GNU_EH_FRAME = 0x6474E550
PT_SCE_DYNLIBDATA = 0x61000000
ET_SCE_DYNEXEC = 0xFE10
SEGMENT_ALIGN = 0x4000
CODE_FILE_OFFSET = 0x4000
NID_ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"
MODULES = ("libBenchCore", "libBenchGraphics", "libBenchAudio", "libBenchNet")
TLS_FILE_SIZE = 0x80
TLS_MEMORY_SIZE = 0x200
DATA_BLOCK = 0x1000
DEFAULT_ARGS = ("--skip-sce-module", "--windows", "--registry")

PROLOGUE = bytes.fromhex("55 48 89 e5 53 48 83 ec 28")
EPILOGUE = bytes.fromhex("48 83 c4 28 5b 5d c3")
GUARD_LOAD = bytes.fromhex("64 48 8b 04 25 28 00 00 00 48 89 45 f0")
GUARD_CHECK = bytes.fromhex("48 8b 45 f0 64 48 33 04 25 28 00 00 00 74 05")
LEAF_PUSHES = (bytes.fromhex("53"), bytes.fromhex("53 41 56"))
LEAF_POPS = (bytes.fromhex("5b c3"), bytes.fromhex("41 5e 5b c3"))

PLAIN = tuple(bytes.fromhex(text) for text in (
    "48 8b 45 e8", "48 89 4d e0", "48 8b 54 24 10", "48 89 74 24 08", "48 01 c8", "6b c1 1f",
    "48 8d 7c 88 08", "31 d2", "f3 0f 10 40 04", "0f 28 c8", "c5 f4 58 c2", "83 f8 10", "48 85 ff",
    "b8 2a 00 00 00", "48 89 c3", "48 c1 e0 04", "0f b6 4f 01", "89 47 0c", "48 63 d0",
    "c5 fa 10 44 24 10", "c5 f8 11 44 24 20", "48 8b 07", "48 89 06", "4c 8d 04 76", "41 8b 40 08",
))
LEAF_PLAIN = tuple(bytes.fromhex(text) for text in (
    "48 01 c8", "6b c1 1f", "48 8d 7c 88 08", "31 d2", "f3 0f 10 40 04", "0f 28 c8", "83 f8 10",
    "48 85 ff", "48 89 c3", "48 c1 e0 04", "0f b6 4f 01", "89 47 0c", "48 63 d0", "48 8b 07",
))
RED_ZONE = tuple(bytes.fromhex(text) for text in (
    "48 89 7c 24 f0", "48 8b 44 24 f0", "48 89 74 24 e8", "48 8b 4c 24 e8", "c5 f8 11 44 24 e0", "c5 f8 10 4c 24 e0",
))
TLS_LOADS = tuple(bytes.fromhex(text) for text in (
    "64 48 8b 04 25 00 00 00 00 48 8b 80 40 00 00 00",
    "64 48 8b 0c 25 00 00 00 00 48 8b 49 10",
    "64 48 8b 14 25 c0 ff ff ff",
))
GS_LOAD = bytes.fromhex("65 48 8b 04 25 10 00 00 00")
CACHE_FLUSHES = tuple(bytes.fromhex(text) for text in ("0f ae 3f", "66 0f ae 3f", "66 0f ae 37"))
AMD_ONLY = tuple(bytes.fromhex(text) for text in ("66 0f 78 c0 08 00 48 85 ff", "c5 f8 53 c1 48 89 c3", "f3 0f 2b 07 48 01 c8"))

OPERATIONS = (
    ("plain", 640), ("call", 70), ("plt", 40), ("got", 25), ("function_address", 12), ("data", 30),
    ("data_import", 10), ("skip", 60), ("loop", 25), ("tls", 12), ("gs", 1), ("flush", 2), ("amd", 3),
)
LEAF_OPERATIONS = (("plain", 70), ("red_zone", 25), ("skip", 5))


def align(value, alignment):
    return (value + alignment - 1) & ~(alignment - 1)


class Image:
    def __init__(self, seed, code_bytes):
        self.random = random.Random(seed)
        self.code_budget = code_bytes
        self.code = bytearray()
        self.functions = []
        self.fixups = []
        self.import_count = max(64, code_bytes // 8192)
        self.data_import_count = max(16, self.import_count // 16)
        self.guard_failure = 0

    def emit_fixup(self, opcode, kind, index):
        self.code += opcode
        self.fixups.append((len(self.code), kind, index))
        self.code += b"\0\0\0\0"

    def emit_skip(self, operations):
        follower = self.random.choice(operations)
        self.code += bytes((0x70 | self.random.randrange(16), len(follower)))
        self.code += follower

    def emit_loop(self, starts, begin):
        target = starts[self.random.randrange(len(starts))] if starts else begin
        distance = target - (len(self.code) + 2)
        if distance >= -128:
            self.code += bytes((0x75, distance & 0xFF))
        else:
            self.code += b"\x0f\x85" + struct.pack("<i", target - (len(self.code) + 6))

    def framed_function(self, count):
        rng = self.random
        begin = len(self.code)
        guarded = rng.random() < 0.3
        self.code += PROLOGUE
        if guarded:
            self.code += GUARD_LOAD
        starts = []
        names = [name for name, _ in OPERATIONS]
        weights = [weight for _, weight in OPERATIONS]
        for operation in rng.choices(names, weights, k=count):
            starts.append(len(self.code))
            if operation == "plain":
                self.code += rng.choice(PLAIN)
            elif operation == "call":
                if self.functions:
                    self.emit_fixup(b"\xe8", "function", rng.randrange(len(self.functions)))
                else:
                    self.emit_fixup(b"\xe8", "plt", rng.randrange(self.import_count))
            elif operation == "plt":
                self.emit_fixup(b"\xe8", "plt", rng.randrange(self.import_count))
            elif operation == "got":
                self.emit_fixup(b"\xff\x15", "got", rng.randrange(self.import_count))
            elif operation == "function_address":
                if self.functions:
                    self.emit_fixup(b"\x48\x8d\x05", "function", rng.randrange(len(self.functions)))
                else:
                    self.code += rng.choice(PLAIN)
            elif operation == "data":
                self.emit_fixup(b"\x48\x8d\x35", "data", rng.randrange(DATA_BLOCK // 8))
            elif operation == "data_import":
                self.emit_fixup(b"\x48\x8b\x05", "data_import", rng.randrange(self.data_import_count))
            elif operation == "skip":
                self.emit_skip(PLAIN)
            elif operation == "loop":
                self.emit_loop(starts[:-1], begin)
            elif operation == "tls":
                self.code += rng.choice(TLS_LOADS)
            elif operation == "gs":
                self.code += GS_LOAD
            elif operation == "flush":
                self.code += rng.choice(CACHE_FLUSHES)
            else:
                self.code += rng.choice(AMD_ONLY)
        if guarded:
            self.code += GUARD_CHECK
            self.emit_fixup(b"\xe8", "plt", self.guard_failure)
        self.code += EPILOGUE
        return begin

    def leaf_function(self, count):
        rng = self.random
        begin = len(self.code)
        pushes = rng.randrange(len(LEAF_PUSHES) + 1)
        if pushes:
            self.code += LEAF_PUSHES[pushes - 1]
        starts = []
        names = [name for name, _ in LEAF_OPERATIONS]
        weights = [weight for _, weight in LEAF_OPERATIONS]
        for operation in rng.choices(names, weights, k=count):
            starts.append(len(self.code))
            if operation == "plain":
                self.code += rng.choice(LEAF_PLAIN)
            elif operation == "red_zone":
                self.code += rng.choice(RED_ZONE)
            else:
                self.emit_skip(LEAF_PLAIN)
        self.code += LEAF_POPS[pushes - 1] if pushes else b"\xc3"
        return begin

    def build_code(self):
        rng = self.random
        limit = self.code_budget - 16 * (self.import_count + 1)
        while len(self.code) < limit:
            if rng.random() < 0.25:
                begin = self.leaf_function(rng.randrange(2, 24))
            else:
                begin = self.framed_function(min(400, int(rng.expovariate(1 / 30)) + 2))
            self.functions.append((begin, len(self.code) - begin))
            self.code += b"\xcc" * (align(len(self.code), 16) - len(self.code))
        if not self.functions:
            raise ValueError("code size is too small to generate any functions")
        self.plt = len(self.code)

    def layout(self):
        function_count = len(self.functions)
        self.data_va = align(self.plt + 16 * (self.import_count + 1), SEGMENT_ALIGN)
        self.eh_frame_header = self.data_va
        self.eh_frame = align(self.eh_frame_header + 12 + 8 * function_count, 16)
        self.dynamic = align(self.eh_frame + 24 + 20 * function_count + 4, 16)
        self.tags_count = 2 * len(MODULES) + 13
        self.got = align(self.dynamic + 16 * self.tags_count, 16)
        self.data_got = self.got + 8 * (3 + self.import_count)
        self.pointer_count = function_count // 3
        self.pointers = self.data_got + 8 * self.data_import_count
        self.tls = align(self.pointers + 8 * self.pointer_count, 16)
        self.data = self.tls + TLS_FILE_SIZE
        self.data_end = self.data + DATA_BLOCK
        self.code_size = self.plt + 16 * (self.import_count + 1)

    def resolve(self):
        for position, kind, index in self.fixups:
            if kind == "function":
                target = self.functions[index][0]
            elif kind == "plt":
                target = self.plt + 16 * (index + 1)
            elif kind == "got":
                target = self.got + 8 * (3 + index)
            elif kind == "data_import":
                target = self.data_got + 8 * index
            else:
                target = self.data + 8 * index
            struct.pack_into("<i", self.code, position, target - (position + 4))
        self.code += b"\xff\x35" + struct.pack("<i", self.got + 8 - (self.plt + 6))
        self.code += b"\xff\x25" + struct.pack("<i", self.got + 16 - (self.plt + 12)) + b"\x0f\x1f\x40\x00"
        for index in range(self.import_count):
            stub = self.plt + 16 * (index + 1)
            self.code += b"\xff\x25" + struct.pack("<i", self.got + 8 * (3 + index) - (stub + 6))
            self.code += b"\x68" + struct.pack("<I", index)
            self.code += b"\xe9" + struct.pack("<i", self.plt - (stub + 16))

    def nid(self, used):
        while True:
            name = "".join(self.random.choice(NID_ALPHABET) for _ in range(11))
            if name not in used:
                used.add(name)
                return name

    def build_tables(self):
        strings = bytearray(b"\0")
        names = {}

        def string(text):
            if text not in names:
                names[text] = len(strings)
                strings.extend(text.encode() + b"\0")
            return names[text]

        needed = [string(module + ".prx") for module in MODULES]
        modules = [string(module) for module in MODULES]
        used = set()
        symbols = bytearray(24)
        imports = []
        for index in range(self.import_count + self.data_import_count):
            module = self.random.randrange(len(MODULES))
            name = "%s#%s#%s" % (self.nid(used), NID_ALPHABET[module + 1], NID_ALPHABET[module + 1])
            kind = 2 if index < self.import_count else 1
            symbols += struct.pack("<IBBHQQ", string(name), 0x10 | kind, 0, 0, 0, 0)
            imports.append(len(symbols) // 24 - 1)
        exports = self.random.sample(range(len(self.functions)), min(64, len(self.functions)))
        for function in sorted(exports):
            begin, size = self.functions[function]
            symbols += struct.pack("<IBBHQQ", string(self.nid(used) + "#A#A"), 0x12, 0, 1, begin, size)
        rela = bytearray()
        for index in range(self.pointer_count):
            function = self.functions[(index * 7919) % len(self.functions)][0]
            rela += struct.pack("<QQq", self.pointers + 8 * index, 8, function)
        for index in range(self.data_import_count):
            rela += struct.pack("<QQq", self.data_got + 8 * index, (imports[self.import_count + index] << 32) | 6, 0)
        jmprel = bytearray()
        for index in range(self.import_count):
            jmprel += struct.pack("<QQq", self.got + 8 * (3 + index), (imports[index] << 32) | 7, 0)
        strings += b"\0" * (align(len(strings), 8) - len(strings))
        self.dynlib = bytearray()
        offsets = {}
        for name, blob in (("strings", strings), ("symbols", symbols), ("rela", rela), ("jmprel", jmprel)):
            offsets[name] = len(self.dynlib)
            self.dynlib += blob
        tags = [(1, offset) for offset in needed]
        tags += [(0x61000045, ((index + 1) << 48) | offset) for index, offset in enumerate(modules)]
        tags += [
            (0x61000035, offsets["strings"]), (0x61000037, len(strings)),
            (0x61000039, offsets["symbols"]), (0x6100003B, 24), (0x6100003F, len(symbols)),
            (0x6100002F, offsets["rela"]), (0x61000031, len(rela)), (0x61000033, 24),
            (0x61000027, self.got), (0x61000029, offsets["jmprel"]), (0x6100002B, 7), (0x6100002D, len(jmprel)),
            (0, 0),
        ]
        tags += [(0, 0)] * (self.tags_count - len(tags))
        self.tags = tags

    def build_data(self):
        data = bytearray(self.data_end - self.data_va)

        def put(address, blob):
            data[address - self.data_va:address - self.data_va + len(blob)] = blob

        function_count = len(self.functions)
        header = struct.pack("<BBBBiI", 1, 0x1B, 0x03, 0x3B, self.eh_frame - (self.eh_frame_header + 4), function_count)
        table = bytearray()
        frames = bytearray(struct.pack("<I", 20) + b"\0\0\0\0\x01zR\0\x01\x78\x10\x01\x1b\0\0\0")
        frames += b"\0" * 4
        for begin, size in self.functions:
            fde = self.eh_frame + len(frames)
            frames += struct.pack("<IIiiB3x", 16, fde + 4 - self.eh_frame, begin - (fde + 8), size, 0)
            table += struct.pack("<ii", begin - self.eh_frame_header, fde - self.eh_frame_header)
        frames += b"\0\0\0\0"
        put(self.eh_frame_header, header + table)
        put(self.eh_frame, frames)
        put(self.dynamic, b"".join(struct.pack("<qQ", *tag) for tag in self.tags))
        put(self.got + 8 * 3, b"".join(struct.pack("<Q", self.plt + 16 * (index + 1) + 6) for index in range(self.import_count)))
        put(self.tls, bytes(range(TLS_FILE_SIZE)))
        put(self.data, bytes(self.random.getrandbits(8) for _ in range(DATA_BLOCK)))
        return data

    def build(self):
        self.build_code()
        self.layout()
        self.resolve()
        self.build_tables()
        data = self.build_data()
        data_offset = CODE_FILE_OFFSET + self.data_va
        dynlib_offset = align(data_offset + len(data), 16)
        headers = [
            (PT_LOAD, 5, CODE_FILE_OFFSET, 0, len(self.code), len(self.code), SEGMENT_ALIGN),
            (PT_LOAD, 6, data_offset, self.data_va, len(data), len(data), SEGMENT_ALIGN),
            (PT_DYNAMIC, 6, data_offset + self.dynamic - self.data_va, self.dynamic, 16 * len(self.tags), 16 * len(self.tags), 8),
            (PT_SCE_DYNLIBDATA, 4, dynlib_offset, 0, len(self.dynlib), len(self.dynlib), 16),
            (PT_GNU_EH_FRAME, 4, data_offset, self.eh_frame_header, 12 + 8 * len(self.functions), 12 + 8 * len(self.functions), 4),
            (PT_TLS, 4, data_offset + self.tls - self.data_va, self.tls, TLS_FILE_SIZE, TLS_MEMORY_SIZE, 16),
        ]
        image = bytearray(dynlib_offset + len(self.dynlib))
        image[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
        struct.pack_into("<HHIQQQIHHHHHH", image, 16, ET_SCE_DYNEXEC, 62, 1, self.functions[0][0], 64, 0, 0, 64, 56, len(headers), 64, 0, 0)
        for index, (kind, flags, offset, address, file_size, memory_size, alignment) in enumerate(headers):
            struct.pack_into("<IIQQQQQQ", image, 64 + 56 * index, kind, flags, offset, address, address, file_size, memory_size, alignment)
        image[CODE_FILE_OFFSET:CODE_FILE_OFFSET + len(self.code)] = self.code
        image[data_offset:data_offset + len(data)] = data
        image[dynlib_offset:] = self.dynlib
        return bytes(image)


def generate(code_mib, seed=707):
    code_size = code_mib * 1024 * 1024
    if not math.isfinite(code_size) or code_size <= 0:
        raise ValueError("code size must be positive and finite")
    return Image(seed, int(code_size)).build()


def describe(image):
    return hashlib.sha256(image).hexdigest()


class Measurement:
    def __init__(self, wall, cpu, peak_working_set, peak_commit, outputs):
        self.wall = wall
        self.cpu = cpu
        self.peak_working_set = peak_working_set
        self.peak_commit = peak_commit
        self.outputs = outputs


def measure_windows(command):
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD), ("PeakWorkingSetSize", ctypes.c_size_t),
                    ("WorkingSetSize", ctypes.c_size_t), ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPagedPoolUsage", ctypes.c_size_t), ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaNonPagedPoolUsage", ctypes.c_size_t), ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    kernel32.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
    start = time.perf_counter()
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    stdout, stderr = process.communicate()
    wall = time.perf_counter() - start
    handle = wintypes.HANDLE(int(process._handle))
    counters = Counters()
    counters.cb = ctypes.sizeof(Counters)
    if not kernel32.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
        raise ctypes.WinError(ctypes.get_last_error())
    times = [wintypes.FILETIME() for _ in range(4)]
    if not kernel32.GetProcessTimes(handle, *(ctypes.byref(value) for value in times)):
        raise ctypes.WinError(ctypes.get_last_error())
    ticks = [(value.dwHighDateTime << 32) | value.dwLowDateTime for value in times]
    return process.returncode, stdout, stderr, wall, (ticks[2] + ticks[3]) / 1e7, counters.PeakWorkingSetSize, counters.PeakPagefileUsage


_POSIX_RUNNER = (
    "import base64,json,os,subprocess,sys,tempfile,time\n"
    "with tempfile.TemporaryFile() as err:\n"
    "    start=time.perf_counter()\n"
    "    proc=subprocess.Popen(sys.argv[1:],stdout=subprocess.DEVNULL,stderr=err)\n"
    "    _,status,usage=os.wait4(proc.pid,0)\n"
    "    wall=time.perf_counter()-start\n"
    "    err.seek(0)\n"
    "    raw=err.read()\n"
    "print(json.dumps({"
    "'code':os.waitstatus_to_exitcode(status),"
    "'wall':wall,"
    "'cpu':usage.ru_utime+usage.ru_stime,"
    "'peak':usage.ru_maxrss,"
    "'err':base64.b64encode(raw[-8192:]).decode('ascii')"
    "}))\n"
)


def measure_posix(command):
    completed = subprocess.run(
        [sys.executable, "-I", "-S", "-c", _POSIX_RUNNER, *command],
        capture_output=True,
        check=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    payload = json.loads(completed.stdout)
    scale = 1 if sys.platform == "darwin" else 1024
    return payload["code"], b"", base64.b64decode(payload["err"]), payload["wall"], payload["cpu"], payload["peak"] * scale, 0


def convert(relinker, source, work, arguments):
    output = work / ("output.exe" if "--windows" in arguments else "output.elf")
    measure = measure_windows if os.name == "nt" else measure_posix
    code, stdout, stderr, wall, cpu, peak, commit = measure([str(relinker), *arguments, str(source), str(output)])
    if code != 0:
        raise RuntimeError("%s exited with %d\n%s\n%s" % (relinker, code, stdout.decode(errors="replace")[-4000:], stderr.decode(errors="replace")[-4000:]))
    if not output.is_file() or output.stat().st_size == 0:
        raise RuntimeError("%s exited with 0 but produced no nonempty %s (arm: %s)"
                           % (relinker, output.name, " ".join(arguments)))
    outputs = {path.name: describe(path.read_bytes()) for path in sorted(work.iterdir()) if path != source}
    for path in work.iterdir():
        if path != source:
            path.unlink()
    return Measurement(wall, cpu, peak, commit, outputs)


def spread(values):
    middle = statistics.median(values)
    return (max(values) - min(values)) / middle * 100 if middle else 0.0


def summary(name, values, unit, scale):
    middle = statistics.median(values)
    return "%-10s median %10.3f %s  min %10.3f  max %10.3f  spread %5.1f%%" % (name, middle / scale, unit, min(values) / scale, max(values) / scale, spread(values))


def output_differences(results):
    reference = results[0][0].outputs
    differences = []
    rounds = max(map(len, results.values()), default=0)
    for round_index in range(rounds):
        for arm, measurements in sorted(results.items()):
            if (arm == 0 and round_index == 0) or round_index >= len(measurements):
                continue
            observed = measurements[round_index].outputs
            for name in sorted(reference.keys() | observed.keys()):
                expected = reference.get(name)
                actual = observed.get(name)
                if expected == actual:
                    continue
                if expected is None:
                    detail = "added %s sha256 %s" % (name, actual)
                elif actual is None:
                    detail = "missing %s sha256 %s" % (name, expected)
                else:
                    detail = "changed %s sha256 %s -> %s" % (name, expected, actual)
                differences.append("output mismatch round %d arm %d %s" % (round_index + 1, arm, detail))
    return differences


def benchmark(relinkers, image, runs, arguments, work):
    source = work / "large.elf"
    source.write_bytes(image)
    results = {index: [] for index in range(len(relinkers))}
    for round_index in range(runs):
        order = list(range(len(relinkers)))
        if round_index % 2:
            order.reverse()
        for index in order:
            measurement = convert(relinkers[index], source, work, arguments)
            results[index].append(measurement)
            print("round %d arm %d: wall %.3f s cpu %.3f s peak working set %.1f MiB peak commit %.1f MiB" % (
                round_index + 1, index, measurement.wall, measurement.cpu, measurement.peak_working_set / 2**20, measurement.peak_commit / 2**20), flush=True)
    source.unlink()
    reference = results[0][0].outputs
    identical = all(measurement.outputs == reference for values in results.values() for measurement in values)
    return results, identical


def report(relinkers, results, identical):
    for index, relinker in enumerate(relinkers):
        values = results[index]
        print("arm %d: %s" % (index, relinker))
        print("  " + summary("wall", [value.wall for value in values], "s", 1))
        print("  " + summary("cpu", [value.cpu for value in values], "s", 1))
        print("  " + summary("peak ws", [value.peak_working_set for value in values], "MiB", 2**20))
        if any(value.peak_commit for value in values):
            print("  " + summary("commit", [value.peak_commit for value in values], "MiB", 2**20))
    for index in range(1, len(relinkers)):
        for name in ("wall", "cpu", "peak_working_set"):
            if any(getattr(base, name) == 0 for base, _ in zip(results[0], results[index])):
                print("arm %d / arm 0 %-17s unavailable (zero baseline)" % (index, name))
                continue
            ratios = [getattr(change, name) / getattr(base, name) for base, change in zip(results[0], results[index])]
            print("arm %d / arm 0 %-17s median x%.3f  min x%.3f  max x%.3f" % (index, name, statistics.median(ratios), min(ratios), max(ratios)))
    for name, digest in sorted(results[0][0].outputs.items()):
        print("output %s sha256 %s" % (name, digest))
    for difference in output_differences(results):
        print(difference)
    print("outputs identical across runs and arms: %s" % ("yes" if identical else "NO"))


def main(argv=None):
    parser = argparse.ArgumentParser(description="Generate a large synthetic PS5 executable and time relinker conversions of it.")
    parser.add_argument("--code-mib", type=float, default=32, help="size of the generated code segment in MiB")
    parser.add_argument("--seed", type=int, default=707)
    parser.add_argument("--write", type=Path, help="write the generated executable to this path and exit")
    parser.add_argument("--relinker", type=Path, action="append", default=[], help="relinker to time; repeat for an interleaved A/B")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--work", type=Path, help="parent of the temporary directory that holds the input and outputs")
    parser.add_argument("arguments", nargs="*", help="relinker options; default: %s" % " ".join(DEFAULT_ARGS))
    options = parser.parse_args(argv)
    if options.runs < 1:
        parser.error("--runs must be at least 1")
    if not options.write and not options.relinker:
        parser.error("--relinker or --write is required")
    if not options.write:
        for path in options.relinker:
            if not path.is_file():
                parser.error("--relinker is not a file: %s" % path)
    started = time.perf_counter()
    try:
        image = generate(options.code_mib, options.seed)
    except ValueError as error:
        parser.error("--code-mib: %s" % error)
    print("input: %.1f MiB, sha256 %s, generated in %.1f s" % (len(image) / 2**20, describe(image), time.perf_counter() - started), flush=True)
    if options.write:
        try:
            options.write.write_bytes(image)
        except OSError as error:
            parser.error("--write: %s" % error)
        return 0
    relinkers = [path.resolve() for path in options.relinker]
    arguments = options.arguments or list(DEFAULT_ARGS)
    if options.work:
        options.work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="relinker-benchmark-", dir=options.work) as directory:
        results, identical = benchmark(relinkers, image, options.runs, arguments, Path(directory))
    report(relinkers, results, identical)
    return 0 if identical else 1


if __name__ == "__main__":
    sys.exit(main())
