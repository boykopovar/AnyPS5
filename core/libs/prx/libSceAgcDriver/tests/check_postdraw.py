import argparse
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def run_fixture(executable, directory, env, *args):
    result = subprocess.run([executable, *args], cwd=directory, env=env, timeout=120)
    if result.returncode == 77:
        sys.exit(77)
    result.check_returncode()


def check_color(executable, directory, arm, env):
    arm.touch()
    first = directory / "capture.arm.draw-1.txt"
    first.write_text("existing report")
    env["APS5_POST_DRAW_COUNT"] = "2"
    run_fixture(executable, directory, env)
    assert first.read_text() == "existing report"
    second = directory / "capture.arm.draw-2.txt"
    assert set(directory.glob("capture.arm.draw-*.txt")) == {first, second}
    lines = second.read_text().splitlines()
    header = next(i for i, line in enumerate(lines) if line.startswith("storageFormat=37 grid=16x16 "))
    grid = [[bytes.fromhex(token) for token in line.split()] for line in lines[header + 1:]]
    assert len(grid) == 16 and all(len(row) == 16 for row in grid)
    assert all(len(texel) == 16 and texel[4:] == bytes(12) for row in grid for texel in row)
    assert grid[0][0][:4] == bytes((16, 24, 40, 255))
    assert grid[2][0][:4] == bytes((200, 104, 60, 255))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as temp:
        directory = Path(temp)
        arm = directory / "capture.arm"
        env = dict(os.environ, APS5_POST_DRAW_ARM=str(arm))
        check_color(args.executable.resolve(), directory, arm, env)


if __name__ == "__main__":
    main()

