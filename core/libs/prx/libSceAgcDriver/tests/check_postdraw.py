import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def run_fixture(executable, directory, env):
    result = subprocess.run([executable], cwd=directory, env=env, timeout=120)
    if result.returncode == 77:
        sys.exit(77)
    result.check_returncode()


def check_color(executable, directory, arm, env):
    arm.touch()
    first = directory / "capture.arm.draw-1.txt"
    first.write_text("existing report")
    env["APS5_POST_DRAW_COUNT"] = "3"
    env["APS5_POST_DRAW_RGB_ORDINAL"] = "2"
    run_fixture(executable, directory, env)
    assert first.read_text() == "existing report"
    second = directory / "capture.arm.draw-2.txt"
    assert set(directory.glob("capture.arm.draw-*.txt")) == {first, second, directory / "capture.arm.draw-3.txt"}
    lines = second.read_text().splitlines()
    header = next(i for i, line in enumerate(lines) if line.startswith("storageFormat=37 grid=16x16 "))
    grid = [[bytes.fromhex(token) for token in line.split()] for line in lines[header + 1:]]
    assert len(grid) == 16 and all(len(row) == 16 for row in grid)
    assert all(len(texel) == 16 and texel[4:] == bytes(12) for row in grid for texel in row)
    assert grid[0][0][:4] == bytes((16, 24, 40, 255))
    assert grid[2][0][:4] == bytes((200, 104, 60, 255))
    ppm = second.with_suffix(".ppm")
    assert set(directory.glob("*.ppm")) == {ppm}
    header, extent, limit, rgb = ppm.read_bytes().split(b"\n", 3)
    assert (header, extent, limit) == (b"P6", b"192 128", b"255")
    assert len(rgb) == 192 * 128 * 3
    for y, row in enumerate(grid):
        for x, texel in enumerate(row):
            px, py = (2 * x + 1) * 192 // 32, (2 * y + 1) * 128 // 32
            offset = 3 * (py * 192 + px)
            assert rgb[offset:offset + 3] == texel[:3], (px, py)


def command_fields(lines, prefix, names):
    line = next(line for line in lines if line.startswith(prefix + " "))
    fields = dict(token.split("=", 1) for token in line.split()[1:])
    return tuple(int(fields[name]) for name in names.split())


def check_mesh(executable, directory, arm, env, gpu):
    arm.touch()
    env["APS5_POST_DRAW_COUNT"] = "6"
    env["APS5_POST_DRAW_MESH_INDIRECT_ONLY"] = "1"
    if gpu:
        env.pop("APS5_NO_GPU_INDIRECT_DRAW", None)
        env["APS5_NO_SETTLED_INDIRECT_READ"] = "1"
    else:
        env["APS5_NO_GPU_INDIRECT_DRAW"] = "1"
    run_fixture(executable, directory, env)
    reports = list(directory.glob("capture.arm.draw-*.txt"))
    assert len(reports) == 6
    cpu_source, gpu_source = "resolverCpuInput[0]", "resolverGpuInput[0]"
    observed = {cpu_source: set(), gpu_source: set()}
    for path in reports:
        lines = path.read_text().splitlines()
        assert "indirect=1" in lines[0].split(), lines[0]
        source = next(tag for tag in observed if any(line.startswith(tag + " ") for line in lines))
        record = command_fields(lines, source, "count instances firstVertexOrIndex")
        grid = command_fields(lines, "vkCmdDrawMeshTasksIndirectEXT", "bufferOffset drawCount groupCountX groupCountY groupCountZ resolvedIndexCount firstIndex")
        assert "sourceEqualsPostSyncMirror=1" in lines
        assert command_fields(lines, "raster", "discard cull depthTest") == (0, 0, 0)
        assert any("scissor=0,0,192,128" in line for line in lines)
        observed[source].add((record, grid))
    expected = {
        ((30, 1, 15), (0, 1, 1, 1, 1, 30, 15)),
        ((1000, 1, 114), (0, 1, 1, 1, 1, 6, 114)),
        ((3, 1, 120), (0, 1, 0, 0, 0, 0, 120)),
    }
    if gpu and not observed[gpu_source] and expected <= observed[cpu_source]:
        print("skipped, the fixture used the CPU indirect resolver for every input")
        sys.exit(77)
    if gpu:
        expected.add(((120, 0, 0), (0, 1, 0, 0, 0, 120, 0)))
        expected.add(((0, 1, 0), (0, 1, 0, 0, 0, 0, 0)))
    assert expected <= observed[gpu_source if gpu else cpu_source], observed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("case", choices=("color", "mesh_cpu", "mesh_gpu"))
    args = parser.parse_args()
    with TemporaryDirectory() as temp:
        directory = Path(temp)
        arm = directory / "capture.arm"
        env = {key: value for key, value in os.environ.items() if not key.startswith("APS5_POST_DRAW_")}
        env["APS5_POST_DRAW_ARM"] = str(arm)
        if args.case == "color":
            check_color(args.executable.resolve(), directory, arm, env)
        else:
            check_mesh(args.executable.resolve(), directory, arm, env, args.case == "mesh_gpu")


if __name__ == "__main__":
    main()
