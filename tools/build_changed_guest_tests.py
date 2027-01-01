import argparse
from collections import Counter
from heapq import nlargest
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_mingw_host_only_tests as host_only
from check_test_registration import testfile_commands
from select_tests import changed_verdict_test_names, chunks, ctest_index_file, ctest_tests, fixture_consumers, paths, real_path

BROAD_CHANGES = {
    "CMakeLists.txt",
    ".github/workflows/build.yml",
    "tools/build_mingw_host_only_tests.py",
    "tools/build_changed_guest_tests.py",
}
LIBRARY_LOAD_TEST = "patched_libraries_tests"
PUBLIC_HEADER_TESTS = re.compile(r"^public_headers(_compile_\d+)?$")
NID_TESTS = re.compile(r"^nid_")
LIBRARY_ORACLE_REPLAY = "library_oracle_replay"
LIBRARY_ORACLE_INPUTS = "tools/library-oracle/"
LIBRARY_ORACLE_TESTS = re.compile(r"^library_oracle(_|$)")
PUBLIC_HEADER_INPUTS = {"core/libs/tests/test_public_headers.py", "tools/nid_names.py"}
HEADER_SUFFIXES = (".h", ".hpp", ".hh", ".inl")


def phase_start(label, detail=""):
    suffix = f" ({detail})" if detail else ""
    print(f"[ci-timing] starting {label}{suffix}", flush=True)
    return time.perf_counter()


def phase_report(label, started, detail=""):
    elapsed = time.perf_counter() - started
    suffix = f" ({detail})" if detail else ""
    print(f"[ci-timing] {label}: {elapsed:.1f} s{suffix}", flush=True)
    return elapsed


def report_compiler_cache():
    try:
        subprocess.run(["ccache", "--show-stats"], check=False)
    except OSError:
        pass


def ninja_log_entries(build_dir):
    try:
        with (build_dir / ".ninja_log").open("rb") as log:
            if log.readline().rstrip() in (b"# ninja log v5", b"# ninja log v6", b"# ninja log v7"):
                return Counter(log)
    except FileNotFoundError:
        return Counter()
    except OSError:
        pass
    return None


def report_ninja_steps(build_dir, previous, phase):
    if previous is None:
        return
    current = ninja_log_entries(build_dir)
    if current is None:
        return
    steps = {}
    for line, count in current.items():
        if count <= previous.get(line, 0):
            continue
        match = re.fullmatch(rb"(\d{1,10})\t(\d{1,10})\t-?\d+\t([^\t\r\n]+)\t([0-9a-fA-F]+)\r?\n", line)
        if not match:
            continue
        start, end, output, command_hash = match.groups()
        elapsed = int(end) - int(start)
        if elapsed >= 0:
            steps.setdefault((start, end, command_hash), (elapsed, output))
    for elapsed, output in nlargest(10, steps.values()):
        name = output.decode("utf-8", errors="backslashreplace")
        print(f"[ci-timing] {phase} Ninja step: {elapsed} ms {name!a}", flush=True)


def build_targets(build_dir, batches, phase):
    previous = ninja_log_entries(build_dir)
    try:
        for index, batch in enumerate(batches, 1):
            if len(batches) > 1:
                label = f"{phase} batch {index}/{len(batches)}"
                detail = f"requested_targets={len(batch)}"
                started = phase_start(label, detail)
            try:
                subprocess.run(["cmake", "--build", str(build_dir), "--parallel", "3", "--target", *batch], check=True)
            finally:
                if len(batches) > 1:
                    phase_report(label, started, detail)
    finally:
        report_ninja_steps(build_dir, previous, phase)


def reaches_libs(changed):
    return any(
        path == "CMakeLists.txt" or path.startswith(("core/libs/", ".github/workflows/build.yml", "tools/") + host_only.BUILD_WIDE_PREFIXES)
        for path in changed
    )


def checks_public_headers(changed):
    return any(
        path in BROAD_CHANGES or path in PUBLIC_HEADER_INPUTS or path.startswith(host_only.BUILD_WIDE_PREFIXES)
        or path in ("core/libs/CMakeLists.txt",) or path.startswith("core/libs/") and path.endswith(HEADER_SUFFIXES)
        for path in (Path(item).as_posix() for item in changed if item)
    )


def checks_nid(changed):
    return any(
        path in BROAD_CHANGES or path.startswith(host_only.BUILD_WIDE_PREFIXES)
        or path == "core/libs/CMakeLists.txt" or path.startswith("core/libs/nid/")
        for path in (Path(item).as_posix() for item in changed if item)
    )


def script_test_patterns(changed):
    return [pattern for check, pattern in ((checks_public_headers, PUBLIC_HEADER_TESTS), (checks_nid, NID_TESTS)) if check(changed)]


def script_test_indices(build_dir, patterns, changed_wrappers=()):
    tests = ctest_tests(build_dir)
    indices = {
        index for index, test in enumerate(tests, 1)
        if changed_wrappers and any(
            Path(part).suffix == ".py" and Path(part).resolve() in changed_wrappers
            for part in paths(test.get("command", [])[1:])
        )
    }
    for pattern in patterns:
        matched = {index for index, test in enumerate(tests, 1) if pattern.match(test["name"])}
        if not matched:
            raise ValueError("no ctest registration matched " + pattern.pattern)
        indices |= matched
    return sorted(indices)


def registered_test_commands(build_dir):
    commands = {}
    for entries in testfile_commands(build_dir):
        for command, arguments in entries:
            if command == "add_test" and arguments:
                commands[arguments[0]] = arguments[1:]
    return commands


def scheduled_test_owners(build_dir, selection, targets_by_name, required_inputs=None):
    tests = ctest_tests(build_dir, "-I", selection)
    registered = registered_test_commands(build_dir)
    owners = set()
    for test in tests:
        if required_inputs:
            owners.update(required_inputs.get(test["name"], ()))
        for command in (test.get("command", []), registered.get(test["name"], [])):
            references = {
                target for part in paths(command[1:])
                if (target := target_from_argument(part, targets_by_name)) is not None
            }
            owner = test_owner(command, targets_by_name)
            if owner is not None:
                references.add(owner)
            if references:
                owners.update(references)
                break
    return owners, len(tests)


def broad_guest_change(changed):
    return any(path in BROAD_CHANGES or path.startswith(host_only.BUILD_WIDE_PREFIXES) or path.startswith("core/libs/") and (
        path.endswith(HEADER_SUFFIXES + (".cmake",)) or Path(path).name == "CMakeLists.txt"
    ) for path in changed)


def library_build_plan(source_root, targets, changed_paths):
    if changed_paths is None:
        return True, set()
    changed = {Path(path).as_posix() for path in changed_paths if path}
    if broad_guest_change(changed) or changed & PUBLIC_HEADER_INPUTS:
        return True, set()
    core_libs = (source_root / "core" / "libs").resolve()
    product_sources = {
        path for path in changed
        if path.startswith("core/libs/") and not host_only.is_core_libs_test_source(source_root / path, core_libs)
    }
    if not product_sources:
        return False, set()
    libraries, covered = set(), set()
    for target in targets.values():
        if not host_only.is_product_library(target, source_root):
            continue
        for source in target.get("sources", []):
            if source.get("isGenerated"):
                continue
            relative = host_only.source_relative_path(source_root, source_root / source["path"])
            if relative in product_sources:
                libraries.add(target["name"])
                covered.add(relative)
    if product_sources - covered:
        return True, set()
    return False, libraries


def shared_library_test_inputs(build_dir, source_root, targets, changed_paths):
    changed = {Path(path).as_posix() for path in changed_paths or () if path}
    broad = changed_paths is None or broad_guest_change(changed)
    changed_sources = {path for path in changed if path.startswith("core/libs/")}
    if not broad and not changed_sources:
        return {}
    libraries = set()
    for target in targets.values():
        if target.get("type") not in {"SHARED_LIBRARY", "MODULE_LIBRARY"}:
            continue
        for source in target.get("sources", []):
            if source.get("isGenerated"):
                continue
            path = source_root / source["path"]
            modified = host_only.source_relative_path(source_root, path) in changed_sources
            if not broad and not modified:
                continue
            if host_only.is_core_libs_test_source(path, source_root / "core/libs") or (
                modified and host_only.is_product_library(target, source_root)
            ):
                libraries.add(target["name"])
                break
    required = {}
    if libraries:
        root = build_dir.resolve()
        artifacts = {Path(real_path(str(root / artifact["path"]))): target["name"]
                     for target in targets.values() for artifact in target.get("artifacts", [])}
        for name, command in registered_test_commands(root).items():
            inputs = {artifacts.get(Path(real_path(part))) for part in paths(command)}
            inputs.discard(None)
            if libraries & inputs:
                required[name] = inputs
    return required


def guest_test_targets(source_root, targets, changed_paths=None):
    selected = []
    product_by_link_command = {}
    for target in targets.values():
        if target.get("type") != "EXECUTABLE":
            continue
        target_source_dir = (source_root / target["paths"]["source"]).resolve()
        try:
            target_source_dir.relative_to(source_root / "core" / "libs")
        except ValueError:
            continue
        sources = [source_root / source["path"] for source in target.get("sources", []) if not source.get("isGenerated")]
        if not any(host_only.is_core_libs_test_source(source, source_root / "core" / "libs") for source in sources):
            continue
        if not host_only.links_guest_libc(target):
            command = host_only.link_command(target)
            if command not in product_by_link_command:
                product_by_link_command[command] = host_only.links_product_library(target, targets, source_root)
            if not product_by_link_command[command]:
                continue
        selected.append(target)
    if changed_paths is None:
        return sorted({target["name"] for target in selected}, key=str.casefold)
    changed = {Path(path).as_posix() for path in changed_paths if path}
    broad_change = broad_guest_change(changed)
    loads_libraries = broad_change or any(path.startswith("core/libs/prx/") for path in changed)
    load_test = [LIBRARY_LOAD_TEST] if loads_libraries and any(
        target.get("name") == LIBRARY_LOAD_TEST and target.get("type") == "EXECUTABLE" for target in targets.values()) else []
    if broad_change:
        return sorted({target["name"] for target in selected} | set(load_test), key=str.casefold)
    return [
        target["name"] for target in selected
        if changed & host_only.target_reached_sources(target, targets, source_root, include_product_libraries=True)
    ] + load_test


def library_oracle_patterns(source_root, targets, changed_paths=None):
    replay = next((target for target in targets.values() if target.get("name") == LIBRARY_ORACLE_REPLAY), None)
    if replay is None:
        return []
    if changed_paths is not None:
        changed = {Path(path).as_posix() for path in changed_paths if path}
        rebuilds_all_libraries, _ = library_build_plan(source_root, targets, changed_paths)
        if (not rebuilds_all_libraries and not any(path.startswith(LIBRARY_ORACLE_INPUTS) for path in changed)
                and not changed & host_only.target_reached_sources(replay, targets, source_root, include_product_libraries=True)):
            return []
    return [LIBRARY_ORACLE_TESTS]


def core_lib_test_targets(source_root, targets, changed_paths=None):
    guest = guest_test_targets(source_root, targets, changed_paths)
    host = host_only.host_only_test_targets(source_root, targets, changed_paths)
    return sorted(set(guest) | set(host), key=str.casefold)


def changed_python_wrappers(source_root, changed_paths):
    return {
        (source_root / path).resolve() for path in changed_paths
        if Path(path).as_posix().startswith("core/libs/") and Path(path).suffix == ".py"
    }


def target_artifact_names(target):
    names = set()
    for artifact in target.get("artifacts", []):
        name = Path(artifact.get("path", "")).name
        if name:
            if name.casefold().endswith(".exe"):
                name = name[:-4]
            names.add(name)
    names.add(target.get("name", ""))
    names.discard("")
    return {name.casefold(): target["name"] for name in names}


def target_from_argument(argument, targets_by_name):
    name = Path(argument).name.casefold().removesuffix(".exe")
    return targets_by_name.get(name)


def test_owner(command, targets_by_name):
    candidates = [command[0]] if command else []
    if "--" in command:
        separator = command.index("--")
        if command[1:3] == ["-E", "env"] and Path(command[0]).stem.casefold() == "cmake":
            program = next((part for part in command[3:separator] if not part.startswith("-") and "=" not in part), None)
            if program:
                candidates.append(program)
        candidates += command[separator + 1:separator + 2]
    else:
        candidates += [part for part in command[1:] if not part.startswith("-")
                       and (Path(part).suffix.casefold() == ".exe" or "/" in part or "\\" in part)]
    for part in candidates:
        target = target_from_argument(part, targets_by_name)
        if target is not None:
            return target
    return None


def ctest_resolutions(build_dir, targets_by_name, selected=None):
    tests = ctest_tests(build_dir)
    resolutions = {}
    for index, test in enumerate(tests, 1):
        command = [str(part) for part in test.get("command", [])]
        owner = test_owner(command, targets_by_name)
        references = {
            target_from_argument(part, targets_by_name) for part in command
            if not part.startswith("-") and ("/" in part or "\\" in part or Path(part).suffix.casefold() == ".exe")
        }
        if owner is not None and (selected is None or owner in selected or references & selected):
            resolutions[test["name"]] = (owner, index)

    for index in fixture_consumers(tests, {index for _, index in resolutions.values()}):
        resolutions[tests[index - 1]["name"]] = (None, index)
    return resolutions


def run(build_dir, selected, targets_by_name, output_log=None, script_tests=(), changed_wrappers=(), required_inputs=None, library_build=None):
    total = time.perf_counter()
    build_libs, changed_libraries = library_build if library_build is not None else (True, set())
    if build_libs:
        label, detail = "build libs", "requested_targets=1"
        started = phase_start(label, detail)
        try:
            build_targets(build_dir, [("libs",)], "libs")
        finally:
            phase_report(label, started, detail)
    elif changed_libraries:
        label, detail = "build changed library targets", f"requested_targets={len(changed_libraries)}"
        started = phase_start(label, detail)
        try:
            build_targets(build_dir, list(chunks(sorted(changed_libraries, key=str.casefold))), label)
        finally:
            phase_report(label, started, detail)
    else:
        label, detail = "build libraries", "requested_targets=0, no product source changed"
        phase_report(label, phase_start(label, detail), detail)
    indices = set()
    if script_tests or changed_wrappers:
        started = phase_start("script test discovery")
        indices = set(script_test_indices(build_dir, script_tests, changed_wrappers))
        phase_report("script test discovery", started, f"selected_indices={len(indices)}")
    selected_names = set(selected)
    if selected:
        batches = list(chunks(selected))
        selected_detail = f"requested_targets={len(selected)}, batches={len(batches)}"
        started = phase_start("build selected test targets", selected_detail)
        try:
            build_targets(build_dir, batches, "selected test targets")
        finally:
            phase_report("build selected test targets", started, selected_detail)
        started = phase_start("ctest discovery")
        resolutions = ctest_resolutions(build_dir, targets_by_name, selected_names)
        phase_report("ctest discovery", started, f"resolved_tests={len(resolutions)}")
        missing = sorted(selected_names - {owner for owner, _ in resolutions.values()})
        if missing:
            raise ValueError("no ctest registration resolved for: " + ", ".join(missing))
        indices.update(index for _, index in resolutions.values())
    if not indices:
        if build_libs:
            print("No core/libs test sources changed; the changed product sources were built through the libs target")
        elif changed_libraries:
            print("No core/libs test sources changed; the changed product sources were built through their own targets")
        else:
            print("No core/libs test sources changed")
        phase_report("total", total)
        return
    with ctest_index_file("0,0,0," + ",".join(map(str, sorted(indices)))) as selection:
        started = phase_start("scheduled test owner discovery")
        owners, scheduled_count = scheduled_test_owners(build_dir, selection, targets_by_name, required_inputs)
        additional = owners - selected_names
        phase_report("scheduled test owner discovery", started,
                     f"owner_targets={len(owners)}, additional_owner_targets={len(additional)}")
        if additional:
            batches = list(chunks(sorted(additional, key=str.casefold)))
            additional_detail = f"requested_targets={len(additional)}, batches={len(batches)}"
            started = phase_start("build additional test owners", additional_detail)
            try:
                build_targets(build_dir, batches, "additional test owners")
            finally:
                phase_report("build additional test owners", started, additional_detail)
        report_compiler_cache()
        ctest_detail = f"scheduled_tests={scheduled_count}, selected_indices={len(indices)}"
        started = phase_start("ctest", ctest_detail)
        try:
            subprocess.run(["ctest", "--test-dir", str(build_dir), "--output-on-failure", "--timeout", "120",
                            "--parallel", "4", "--no-tests=error", "--repeat", "until-pass:2", "-I", selection,
                            *(["--output-log", str(output_log)] if output_log else [])], check=True)
        finally:
            phase_report("ctest", started, ctest_detail)
    phase_report("total", total)


def main(argv=None):
    parser = argparse.ArgumentParser(description="build and run changed guest and host-only core/libs tests")
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("changed_paths", nargs="?", type=Path)
    parser.add_argument("--output-log", type=Path)
    args = parser.parse_args(argv)
    try:
        changed_paths = host_only.read_changed_paths(args.changed_paths) if args.changed_paths else None
        if changed_paths is not None:
            listed = {Path(path).as_posix() for path in changed_paths if path}
            if not reaches_libs(listed) and not script_test_patterns(listed):
                print("No changed core/libs tests require a run")
                return 0
        source_root, targets = host_only.read_reply(Path(os.path.realpath(args.build_dir)))
        verdict_tests = changed_verdict_test_names(args.build_dir, source_root, changed_paths)
        selected = [] if verdict_tests else core_lib_test_targets(source_root, targets, changed_paths)
        required_inputs = shared_library_test_inputs(args.build_dir, source_root, targets, changed_paths)
        library_tests = () if verdict_tests else required_inputs.keys()
        changed_wrappers = changed_python_wrappers(source_root, changed_paths or [])
        if not selected and not library_tests and not changed_wrappers and not verdict_tests:
            print("No core/libs test sources changed")
        if selected:
            print("Core/libs tests:")
            print("\n".join(selected))
        if library_tests:
            print("Tests using changed shared libraries:")
            print("\n".join(sorted(library_tests)))
        by_name = {target.get("name"): target for target in targets.values()}
        targets_by_name = {}
        for name, target in by_name.items():
            if target.get("type") == "EXECUTABLE":
                targets_by_name.update(target_artifact_names(target))
                targets_by_name[name.casefold()] = name
        script_tests = script_test_patterns(changed_paths) if changed_paths is not None else []
        script_tests.extend(re.compile(rf"^{re.escape(name)}$") for name in sorted(library_tests))
        if verdict_tests:
            script_tests.extend(re.compile(re.escape(name) + r"\Z") for name in sorted(verdict_tests))
            print("CTest verdict selection: " + ", ".join(sorted(verdict_tests)))
        else:
            script_tests.extend(library_oracle_patterns(source_root, targets, changed_paths))
        run(args.build_dir, selected, targets_by_name, args.output_log, script_tests, changed_wrappers, required_inputs,
            library_build_plan(source_root, targets, changed_paths))
    except (OSError, KeyError, TypeError, ValueError, json.JSONDecodeError, subprocess.CalledProcessError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
