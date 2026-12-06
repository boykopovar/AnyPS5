import json
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools"))

import relinker_benchmark


def main():
    relinker = Path(sys.argv[1]).resolve()
    image = relinker_benchmark.generate(0.5)
    assert image == relinker_benchmark.generate(0.5), "the generator is not deterministic"
    assert image != relinker_benchmark.generate(0.5, seed=1), "the seed does not change the generated code"
    code = image[relinker_benchmark.CODE_FILE_OFFSET:]
    for form in (relinker_benchmark.GS_LOAD, *relinker_benchmark.TLS_LOADS, *relinker_benchmark.CACHE_FLUSHES, *relinker_benchmark.RED_ZONE):
        assert form in code, form.hex()
    with tempfile.TemporaryDirectory(prefix="anyps5-large-input-") as directory:
        work = Path(directory)
        source = work / "large.elf"
        source.write_bytes(image)
        output = work / "large.exe"
        result = subprocess.run([str(relinker), "--skip-sce-module", "--windows", "--to-intel", "--frame-red-zone", "--registry", str(source), str(output)],
                                capture_output=True, text=True, timeout=60)
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert output.read_bytes()[:2] == b"MZ"
        for expected in ("Red-zone framing: ", "Intel substitution: CLFLUSH", "Intel substitution: EXTRQ", "Intel conversion: "):
            assert expected in result.stdout, (expected, result.stdout)
        registry = json.loads((work / "large.registry.json").read_text())
        resolved = [entry for entry in registry if entry["callSites"]]
        layout = relinker_benchmark.Image(707, 512 * 1024)
        assert len(registry) == layout.import_count + layout.data_import_count, len(registry)
        assert resolved, registry[:4]
        for path in work.iterdir():
            path.unlink()
        results, identical = relinker_benchmark.benchmark([relinker, relinker], image, 2, list(relinker_benchmark.DEFAULT_ARGS), work)
        assert identical, {index: [value.outputs for value in values] for index, values in results.items()}
        measurement = results[0][0]
        assert measurement.wall > 0 and measurement.cpu >= 0 and measurement.peak_working_set > 0, vars(measurement)
        assert {"output.exe", "output.registry.json"} <= set(measurement.outputs), measurement.outputs
        assert sorted(path.name for path in work.iterdir()) == [], list(work.iterdir())
    try:
        relinker_benchmark.generate(0.0005)
    except ValueError:
        pass
    else:
        raise AssertionError("tiny code size unexpectedly succeeded")
    relinker_benchmark.report(
        ["arm0", "arm1"],
        {
            0: [relinker_benchmark.Measurement(1.0, 0.0, 1024, 0, {"out": "0"})],
            1: [relinker_benchmark.Measurement(1.0, 0.1, 1024, 0, {"out": "0"})],
        },
        True,
    )
    for bad_runs in ("0", "-1"):
        try:
            relinker_benchmark.main(["--runs", bad_runs, "--relinker", str(relinker)])
        except SystemExit as error:
            assert error.code != 0, error.code
        else:
            raise AssertionError("non-positive --runs unexpectedly succeeded")
    print("Large synthetic input tests passed")


if __name__ == "__main__":
    main()
