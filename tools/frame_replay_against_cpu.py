"""Replays a frame capture on the graphics card and on a CPU driver at the same time and names the GPU passes that differ.

Both replays run one pass at a time. After each pass the card's memory is compared with the CPU driver's and then set to it,
so a wrong pass does not make the later ones look wrong. The text it prints holds no data of the title: pass numbers, hashes
of shader code, and counts.
"""

import argparse
import collections
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

BANDS = ("same", "rounding", "minor", "major")
LINUX_DRIVERS = ("/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d")
DRIVER_VARIABLES = ("VK_DRIVER_FILES", "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES")


def find_cpu_driver(directories=LINUX_DRIVERS):
    for directory in directories:
        for path in sorted(Path(directory).glob("lvp_icd*.json")):
            return path
    raise ValueError("no CPU driver found: name the lvp_icd JSON file of Mesa's lavapipe with --cpu-driver")


def read_passes(path):
    entries = [json.loads(line) for line in Path(path).read_text(encoding="utf-8").splitlines() if line.strip()]
    compared = [entry for entry in entries if "compared" in entry]
    for entry in compared:
        if any(type(entry["compared"].get(band)) is not int for band in BANDS):
            raise ValueError(f"{path}: pass {entry.get('pass')} has no complete comparison")
    return compared


def share(entry, *bands):
    words = sum(entry["compared"][band] for band in BANDS)
    return sum(entry["compared"][band] for band in bands) / words if words else 0.0


def differs(entry, least):
    return 0 < share(entry, "major") >= least


def programs(entry):
    return {(program["stage"], program.get("hash", f"address {program['address']:#x}")) for program in entry.get("programs", [])}


def suspects(passes, least):
    used = collections.Counter()
    wrong = collections.Counter()
    worst = collections.defaultdict(float)
    for entry in passes:
        for program in programs(entry):
            used[program] += 1
            if differs(entry, least):
                wrong[program] += 1
                worst[program] = max(worst[program], share(entry, "major"))
    listed = [(program, wrong[program], used[program], worst[program]) for program in wrong]
    return sorted(listed, key=lambda item: (-item[1] / item[2], -item[1], -item[3], item[0]))


def describe(entry):
    compared = entry["compared"]
    words = sum(compared[band] for band in BANDS)
    higher = compared.get("higher", 0.0)
    formats = ", ".join(f"{name} {count}" for name, count in sorted(compared.get("pages", {}).items(), key=lambda item: -item[1]))
    used = " ".join(f"{stage} {name}" for stage, name in sorted(programs(entry))) or "no shader"
    return (f"{entry['pass']} ({entry['kind']}, frame {entry['frame']}): {share(entry, 'major'):.1%} of {words} words far apart, "
            f"{share(entry, 'minor'):.1%} a little, {higher:+.3f} on average; pages by format: {formats or 'none'}; {used}")


def render(passes, least, top):
    wrong = [entry for entry in passes if differs(entry, least)]
    lines = [f"{len(passes)} passes compared with the CPU driver, {len(wrong)} differ in at least {least:.1%} of their words"]
    if not wrong:
        return "\n".join(lines)
    lines.append(f"First: {describe(wrong[0])}")
    lines.append("Worst:")
    lines.extend(f"  {describe(entry)}" for entry in sorted(wrong, key=lambda entry: -share(entry, "major"))[:top])
    lines.append("Shaders by how many of their passes differ:")
    for (stage, name), count, total, most in suspects(passes, least)[:top]:
        lines.append(f"  {stage} {name}: {count} of {total}, up to {most:.1%} of the words")
    return "\n".join(lines)


def inheritable(descriptor):
    if os.name != "nt":
        return descriptor, {"pass_fds": (descriptor,)}
    import msvcrt
    handle = msvcrt.get_osfhandle(descriptor)
    os.set_handle_inheritable(handle, True)
    startup = subprocess.STARTUPINFO(lpAttributeList={"handle_list": [handle]})
    return handle, {"startupinfo": startup, "close_fds": True}


def start(replay, capture, directory, option, descriptor, environment):
    handle, inherited = inheritable(descriptor)
    command = [str(replay), str(capture), "--gpu-passes", str(directory), option, f"handle:{handle}"]
    with open(directory.with_suffix(".log"), "wb") as log:
        if os.name == "nt":
            import msvcrt
            logged = msvcrt.get_osfhandle(log.fileno())
            os.set_handle_inheritable(logged, True)
            inherited["startupinfo"].lpAttributeList["handle_list"].append(logged)
        return subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, env=environment, **inherited)


def compare(replay, capture, cpu_driver, out):
    out.mkdir(parents=True, exist_ok=True)
    card = {key: value for key, value in os.environ.items() if key not in DRIVER_VARIABLES}
    cpu = {**card, "VK_DRIVER_FILES": str(cpu_driver), "VK_ICD_FILENAMES": str(cpu_driver)}
    reading, writing = os.pipe()
    replays = {}
    try:
        replays["cpu"] = start(replay, capture, out / "cpu", "--pass-bytes", writing, cpu)
        os.close(writing)
        writing = None
        replays["card"] = start(replay, capture, out / "card", "--against", reading, card)
        os.close(reading)
        reading = None
        codes = {name: replays[name].wait() for name in ("card", "cpu")}
    except BaseException:
        for started in replays.values():
            started.kill()
            started.wait()
        raise
    finally:
        for descriptor in (reading, writing):
            if descriptor is not None:
                os.close(descriptor)
    failed = [name for name, code in codes.items() if code != 0]
    if failed:
        tails = "\n".join(f"{name} (exit {codes[name]}): " + " | ".join((out / f"{name}.log").read_text(encoding="utf-8", errors="replace").splitlines()[-3:]) for name in failed)
        raise RuntimeError(f"a replay failed\n{tails}")
    return read_passes(out / "card" / "passes.jsonl")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture", type=Path, help="directory of the frame capture")
    parser.add_argument("--replay", type=Path, required=True, help="agc_frame_replay of the build to check")
    parser.add_argument("--cpu-driver", type=Path, help="lvp_icd JSON file of Mesa's lavapipe; found on Linux by itself")
    parser.add_argument("--out", type=Path, help="keeps the records and logs in this directory")
    parser.add_argument("--least", type=float, default=0.01, help="a pass differs from this share of its words on (default 0.01)")
    parser.add_argument("--top", type=int, default=10, help="length of the lists (default 10)")
    options = parser.parse_args(argv)
    out = options.out or Path(tempfile.mkdtemp(prefix="anyps5-against-cpu-"))
    try:
        passes = compare(options.replay.resolve(), options.capture.resolve(), (options.cpu_driver or find_cpu_driver()).resolve(), out)
        print(render(passes, options.least, options.top))
    except (OSError, RuntimeError, ValueError) as error:
        print(f"frame_replay_against_cpu: {error}", file=sys.stderr)
        return 2
    finally:
        if options.out is None:
            shutil.rmtree(out, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
