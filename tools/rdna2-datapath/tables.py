import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
EMITTER = HERE.parents[1] / "core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterFloat64.cpp"
TABLES = (("ReciprocalRows", (("rcp", 0),)), ("RootReciprocalRows", (("rsq", 0), ("rsq", 1))), ("RootRows", (("sqrt", 0), ("sqrt", 1))))
UNITS = (("ReciprocalUnit", "rcp"), ("RootReciprocalUnit", "rsq"), ("RootUnit", "sqrt"))


def build(work):
    binary = work / "solve"
    subprocess.run([os.environ.get("CXX", "c++"), "-O2", "-std=c++20", str(HERE / "solve.cpp"), "-o", str(binary)], check=True)
    return binary


def solve(binary, data, op, parity):
    result = subprocess.run([str(binary), "solve", op, str(data / f"{op}_e{parity}.bin")], capture_output=True, text=True, encoding="utf-8")
    sys.stderr.write(result.stderr)
    if result.returncode != 0:
        raise SystemExit(f"{op} at exponent parity {parity}: some segments have no exact fit")
    rows = []
    for line in result.stdout.splitlines():
        index, base, slope, curve, step, cubic, _, divisor = (int(value) for value in line.split())
        if index != len(rows) or step != 2 or divisor & (divisor - 1):
            raise SystemExit(f"{op} at exponent parity {parity}, segment {index}: step {step} and divisor {divisor} do not fit the datapath")
        rows.append((base, slope, curve, cubic, divisor))
    return rows


def source(name, rows):
    lines = [f"constexpr std::array<DatapathRow, {len(rows)}> {name}{{{{"]
    lines += [f"    {{{base}ll, {slope}, {curve}, {cubic}, {divisor.bit_length() - 1}u}}," for base, slope, curve, cubic, divisor in rows]
    return "\n".join(lines + ["}};"])


def main():
    parser = argparse.ArgumentParser(description="Fit the v_rcp_f64, v_rsq_f64 and v_sqrt_f64 datapath rows to recordings from record.py.")
    parser.add_argument("data", type=Path, help="directory written by record.py")
    parser.add_argument("--check", action="store_true", help="compare the rows with SpirvAluEmitterFloat64.cpp and replay the model on the sample recordings")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        binary = build(work)
        solved = {name: [(op, parity, solve(binary, args.data, op, parity)) for op, parity in sets] for name, sets in TABLES}
        texts = {name: source(name, [row for _, _, rows in sets for row in rows]) for name, sets in solved.items()}
        if not args.check:
            print("\n\n".join(texts.values()))
            return 0
        failed = 0
        emitter = EMITTER.read_text()
        for name, text in texts.items():
            match = re.search(rf"constexpr std::array<DatapathRow, \d+> {name}\{{\{{.*?\n\}}\}};", emitter, re.S)
            same = match is not None and match.group(0) == text
            print(f"{name}: {'matches' if same else 'differs from'} {EMITTER.name}")
            failed += not same
        for name, op in UNITS:
            match = re.search(rf"constexpr DatapathUnit {name}\{{([^}}]*)\}};", emitter)
            emitted = [int(value.strip().rstrip("u")) for value in match.group(1).split(",")] if match else None
            solver = [int(value) for value in subprocess.run([str(binary), "units", op], capture_output=True, text=True, encoding="utf-8", check=True).stdout.split()]
            same = emitted == solver
            print(f"{name}: {'matches' if same else 'differs from'} {EMITTER.name}")
            failed += not same
        count = (args.data / "samples.txt").read_text().strip()
        table = work / "rows.txt"
        table.write_text("".join(f"{op} {parity} {' '.join(map(str, row))}\n" for sets in solved.values() for op, parity, rows in sets for row in rows))
        for op in ("rcp", "rsq", "sqrt"):
            for mode in ("keep", "flush"):
                failed += subprocess.run([str(binary), "check", str(table), op, mode, str(args.data / f"{op}_{mode}.bin"), count]).returncode != 0
        return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
