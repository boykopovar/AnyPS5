import argparse
import errno
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path, PurePosixPath


LIMITS = {"GLIBC": (2, 38), "GLIBCXX": (3, 4, 31), "CXXABI": (1, 3, 14)}
NAMED_VERSIONS = {"GLIBC_ABI_DT_RELR", "CXXABI_TM_1", "CXXABI_FLOAT128"}
RUNTIME = re.compile(r"\.(?:prx|so(?:\..+)?)$")
PROVIDER = re.compile(r"\bFile:\s+(.+?)\s+Cnt:")
REQUIREMENT = re.compile(r"\bName:\s+(\S+)")
NUMERIC = re.compile(r"[0-9]+(?:\.[0-9]+)+")


def version_needs(output):
    needs = False
    provider = None
    for line in output.splitlines():
        if line.startswith("Version ") and " section " in line:
            needs = line.startswith("Version needs section ")
            provider = None
        if not needs:
            continue
        library = PROVIDER.search(line)
        if library:
            provider = library.group(1)
        name = REQUIREMENT.search(line)
        if name:
            if provider is None:
                raise ValueError("readelf reported a version requirement without a provider")
            yield provider, name.group(1)


def incompatible_versions(output):
    for provider, version in version_needs(output):
        finding = incompatible_requirement(provider, version)
        if finding:
            yield finding


def incompatible_requirement(provider, version):
    family, separator, required = version.partition("_")
    limit = LIMITS.get(family)
    if not separator or limit is None or version in NAMED_VERSIONS:
        return None
    if not NUMERIC.fullmatch(required) or tuple(map(int, required.split("."))) > limit:
        maximum = family + "_" + ".".join(map(str, limit))
        return f"requires {version} from {provider} (release baseline: {maximum})"
    return None


def read_version_info(path):
    result = subprocess.run(
        ["readelf", "--version-info", "--wide", str(path)],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        env={**os.environ, "LC_ALL": "C"},
    )
    if result.returncode:
        raise ValueError(result.stderr.strip() or f"readelf exited {result.returncode}")
    return result.stdout


def check_archive(path, scratch):
    count = 0
    issues = []
    maxima = {}
    try:
        with tarfile.open(path, "r|gz") as archive:
            for member in archive:
                parts = PurePosixPath(member.name).parts
                if len(parts) != 2 or parts[0] != "libs" or not RUNTIME.search(parts[1]):
                    continue
                if not member.isfile():
                    raise ValueError(f"{path}:{member.name}: expected a regular runtime file")
                with archive.extractfile(member) as source, scratch.open("wb") as output:
                    shutil.copyfileobj(source, output)
                try:
                    requirements = list(version_needs(read_version_info(scratch)))
                except ValueError as error:
                    raise ValueError(f"{path}:{member.name}: {error}") from error
                for provider, version in requirements:
                    finding = incompatible_requirement(provider, version)
                    if finding:
                        issues.append(f"{path}:{member.name}: {finding}")
                    family, separator, required = version.partition("_")
                    if not separator or family not in LIMITS or version in NAMED_VERSIONS or not NUMERIC.fullmatch(required):
                        continue
                    numeric = tuple(map(int, required.split(".")))
                    current = maxima.get(family)
                    contributor = (provider, member.name)
                    if current is None or numeric > current[0]:
                        maxima[family] = (numeric, version, [contributor])
                    elif numeric == current[0] and contributor not in current[2]:
                        current[2].append(contributor)
                count += 1
    except tarfile.TarError as error:
        raise ValueError(f"{path}: {error}") from error
    if not count:
        raise ValueError(f"{path}: no runtime libraries under libs/")
    return count, issues, maxima


def write_maxima(path, maxima):
    for family in LIMITS:
        if family not in maxima:
            continue
        _, version, contributors = maxima[family]
        for provider, member in contributors:
            write_stdout(f"{path}: highest {family} requirement {version} from {provider} in {member}\n")


def write_stdout(text):
    if sys.stdout is None:
        return
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        redirected = False
        try:
            devnull = os.open(os.devnull, os.O_WRONLY)
        except OSError:
            devnull = None
        if devnull is not None:
            try:
                os.dup2(devnull, sys.stdout.fileno())
                redirected = True
            except (AttributeError, OSError, ValueError):
                pass
            finally:
                os.close(devnull)
        if not redirected:
            sys.stdout = io.StringIO()


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Check Linux release archives against the supported glibc and libstdc++ ABI")
    parser.add_argument("archives", nargs="+", type=Path, help="patched and unpatched Linux .tar.gz release archives")
    parser.add_argument("--report-maxima", action="store_true",
                        help="report the highest numeric GLIBC, GLIBCXX, and CXXABI requirement in each archive")
    args = parser.parse_args(argv)
    failed = False
    try:
        with tempfile.TemporaryDirectory() as directory:
            scratch = Path(directory) / "runtime.elf"
            for archive in args.archives:
                count, issues, maxima = check_archive(archive, scratch)
                for issue in issues:
                    print(issue, file=sys.stderr)
                write_stdout(f"{archive}: checked {count} runtime libraries\n")
                if args.report_maxima:
                    write_maxima(archive, maxima)
                failed = failed or bool(issues)
    except (OSError, ValueError, tarfile.TarError) as error:
        parser.error(str(error))
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
