import os
import subprocess
import sys


def run(mode):
    env = os.environ.copy()
    if mode is None:
        env.pop("APS5_TRACE_SYNC", None)
    else:
        env["APS5_TRACE_SYNC"] = mode
    result = subprocess.run([sys.argv[1]], env=env, capture_output=True, text=True, timeout=20)
    if result.returncode:
        raise SystemExit(f"Event flag test exited {result.returncode} with APS5_TRACE_SYNC={mode}:\n{result.stderr}")
    return [line for line in result.stderr.splitlines() if line.startswith("[evf] wait end ")]


def main():
    for mode in (None, "ring"):
        if run(mode):
            raise SystemExit(f"Unexpected event flag wait trace with APS5_TRACE_SYNC={mode}")
    lines = run("1")
    for expected in (
        "want=0x1 mode=0x12 result=0x0 observed=0x3 have=0x0 queued=1",
        "want=0x4 mode=0x12 result=0x0 observed=0x6 have=0x0 queued=0",
        "want=0x8 mode=0x2 result=0x8002003c observed=0x4 have=0x4 queued=1",
    ):
        if not any(f"'clear_all_queue' {expected}" in line for line in lines):
            raise SystemExit(f"Missing event flag wait result: {expected}\n{lines}")


if __name__ == "__main__":
    main()
