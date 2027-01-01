import os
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
]

for mode, expected in cases:
    kwargs = {"preexec_fn": disable_core} if os.name == "posix" else {}
    result = subprocess.run([sys.argv[1], mode], capture_output=True, text=True, timeout=10, **kwargs)
    expected_exit = -signal.SIGABRT if os.name == "posix" else 3
    if result.returncode != expected_exit:
        raise AssertionError(f"{mode}: expected abort ({expected_exit}), got {result.returncode}\n{result.stderr}")
    if expected not in result.stderr:
        raise AssertionError(f"{mode}: missing expected stderr {expected!r}\n{result.stderr}")

print(f"{len(cases)} __cxa_call_terminate cases verified; all children aborted")
