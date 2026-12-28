import argparse
import hashlib
import os
import re
import stat
import tempfile
from pathlib import Path


ICU_68_2_SHA256 = "66fccd1aab39b466083373d36cfd2583b067f5b6c83c1caec6bd7faa49e65391"


def same_input_output(header, output):
    return (os.path.normcase(os.path.realpath(header)) == os.path.normcase(os.path.realpath(output))
            or (header.exists() and output.exists() and header.samefile(output)))


def output_mode(output):
    try:
        return stat.S_IMODE(output.stat().st_mode)
    except FileNotFoundError:
        mask = os.umask(0)
        os.umask(mask)
        return 0o666 & ~mask


def main():
    parser = argparse.ArgumentParser(description="Generate HarfBuzz script names from ICU 68.2 uscript.h")
    parser.add_argument("header", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        same = same_input_output(args.header, args.output)
    except OSError as error:
        if error.filename is not None:
            parser.error(str(error))
        parser.error(f"{args.header}, {args.output}: {error}")
    if same:
        parser.error("output must be separate from the ICU header")
    try:
        source = args.header.read_bytes().replace(b"\r\n", b"\n")
    except OSError as error:
        parser.error(str(error))
    if hashlib.sha256(source).hexdigest() != ICU_68_2_SHA256:
        parser.error(f"expected icu4c/source/common/unicode/uscript.h from ICU release-68-2: {args.header}")
    entries = sorted(
        (int(code), name)
        for code, name in re.findall(rb"USCRIPT_\w+\s*=\s*(\d+),\s*/\*\s*([A-Za-z]{4})\s*\*/", source)
    )
    if [code for code, _ in entries] != list(range(193)):
        parser.error(f"expected one ISO 15924 name for every ICU 68.2 script code: {args.header}")
    names = ['"' + name.decode('ascii') + '"' for _, name in entries]
    lines = ["#pragma once", "", "#include <array>", "#include <string_view>", "", "namespace HarfBuzz {", "",
             f"constexpr std::array<std::string_view, {len(names)}> IcuScriptNames{{"]
    for start in range(0, len(names), 10):
        lines.append("    " + ", ".join(names[start:start + 10]) + ",")
    lines += ["};", "", "}", ""]
    rendered = "\n".join(lines).encode("ascii")
    try:
        if args.output.read_bytes() == rendered:
            return
    except OSError:
        pass
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="wb", dir=args.output.parent,
                                         prefix=f".{args.output.name}.", suffix=".tmp",
                                         delete=False) as staged:
            temporary = Path(staged.name)
            staged.write(rendered)
        os.chmod(temporary, output_mode(args.output))
        os.replace(temporary, args.output)
        temporary = None
    except OSError as error:
        parser.error(str(error))
    finally:
        if temporary is not None:
            try:
                temporary.unlink()
            except FileNotFoundError:
                pass
            except OSError as error:
                parser.error(str(error))


if __name__ == "__main__":
    main()
