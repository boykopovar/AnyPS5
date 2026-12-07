"""Check that --to-rosetta lowers what Rosetta lacks, and that --to-intel and a plain relink leave it alone."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from test_linux_load_alignment import fixture

RDSEED = bytes.fromhex("0fc7f8")
RDRAND = bytes.fromhex("0fc7f0")
CLWB = bytes.fromhex("660fae37")
NOP4 = bytes.fromhex("0f1f4000")
XSAVEOPT = bytes.fromhex("480fae37")
XSAVE = bytes.fromhex("480fae27")
SITES = RDSEED + CLWB + XSAVEOPT + b"\xc3"
LOWERED = RDRAND + NOP4 + XSAVE + b"\xc3"
INTEL = RDSEED + NOP4 + XSAVEOPT + b"\xc3"


def executable(code=SITES):
    image = fixture()
    struct.pack_into("<Q", image, 24, 0x10)
    image[0x4010:0x4010 + len(code)] = code
    return image


def relink(relinker, directory, name, *options, code=SITES):
    source = Path(directory) / f"{name}.elf"
    output = Path(directory) / f"{name}.out"
    source.write_bytes(bytes(executable(code)))
    result = subprocess.run([str(relinker), "--skip-sce-module", *options, str(source), str(output)], capture_output=True, text=True, timeout=30)
    return result, output


def main():
    relinker = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-rosetta-") as directory:
        for options, expected in (((), INTEL), (("--to-intel",), INTEL)):
            result, output = relink(relinker, directory, "keep" + "".join(options), *options)
            assert result.returncode == 0, (options, result.stdout, result.stderr)
            data = output.read_bytes()
            assert expected in data and LOWERED not in data and SITES not in data, f"{options or 'a plain relink'} did not replace CLWB with a NOP and leave RDSEED and XSAVEOPT"
        for options in (("--to-rosetta",), ("--to-rosetta", "--to-intel")):
            result, output = relink(relinker, directory, "lower" + "".join(options), *options)
            assert result.returncode == 0, (options, result.stdout, result.stderr)
            data = output.read_bytes()
            assert LOWERED in data and SITES not in data, f"{options} did not lower RDSEED, CLWB and XSAVEOPT"
        for options, expected in ((("--macos",), INTEL), (("--macos", "--to-intel"), INTEL), (("--macos", "--to-rosetta"), LOWERED)):
            result, output = relink(relinker, directory, "macos" + "".join(options), *options)
            assert result.returncode == 0, (options, result.stdout, result.stderr)
            data = output.read_bytes()
            assert data[:4] == bytes.fromhex("cffaedfe"), f"{options} did not write a Mach-O"
            assert expected in data and (expected == SITES or SITES not in data) and (expected == LOWERED or LOWERED not in data), f"{options} did not produce the expected RDSEED, CLWB and XSAVEOPT bytes"
        result, _ = relink(relinker, directory, "windows", "--to-rosetta", "--windows")
        assert result.returncode != 0 and "--to-rosetta conflicts with --windows" in result.stdout + result.stderr, "--to-rosetta together with --windows was accepted"
        cpuid = bytes.fromhex("0fa2909090c3")
        result, output = relink(relinker, directory, "cpuid-default", "--to-rosetta", code=cpuid)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert bytes.fromhex("0fa2909090") in output.read_bytes(), "--to-rosetta changed CPUID without --rosetta-report-host-features"
        result, output = relink(relinker, directory, "cpuid-features", "--to-rosetta", "--rosetta-report-host-features", code=cpuid)
        assert result.returncode == 0, (result.stdout, result.stderr)
        features = output.read_bytes()
        assert bytes.fromhex("0fa2909090") not in features, "--rosetta-report-host-features left the CPUID site unchanged"
        assert bytes.fromhex("81c90010407c") in features, "the CPUID stub does not set the leaf 1 features"
        assert "CPUID host features" in result.stdout, result.stdout
        result, _ = relink(relinker, directory, "cpuid-requires-rosetta", "--rosetta-report-host-features")
        assert result.returncode != 0 and "--rosetta-report-host-features requires --to-rosetta" in result.stdout + result.stderr, "--rosetta-report-host-features without --to-rosetta was accepted"
        island = bytes.fromhex("e804000000c5fc1107") + bytes.fromhex("0fa2") + b"\x90" * 8 + b"\xc3"
        for options in (("--to-rosetta",), ("--to-rosetta", "--rosetta-report-host-features")):
            result, output = relink(relinker, directory, "cpuid-island" + "".join(options), *options, code=island)
            assert result.returncode == 0, (options, result.stdout, result.stderr)
            assert bytes.fromhex("c5fc1107") not in output.read_bytes(), f"{options} did not lower the wide store"
        andn = bytes.fromhex("c4e2f0f2c6c3")
        for target in ((), ("--macos",)):
            for conversion in ((), ("--to-intel",), ("--to-rosetta",)):
                options = target + conversion
                result, output = relink(relinker, directory, "andn" + "".join(options), *options, code=andn)
                assert result.returncode == 0, (options, result.stdout, result.stderr)
                lowered = conversion == ("--to-rosetta",)
                assert (andn not in output.read_bytes()) == lowered, f"{options} {'did not lower' if lowered else 'changed'} ANDN"
                if lowered:
                    assert "ANDN" in result.stdout, result.stdout
        for name, bls in (("BLSR", "c4e2f8f3ce"), ("BLSMSK", "c4e2f8f3d6"), ("BLSI", "c4e2f8f3de"), ("BZHI", "c4e2e8f5c6"), ("BEXTR", "c4e2e8f7c6")):
            code = bytes.fromhex(bls + "c3")
            for target in ((), ("--macos",)):
                for conversion in ((), ("--to-intel",), ("--to-rosetta",)):
                    options = target + conversion
                    result, output = relink(relinker, directory, name.lower() + "".join(options), *options, code=code)
                    assert result.returncode == 0, (options, result.stdout, result.stderr)
                    lowered = conversion == ("--to-rosetta",)
                    assert (code[:5] not in output.read_bytes()) == lowered, f"{options} {'did not lower' if lowered else 'changed'} {name}"
                    if lowered:
                        assert name in result.stdout, result.stdout
        masked = bytes.fromhex("c4e2752e07c3")
        for target in ((), ("--macos",)):
            for conversion in ((), ("--to-intel",), ("--to-rosetta",)):
                options = target + conversion
                result, output = relink(relinker, directory, "masked" + "".join(options), *options, code=masked)
                assert result.returncode == 0, (options, result.stdout, result.stderr)
                lowered = conversion == ("--to-rosetta",)
                assert (masked not in output.read_bytes()) == lowered, f"{options} {'did not lower' if lowered else 'changed'} VMASKMOVPS"
                if lowered:
                    assert "VMASKMOVPS" in result.stdout, result.stdout
    print("--to-rosetta integration tests passed")


if __name__ == "__main__":
    main()
