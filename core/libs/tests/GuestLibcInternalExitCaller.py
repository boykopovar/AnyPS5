import os
import re
import signal
import subprocess
import sys


def disable_core():
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


cases = [
    ("abort", -signal.SIGABRT if os.name == "posix" else 3, r"\[libc\] abort\(\) called from (\w+)"),
    ("_Exit", 42, r"\[libc\] _Exit\(42\) called from (\w+)"),
    ("exit", 43, r"\[libc\] exit\(43\) called from (\w+)"),
]
options = {"preexec_fn": disable_core} if os.name == "posix" else {}

for mode, expected_exit, pattern in cases:
    result = subprocess.run([sys.argv[1], mode], capture_output=True, text=True, timeout=10,
                            env={**os.environ, "APS5_TRACE_EXIT": "1"}, **options)
    if result.returncode != expected_exit:
        raise AssertionError(f"{mode}: unexpected exit {result.returncode}\n{result.stderr}")
    probe = re.search(r"probe: (\w+)", result.stderr)
    caller = re.search(pattern, result.stderr)
    if probe is None or caller is None:
        raise AssertionError(f"{mode}: no caller reported\n{result.stderr}")
    offset = int(caller[1], 16) - int(probe[1], 16)
    if not 0 < offset <= 256:
        raise AssertionError(f"{mode}: the reported caller is not in the calling function\n{result.stderr}")

print("abort, _Exit and exit of libSceLibcInternal report their caller")
