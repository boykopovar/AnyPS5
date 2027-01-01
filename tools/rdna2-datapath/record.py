import argparse
import os
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hw-oracle"))

import hw_oracle

FULL = (("rcp", 0), ("rsq", 0), ("rsq", 1), ("sqrt", 0), ("sqrt", 1))
OPS = ("rcp", "rsq", "sqrt")
CHUNK = 1 << 16
FRACTION = (1 << 52) - 1


def run(op, inputs, keep):
    rows = [(x & 0xffffffff, x >> 32, 0, 0) for x in inputs]
    results = hw_oracle.run(f"  v_{op}_f64 v[10:11], v[4:5]\n", rows, ieee=0, denorm32=3, denorm16=3 if keep else 0,
                            dx10_clamp=0, round32=0, round16=0, fp16_overflow=0)
    return [(result[1] << 32) | result[0] for result in results]


def full_inputs(parity):
    high = 0x3ff00000 + (parity << 20)
    return [((high + i) << 32) | (k << 29) for i in range(1 << 20) for k in range(8)]


BOUNDARY_FIELDS = (0, 1, 2, 0x3fe, 0x3ff, 0x400, 0x401, 0x7fd, 0x7fe, 0x7ff)
BOUNDARY_FRACTIONS = (0, 1, 2, (1 << 23) - 1, 1 << 23, (1 << 29) - 1, 1 << 29, FRACTION, FRACTION - 1, 1 << 51)
BOUNDARY = 2 * len(BOUNDARY_FIELDS) * len(BOUNDARY_FRACTIONS)


def sample_inputs(count, seed):
    rng = random.Random(seed)
    inputs = []
    for sign in (0, 1):
        for field in BOUNDARY_FIELDS:
            for fraction in BOUNDARY_FRACTIONS:
                inputs.append((sign << 63) | (field << 52) | fraction)
    while len(inputs) < count:
        kind = rng.randrange(6)
        sign = rng.getrandbits(1) << 63 if rng.randrange(8) == 0 else 0
        fraction = rng.getrandbits(52)
        if kind == 0:
            field = rng.randrange(0x800)
        elif kind == 1:
            field = 1023 + rng.randrange(-40, 40)
        elif kind == 2:
            field = 0
            fraction >>= rng.randrange(52)
        elif kind == 3:
            field = 1023 + rng.randrange(-4, 4)
            fraction &= (1 << 29) - 1
        elif kind == 4:
            field = 1023 + rng.randrange(-4, 4)
            fraction |= FRACTION ^ ((1 << rng.randrange(30)) - 1)
        else:
            field = rng.choice((1, 2, 0x7fd, 0x7fe))
        inputs.append(sign | (field << 52) | fraction)
    return inputs


def record(op, inputs, keep, path, pairs):
    partial = path.with_name(path.name + ".partial")
    with partial.open("wb") as out:
        for start in range(0, len(inputs), CHUNK):
            chunk = inputs[start:start + CHUNK]
            results = run(op, chunk, keep)
            if pairs:
                out.write(b"".join(struct.pack("<2Q", x, y) for x, y in zip(chunk, results)))
            else:
                out.write(b"".join(struct.pack("<Q", y) for y in results))
    partial.replace(path)
    print(f"recorded {path}", flush=True)


def main():
    parser = argparse.ArgumentParser(description="Record v_rcp_f64, v_rsq_f64 and v_sqrt_f64 on the local RDNA 2 GPU through tools/hw-oracle.")
    parser.add_argument("output", type=Path, help="directory for the recordings")
    parser.add_argument("--samples", type=int, default=1 << 20, help=f"inputs per instruction and denormal mode in the model check sweep, at least the {BOUNDARY} boundary inputs")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    if hw_oracle.runtime() == "vulkan":
        parser.error("HW_ORACLE_RUNTIME=vulkan records the recompiler's output, not the GPU's")
    if args.samples < BOUNDARY:
        parser.error(f"--samples must be at least {BOUNDARY}, the number of boundary inputs")
    args.output.mkdir(parents=True, exist_ok=True)
    with (args.output / "record.lock").open("w") as lock:
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            parser.error(f"another record.py is writing {args.output}")
        (args.output / "samples.txt").unlink(missing_ok=True)
        for op, parity in FULL:
            record(op, full_inputs(parity), True, args.output / f"{op}_e{parity}.bin", False)
        samples = sample_inputs(args.samples, args.seed)
        for op in OPS:
            for keep in (True, False):
                record(op, samples, keep, args.output / f"{op}_{'keep' if keep else 'flush'}.bin", True)
        (args.output / "samples.txt").write_text(f"{len(samples)}\n")


if __name__ == "__main__":
    main()
