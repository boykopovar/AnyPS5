import argparse
import errno
import io
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SYMBOL = "__emutls_get_address"
LIBGCC = re.compile(r"^libgcc_s_.*\.dll$", re.IGNORECASE)
IMPORT_TABLE_START = re.compile(r"^\s*(?:The Import Tables\b|There is an import table\b)", re.IGNORECASE)
EXPORT_TABLE_START = re.compile(
    r"^\s*(?:The Export Tables\b|There is an export table\b|Export Address Table\b|\[Ordinal/Name Pointer\] Table\b)",
    re.IGNORECASE,
)
DLL_NAME = re.compile(r"^\s*DLL Name:\s*(\S+)\s*$", re.IGNORECASE)
SYMBOL_NAME = re.compile(rf"\b{SYMBOL}\b")
OBJDUMP_ERROR = re.compile(r"\b(?:fatal\s+)?error\s*:", re.IGNORECASE)

ALLOWED = {
    "libSceAgcDriver.prx",
    "libSceAudioOut.prx",
    "libSceAvPlayer.native.prx",
    "libSceAvPlayer.prx",
    "libSceFiber.prx",
    "libSceFios2.prx",
    "libSceFont-module.prx",
    "libSceFont.native.prx",
    "libSceFont.prx",
    "libSceIcu.prx",
    "libSceJobManager.prx",
    "libSceJpegDec.prx",
    "libSceJpegEnc.prx",
    "libSceJpegParser.prx",
    "libSceJsc.prx",
    "libSceJson2.prx",
    "libSceLibcInternal.prx",
    "libSceLibreSsl.prx",
    "libSceLibreSsl3.prx",
    "libSceNKWebKit.prx",
    "libSceNKWebKitRequirements.prx",
    "libSceNet.prx",
    "libSceNgs2.native.prx",
    "libSceNgs2.prx",
    "libSceNpCommon.prx",
    "libSceNpUniversalDataSystem.prx",
    "libScePngDec.prx",
    "libScePngEnc.prx",
    "libScePngParser.prx",
    "libScePosixForWebKit.prx",
    "libSceRudp.prx",
    "libSceS3da.prx",
    "libSceSsl.prx",
    "libSceUlt.prx",
    "libSceUsbd.prx",
    "libSceUserService.prx",
    "libSceVcodec.prx",
    "libSceVideoOut.prx",
    "libSceZlib.prx",
    "libc.prx",
    "libcairo.prx",
    "libcurl.prx",
    "libharfbuzz.prx",
    "libkernel.prx",
    "libkernel_sys.prx",
    "libwebrtc.prx",
}


def imported_from(text):
    in_imports = False
    dll = None
    for line in text.splitlines():
        if IMPORT_TABLE_START.match(line):
            in_imports = True
            dll = None
            continue
        if EXPORT_TABLE_START.match(line):
            in_imports = False
            dll = None
            continue
        if not line.strip():
            dll = None
            continue
        if not line[0].isspace():
            in_imports = False
            dll = None
            continue
        if not in_imports:
            continue
        match = DLL_NAME.match(line)
        if match:
            dll = match.group(1)
        elif dll and LIBGCC.match(dll) and SYMBOL_NAME.search(line):
            return dll
    return None


def module_imports(path, objdump):
    environment = os.environ.copy()
    environment["LC_ALL"] = "C"
    result = subprocess.run([objdump, "-p", str(path)], capture_output=True, env=environment)
    stdout = result.stdout.decode("utf-8", errors="replace")
    stderr = result.stderr.decode("utf-8", errors="replace").strip()
    if result.returncode:
        raise RuntimeError(f"{path}: objdump -p failed: {stderr}")
    if OBJDUMP_ERROR.search(stderr):
        raise RuntimeError(f"{path}: objdump -p reported an error: {stderr}")
    return imported_from(stdout)


def pe_modules(directory):
    if not directory.is_dir():
        raise RuntimeError(f"{directory}: not a directory")
    modules = sorted(directory.glob("*.prx"))
    if not modules:
        raise RuntimeError(f"{directory}: no .prx modules; build the libs target first")
    found = []
    for module in modules:
        with module.open("rb") as handle:
            if handle.read(2) == b"MZ":
                found.append(module)
    if not found:
        raise RuntimeError(f"{directory}: no PE modules; this check needs a Windows build")
    return found


def find_objdump(value):
    candidate = Path(value)
    if candidate.is_file():
        return str(candidate.resolve())
    found = shutil.which(value)
    if found is None:
        raise RuntimeError(f"objdump not found: {value}")
    return found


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
    parser = argparse.ArgumentParser(description="fail when a module imports the GCC emulated TLS helper")
    parser.add_argument("directory", nargs="?", type=Path, default=Path("build/core/libs/libs"))
    parser.add_argument("--objdump", default=os.environ.get("OBJDUMP", "objdump"))
    parser.add_argument("--print-allowed", action="store_true", help="print the allow-list of the modules found")
    args = parser.parse_args(argv)
    try:
        objdump = find_objdump(args.objdump)
        modules = pe_modules(args.directory)
        importers = {module.name: dll for module in modules if (dll := module_imports(module, objdump))}
    except (OSError, RuntimeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    if args.print_allowed:
        if not importers:
            write_stdout("ALLOWED = set()\n")
        else:
            write_stdout("ALLOWED = {\n" + "".join(f'    "{name}",\n' for name in sorted(importers)) + "}\n")
        return 0
    new = sorted(set(importers) - ALLOWED)
    stale = sorted(ALLOWED & {module.name for module in modules} - set(importers))
    for name in new:
        print(f"{name} imports {SYMBOL} from {importers[name]}", file=sys.stderr)
    if stale:
        write_stdout(f"note: allow-listed modules that no longer import {SYMBOL}: {', '.join(stale)}\n")
    if new:
        print(f"error: {len(new)} module(s) import {SYMBOL} and are not allow-listed", file=sys.stderr)
        return 1
    write_stdout(f"{len(importers)} module(s) import {SYMBOL}; all are allow-listed\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
