import os
import platform
import signal
import subprocess
import sys


def disable_core():
    import resource
    _, hard = resource.getrlimit(resource.RLIMIT_CORE)
    limit = 1 if hard == resource.RLIM_INFINITY or hard >= 1 else 0
    resource.setrlimit(resource.RLIMIT_CORE, (limit, limit))


cases = [
    ("null", "terminate called without an active exception\n"),
    ("native-default", "terminate called after throwing an instance of 'int'\n"),
    ("native-handler", "native-handler-invoked\n"),
    ("foreign", "terminate called without an active exception\n"),
    ("foreign-handler", "foreign-handler-invoked\n"),
    ("chained-handler", "chained-handler-invoked\n"),
]
stack_report = sys.platform == "linux" and platform.machine() == "x86_64"
if stack_report:
    cases.append(("host", "terminate called without an active exception\n"))

for mode, expected in cases:
    kwargs = {"preexec_fn": disable_core} if os.name == "posix" else {}
    result = subprocess.run([sys.argv[1], mode], capture_output=True, text=True, timeout=10, **kwargs)
    expected_exit = -signal.SIGABRT if os.name == "posix" else 3
    if result.returncode != expected_exit:
        raise AssertionError(f"{mode}: expected abort ({expected_exit}), got {result.returncode}\n{result.stderr}")
    if expected not in result.stderr:
        raise AssertionError(f"{mode}: missing expected stderr {expected!r}\n{result.stderr}")
    if stack_report:
        if result.stderr.count("terminate in thread terminate-test (tid ") != 1:
            raise AssertionError(f"{mode}: the terminate report was not printed exactly once\n{result.stderr}")
        if result.stderr.index("terminate in thread ") > result.stderr.index(expected):
            raise AssertionError(f"{mode}: the terminate report came after the handler\n{result.stderr}")
        if "libc_cxa_call_terminate_tests+0x" not in result.stderr:
            raise AssertionError(f"{mode}: no stack address from the caller\n{result.stderr}")

print(f"{len(cases)} __cxa_call_terminate cases verified; all children aborted")
