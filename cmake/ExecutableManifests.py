import sys
from pathlib import Path


def main():
    manifest = Path(sys.argv[1])
    executables = manifest.read_text(encoding="utf-8-sig").splitlines()
    if not any(executables):
        sys.exit(f"no executables listed in {manifest}")
    failures = []
    for name in executables:
        if not name:
            continue
        executable = Path(name)
        try:
            data = executable.read_bytes()
        except FileNotFoundError:
            continue
        if b'requestedExecutionLevel level="asInvoker"' not in data:
            failures.append(f"{executable.name}: no asInvoker manifest, so a name containing install, setup or update needs elevation to run")
    if failures:
        sys.exit("\n".join(failures))


if __name__ == "__main__":
    main()
