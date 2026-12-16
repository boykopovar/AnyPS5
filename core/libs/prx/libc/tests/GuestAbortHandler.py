import os
import signal
import subprocess
import sys


def disable_core():
    import resource
    _, hard = resource.getrlimit(resource.RLIMIT_CORE)
    limit = 1 if hard == resource.RLIM_INFINITY or hard >= 1 else 0
    resource.setrlimit(resource.RLIMIT_CORE, (limit, limit))


abort_cases = [
    ("message", "constraint failed\n"),
    ("empty", "\n"),
    ("constraint", "bsearch_s: bad argument\n"),
]

for mode, expected in abort_cases:
    kwargs = {"preexec_fn": disable_core} if os.name == "posix" else {}
    result = subprocess.run([sys.argv[1], mode], capture_output=True, text=True, timeout=10, **kwargs)
    expected_exit = -signal.SIGABRT if os.name == "posix" else 3
    if result.returncode != expected_exit:
        raise AssertionError(f"{mode}: abort_handler_s did not abort: {result.returncode}\n{result.stderr}")
    if expected not in result.stderr:
        raise AssertionError(f"{mode}: missing message: {expected!r}\n{result.stderr}")
    if "[libc] abort() called from " not in result.stderr:
        raise AssertionError(f"{mode}: missing libc abort trace\n{result.stderr}")

null_result = subprocess.run([sys.argv[1], "null"], capture_output=True, text=True, timeout=10)
if null_result.returncode != 0:
    raise AssertionError(f"null: unexpected exit {null_result.returncode}\n{null_result.stderr}")

print(f"{len(abort_cases)} abort_handler_s abort cases and null fault case passed")
