import argparse
import functools
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import time
from collections import Counter
from heapq import nlargest

from check_test_registration import INCLUDED_SOURCE, cpp_source
from performance_compare import unique_json_object

BUILD_WIDE_PREFIXES = ("3rdparty/", "cmake/", ".gitmodules")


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
    except Exception:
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


def build_targets_timed(build_dir, batches, phase):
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


def object_document(value, path, name):
    if not isinstance(value, dict):
        raise ValueError(f"{path}: invalid {name} (expected an object)")
    return value


def object_entries(value, path, name):
    if not isinstance(value, list) or any(not isinstance(item, dict) for item in value):
        raise ValueError(f"{path}: invalid {name} (expected a list of objects)")
    return value


def target_document(value, path):
    target = object_document(value, path, "CMake target")
    if "name" in target and not isinstance(target["name"], str):
        raise ValueError(f"{path}: invalid CMake target name (expected a string)")
    link = object_document(target.get("link", {}), path, "CMake target link")
    object_entries(link.get("commandFragments", []), path, "CMake link command fragments")
    object_entries(target.get("artifacts", []), path, "CMake target artifacts")
    object_entries(target.get("sources", []), path, "CMake target sources")
    return target


def read_cmake_reply(path):
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError(f"{path}: CMake reply must be a regular file")
    try:
        return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_json_object)
    except RecursionError as error:
        raise ValueError(f"{path}: CMake reply is nested too deeply") from error
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error


def read_reply(build_dir):
    reply_dir = build_dir / ".cmake" / "api" / "v1" / "reply"
    indexes = [*reply_dir.glob("index-*.json"), *reply_dir.glob("error-*.json")]
    if not indexes:
        raise ValueError(f"{reply_dir}: no CMake File API index; configure with the codemodel-v2 query first")
    index = max(indexes, key=lambda path: (path.name.split("-", 1)[1], path.name.startswith("error-")))
    if index.name.startswith("error-"):
        raise ValueError(f"{index}: latest CMake generation failed; configure successfully before selecting targets")
    document = object_document(read_cmake_reply(index), index, "CMake File API index")
    reply = object_document(document.get("reply", {}), index, "CMake File API reply")
    codemodel = reply.get("codemodel-v2")
    if codemodel is None:
        objects = object_entries(document.get("objects", []), index, "CMake File API objects")
        codemodel = next((entry for entry in objects if entry.get("kind") == "codemodel"
                          and object_document(entry.get("version"), index, "CMake codemodel version").get("major") == 2), None)
    if codemodel is None:
        raise ValueError(f"{index}: missing codemodel-v2 reply")
    codemodel = object_document(codemodel, index, "CMake codemodel reference")
    if not codemodel:
        raise ValueError(f"{index}: missing codemodel-v2 reply")
    model_path = reply_dir / codemodel["jsonFile"]
    model = object_document(read_cmake_reply(model_path), model_path, "CMake codemodel")
    configurations = object_entries(model.get("configurations", []), model_path, "CMake configurations")
    if len(configurations) != 1:
        raise ValueError(f"{index}: expected one CMake configuration, found {len(configurations)}")
    configuration = configurations[0]
    targets = {}
    for target in object_entries(configuration.get("targets", []), model_path, "CMake target references"):
        target_id = target.get("id")
        if not isinstance(target_id, str) or not target_id:
            raise ValueError(f"{model_path}: invalid CMake target id (expected a nonempty string)")
        if target_id in targets:
            raise ValueError(f"{model_path}: duplicate CMake target id {target_id!r}")
        target_path = reply_dir / target["jsonFile"]
        targets[target_id] = target_document(read_cmake_reply(target_path), target_path)
    return Path(model["paths"]["source"]).resolve(), targets


def link_command(target):
    link = target.get("link", {})
    fragments = link.get("commandFragments", [])
    return " ".join(fragment.get("fragment", "") for fragment in fragments)


def is_libc_link(name, target):
    if name == "libc":
        return True
    command = link_command(target)
    return re.search(r"(?i)(?:^|[/\\\s])(?:libc\.prx|(?:lib)?libc\.dll\.a)(?:$|[\s\"'])", command) is not None


def links_guest_libc(target):
    return is_libc_link(target["name"], target)


def is_core_libs_test_source(source_path, core_libs):
    try:
        relative = source_path.resolve().relative_to(core_libs)
    except ValueError:
        return False
    return "tests" in relative.parent.parts


def is_product_library(target, source_root):
    if target.get("type") not in {"STATIC_LIBRARY", "SHARED_LIBRARY", "MODULE_LIBRARY"}:
        return False
    source_dir = (source_root / target["paths"]["source"]).resolve()
    core_libs = (source_root / "core" / "libs").resolve()
    try:
        source_dir.relative_to(core_libs)
    except ValueError:
        return False
    sources = target.get("sources", [])
    if not isinstance(sources, list) or any(not isinstance(source, dict) for source in sources):
        raise ValueError("invalid library sources: expected a list of objects")
    original_sources = [source_root / source["path"] for source in sources if not source.get("isGenerated")]
    if not original_sources:
        try:
            source_dir.relative_to(core_libs / "tests")
        except ValueError:
            return True
        return False
    return not all(is_core_libs_test_source(source, core_libs) for source in original_sources)


def link_command_mentions_target(command, target):
    link_names = set()
    for artifact in target.get("artifacts", []):
        name = Path(artifact.get("path", "")).name
        if name and re.search(rf"(?i)(?:^|[/\\:=\s\"',]){re.escape(name)}(?=$|[\s\"',])", command):
            return True
        for suffix in (".dll.a", ".dylib", ".prx", ".so", ".a", ".lib"):
            if name.casefold().endswith(suffix):
                name = name[:-len(suffix)]
                break
        if name.startswith("lib") and target.get("name", "").casefold() != "libc":
            name = name[3:]
        if name:
            link_names.add(name)
    target_name = target.get("name", "")
    if target_name:
        link_names.add(target_name)
    return any(
        re.search(rf"(?i)(?:^|\s)-l{re.escape(name)}(?=$|\s)", command) is not None
        for name in link_names
    )


def links_product_library(target, targets, source_root):
    if links_guest_libc(target):
        return True
    pending = [target]
    seen = set()
    while pending:
        current = pending.pop()
        command = link_command(current)
        if not command:
            continue
        for candidate_id, candidate in targets.items():
            if candidate_id in seen or candidate.get("type") not in {"STATIC_LIBRARY", "SHARED_LIBRARY", "MODULE_LIBRARY"}:
                continue
            if not link_command_mentions_target(command, candidate):
                continue
            if is_product_library(candidate, source_root) or links_guest_libc(candidate):
                return True
            seen.add(candidate_id)
            pending.append(candidate)
    return False


def source_relative_path(source_root, source):
    try:
        return source.relative_to(source_root).as_posix()
    except ValueError:
        return None


@functools.cache
def included_sources(source_root, relative, include_dirs):
    source = source_root / relative
    try:
        text = source.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ()
    if '.cpp"' not in text.replace("\\\n", "").replace("\\\r\n", ""):
        return ()
    found = []
    for name in INCLUDED_SOURCE.findall(cpp_source(text, keep_strings=True)):
        for directory in (source.parent, *(source_root / include for include in include_dirs)):
            included = (directory / name).resolve()
            if included.is_file():
                included = source_relative_path(source_root, included)
                if included is not None:
                    found.append(included)
                break
    return tuple(found)


def compile_group_includes(target):
    return [tuple(entry["path"] for entry in group.get("includes") or []
                  if isinstance(entry, dict) and isinstance(entry.get("path"), str) and entry["path"])
            if isinstance(group, dict) else () for group in target.get("compileGroups") or []]


def target_reached_sources(target, targets, source_root, include_product_libraries=False):
    reached = set()
    pending = []
    visited = set()
    queue = [target]
    if "id" in target:
        visited.add(target["id"])
    while queue:
        current = queue.pop()
        groups = compile_group_includes(current)
        for item in current.get("sources") or []:
            if not isinstance(item, dict) or not isinstance(item.get("path"), str) or not item["path"]:
                raise ValueError("invalid target source: expected an object with a nonempty path")
            if not item.get("isGenerated"):
                relative = source_relative_path(source_root, source_root / item["path"])
                if relative is not None:
                    reached.add(relative)
                    index = item.get("compileGroupIndex")
                    pending.append((relative, groups[index] if isinstance(index, int) and 0 <= index < len(groups) else ()))
        dependencies = current.get("dependencies", [])
        if not isinstance(dependencies, list) or any(not isinstance(dep, dict) for dep in dependencies):
            raise ValueError("invalid dependency list: expected a list of objects")
        for dep in dependencies:
            dep_id = dep.get("id")
            if not isinstance(dep_id, str) or not dep_id or dep_id not in targets:
                raise ValueError(f"unknown dependency target id: {dep_id}")
            dependency = targets[dep_id]
            kind = dependency.get("type")
            if kind not in {"OBJECT_LIBRARY", "STATIC_LIBRARY", "INTERFACE_LIBRARY", "SHARED_LIBRARY", "MODULE_LIBRARY"}:
                continue
            if (not include_product_libraries and kind in {"SHARED_LIBRARY", "MODULE_LIBRARY"}
                    and is_product_library(dependency, source_root)):
                continue
            if dep_id not in visited:
                visited.add(dep_id)
                queue.append(dependency)
    while pending:
        relative, include_dirs = pending.pop()
        for included in included_sources(source_root, relative, include_dirs):
            if included not in reached:
                reached.add(included)
                pending.append((included, include_dirs))
    return reached


def host_only_test_targets(source_root, targets, changed_paths=None):
    qualifying_targets = []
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
        if not any(is_core_libs_test_source(source, source_root / "core" / "libs") for source in sources):
            continue
        if links_guest_libc(target):
            continue
        command = link_command(target)
        if command not in product_by_link_command:
            product_by_link_command[command] = links_product_library(target, targets, source_root)
        if product_by_link_command[command]:
            continue
        qualifying_targets.append(target)
    selected = sorted({target["name"] for target in qualifying_targets}, key=str.casefold)
    if changed_paths is None:
        return selected
    changed = {Path(path).as_posix() for path in changed_paths if path}
    broad_change = any(
        path in {"CMakeLists.txt", ".github/workflows/build.yml", "tools/build_mingw_host_only_tests.py"}
        or path.startswith(BUILD_WIDE_PREFIXES)
        or path.startswith("core/libs/") and (
            path.endswith((".h", ".hpp", ".hh", ".inl", ".cmake")) or Path(path).name == "CMakeLists.txt"
        )
        for path in changed
    )
    if broad_change:
        return selected
    matched = []
    for target in qualifying_targets:
        sources = target_reached_sources(target, targets, source_root)
        if changed & sources:
            matched.append(target["name"])
    return sorted(set(matched), key=str.casefold)


def read_changed_paths(path):
    data = path.read_bytes()
    if b"\0" in data:
        return [name for name in data.decode("utf-8").split("\0") if name]
    return data.decode("utf-8-sig").splitlines()


def main(argv=None):
    parser = argparse.ArgumentParser(description="build core/libs test executables that do not link guest libc")
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("changed_paths", nargs="?", type=Path)
    parser.add_argument("--list-only", action="store_true")
    args = parser.parse_args(argv)
    total = time.perf_counter()
    try:
        source_root, targets = read_reply(Path(os.path.realpath(args.build_dir)))
        changed_paths = read_changed_paths(args.changed_paths) if args.changed_paths else None
        selected = host_only_test_targets(source_root, targets, changed_paths)
        if not selected:
            print("No changed host-only core/libs test executables require a link check")
            return 0
        print("Host-only core/libs test executables:")
        print("\n".join(selected))
        if not args.list_only:
            from select_tests import chunks
            batches = list(chunks(selected))
            started = phase_start("build host-only test targets", f"requested_targets={len(selected)}, batches={len(batches)}")
            try:
                build_targets_timed(args.build_dir, batches, "host-only test targets")
            finally:
                phase_report("build host-only test targets", started, f"requested_targets={len(selected)}, batches={len(batches)}")
            report_compiler_cache()
    except (OSError, KeyError, TypeError, ValueError, json.JSONDecodeError, subprocess.CalledProcessError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1
    finally:
        phase_report("total", total)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
