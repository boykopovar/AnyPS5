import argparse
import collections
import errno
import functools
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path

REGISTRATION_SPEC = importlib.util.spec_from_file_location("check_test_registration", Path(__file__).with_name("check_test_registration.py"))
REGISTRATION = importlib.util.module_from_spec(REGISTRATION_SPEC)
REGISTRATION_SPEC.loader.exec_module(REGISTRATION)

FULL = re.compile(r"^CMakeLists\.txt$|^core/libs/CMakeLists\.txt$|^\.github/workflows/build\.yml$"
                  r"|^3rdparty/|^cmake/|^\.gitmodules$|^tools/select_tests\.py$")
LOCAL = re.compile(r"(^|/)CMakeLists\.txt$|\.cmake$")
BATCH = 20000
CTEST_INDEX_PREFIX = "0,0,0,"
VERDICT_FRAGMENT = re.compile(r"core/libs/(?:[A-Za-z0-9_-]+/)+tests/cmake/[A-Za-z0-9_-]+\.cmake")
VERDICT_COMMAND = re.compile(r"^[ \t]*set_tests_properties[ \t]*\((?P<arguments>[^()\n]*)\)[ \t]*$"
                             r"|(?P<paren>[()])", re.I | re.M)
VERDICT_ARGUMENT = r'(?:[A-Za-z0-9_.+/-]+|"(?:[^"\\]|\\.)*")'
VERDICT_ARGUMENTS = re.compile(rf"[ \t]*{VERDICT_ARGUMENT}(?:[ \t]+{VERDICT_ARGUMENT})*[ \t]*")
TEST_NAME = re.compile(r"[A-Za-z0-9_.+-]+")
VERDICT_PROPERTIES = {"PASS_REGULAR_EXPRESSION", "FAIL_REGULAR_EXPRESSION", "SKIP_REGULAR_EXPRESSION"}
LITERAL_VERDICT = re.compile(r'"[^"\\$\r\n]*"')


def read_cmake_cache(path):
    cache = {}
    for line in (Path(path) / "CMakeCache.txt").read_text(encoding="utf-8-sig").splitlines():
        name, _, value = line.partition("=")
        cache[name.partition(":")[0]] = value
    return cache


def ctest_program(cache):
    configured = cache.get("CMAKE_CTEST_COMMAND")
    return (shutil.which(configured) if configured else None) or "ctest"


class Build:
    def __init__(self, path):
        cache = read_cmake_cache(path)
        self.path = os.path.normpath(cache["CMAKE_CACHEFILE_DIR"])
        self.source = os.path.normpath(cache["CMAKE_HOME_DIRECTORY"])
        try:
            same_directory = os.path.samefile(path, self.path)
        except FileNotFoundError:
            same_directory = False
        if not same_directory:
            raise ValueError(f"CMake cache belongs to {self.path}; configure this directory first")
        self.program = cache.get("CMAKE_MAKE_PROGRAM") or "ninja"
        self.ctest = ctest_program(cache)
        self.encoding = "utf-8"
        if sys.platform == "win32":
            try:
                codepage = self.run("-t", "wincodepage", errors="replace").strip()
            except subprocess.CalledProcessError as error:
                detail = (error.stderr or "").strip() or error
                raise ValueError(f"{self.program} -t wincodepage failed; select_tests needs a build directory generated for Ninja 1.11 or newer: {detail}") from error
            self.encoding = {"Build file encoding: UTF-8": "utf-8", "Build file encoding: ANSI": "mbcs"}[codepage]

    def run(self, *args, errors="strict"):
        return subprocess.run([self.program, "-C", self.path, *args], capture_output=True, text=True,
                              encoding=self.encoding, errors=errors, check=True).stdout

    def absolute(self, path):
        absolute = os.path.normpath(path if os.path.isabs(path) else os.path.join(self.path, path))
        for root in sorted((self.path, self.source), key=len, reverse=True):
            if inside(absolute, root):
                return real_path(root).rstrip(os.sep) + absolute[len(root.rstrip(os.sep)):]
        return absolute

    def key(self, path):
        return os.path.normcase(self.absolute(path))

    def repo(self, path):
        absolute = self.absolute(path)
        source, build = real_path(self.source), real_path(self.path)
        if not inside(absolute, source):
            return None
        if inside(build, source) and inside(absolute, build):
            return None
        return relative(absolute, source)

    def query(self, targets):
        found = {}
        for batch in chunks(targets):
            current, section = None, None
            for line in self.run("-t", "query", *batch).splitlines():
                if not line.startswith(" "):
                    current = line.rstrip(":")
                    found[current] = {"inputs": [], "phony": False}
                elif line.startswith("  input: "):
                    section = "inputs"
                    found[current]["phony"] = line.strip() == "input: phony"
                elif line.startswith("  outputs:"):
                    section = None
                elif section and line.startswith("    "):
                    found[current]["inputs"].append(line.strip().removeprefix("|| ").removeprefix("| "))
        return found

    def walk(self, roots):
        built = {line.rpartition(": ")[0] for line in self.run("-t", "targets", "all").splitlines()}
        nodes, todo = {}, list(roots)
        while todo:
            batch = sorted({t for t in todo if t not in nodes and t in built})
            if not batch:
                break
            nodes.update(self.query(batch))
            todo = [i for t in batch for i in nodes.get(t, {"inputs": []})["inputs"]]
        return nodes

    def leaves(self):
        leaves, todo, seen = set(), ["all"], set()
        while todo:
            batch = sorted(set(todo) - seen)
            seen.update(batch)
            nodes = self.query(batch) if batch else {}
            todo = [i for t in batch if nodes.get(t, {}).get("phony") for i in nodes[t]["inputs"]]
            leaves.update(t for t in batch if t in nodes and not nodes[t]["phony"])
        return sorted(leaves)

    def outputs(self, paths):
        built = {line.rpartition(": ")[0] for line in self.run("-t", "targets", "all").splitlines()}
        return [path for path in paths if path in built]

    def tests(self, *arguments):
        listing = ctest_listing([self.ctest, "--test-dir", self.path], *arguments)
        missing = {test["name"] for test in listing["tests"] if not test.get("command")}
        if missing:
            commands = self.test_commands(missing)
            for test in listing["tests"]:
                candidates = commands.get(test["name"], set())
                if test["name"] in missing and len(candidates) == 1:
                    command = next(iter(candidates))
                    if command and os.path.isabs(command[0]):
                        test["command"] = list(command)
        return listing, listing["tests"]

    def test_commands(self, names):
        found, visited, pending = collections.defaultdict(set), set(), [Path(self.path)]
        while pending:
            try:
                directory = pending.pop().resolve()
            except RuntimeError:
                continue
            file = directory / "CTestTestfile.cmake"
            if directory in visited or not file.is_file():
                continue
            visited.add(directory)
            try:
                commands = list(REGISTRATION.commands(file.read_text(encoding="utf-8-sig")))
            except (OSError, UnicodeError, ValueError):
                continue
            for command, arguments in commands:
                if command == "subdirs":
                    pending.extend(directory / argument for argument in arguments)
                elif command == "add_test" and arguments and arguments[0] in names:
                    found[arguments[0]].add(tuple(arguments[1:]))
        return found

    def test_registration_files(self, names):
        found, visited, pending = collections.defaultdict(set), set(), [Path(self.path)]
        while pending:
            try:
                directory = pending.pop().resolve()
            except RuntimeError:
                continue
            file = directory / "CTestTestfile.cmake"
            if directory in visited or not file.is_file():
                continue
            visited.add(directory)
            try:
                text = file.read_text(encoding="utf-8-sig")
                commands = list(REGISTRATION.commands(text))
            except (OSError, UnicodeError, ValueError):
                continue
            source = re.search(r"^# Source directory: (.+)$", text, re.MULTILINE)
            for command, arguments in commands:
                if command == "subdirs":
                    pending.extend(directory / argument for argument in arguments)
                elif command == "add_test" and arguments and arguments[0] in names and source:
                    registration = self.repo(str(Path(source.group(1)) / "CMakeLists.txt"))
                    if registration:
                        found[arguments[0]].add(registration)
        return found

    def output(self, path):
        absolute = self.absolute(path)
        build = real_path(self.path)
        if not inside(absolute, build):
            return None
        return relative(absolute, build)

    def target(self, test):
        command = test.get("command") or []
        if not command:
            return None
        if command[1:3] != ["-E", "env"] or Path(command[0]).stem.casefold() != "cmake":
            return self.output(command[0])
        arguments = iter(command[3:])
        for part in arguments:
            if part == "--":
                executable = next(arguments, "")
                break
            if part == "--modify":
                next(arguments, None)
            elif part.startswith("--unset="):
                continue
            elif part.startswith("-"):
                return None
            elif "=" not in part:
                executable = part
                break
        else:
            return None
        if not os.path.isabs(executable):
            if not os.path.dirname(executable) or os.path.splitdrive(executable)[0]:
                return None
            directory = next((prop["value"] for prop in test.get("properties", ())
                              if prop["name"] == "WORKING_DIRECTORY"), self.path)
            executable = os.path.join(directory, executable)
        return self.output(executable)


@functools.lru_cache(maxsize=None)
def real_path(path):
    return os.path.realpath(path)


def inside(path, root):
    prefix = os.path.normcase(root).rstrip(os.sep) + os.sep
    return os.path.normcase(path).startswith(prefix)


def relative(path, root):
    root_len = len(root.rstrip(os.sep))
    return path[root_len + 1:].replace(os.sep, "/")


def paths(arguments):
    for argument in arguments:
        value = argument.partition("=")[2] if argument.startswith(("-D", "--")) else argument
        if os.path.isabs(value):
            yield value


def changed_paths(path):
    data = Path(path).read_bytes()
    if b"\0" in data:
        return [name for name in data.decode("utf-8").split("\0") if name]
    text = data.decode("utf-8-sig")
    return [line for line in re.split(r"\r\n?|\n", text) if line]


def dependency_path(data, base):
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        if sys.platform != "win32":
            raise
        return data.decode("mbcs")
    if sys.platform != "win32":
        return text
    try:
        ansi = data.decode("mbcs")
    except UnicodeDecodeError:
        return text
    if ansi != text and os.path.exists(os.path.join(base, ansi)) and not os.path.exists(os.path.join(base, text)):
        return ansi
    return text


def chunks(names):
    batch, size = [], 0
    for name in names:
        length = len(name) + 1
        if sys.platform == "win32":
            length = len(subprocess.list2cmdline([name]).encode("utf-16-le", "surrogatepass")) // 2 + 1
        if batch and size + length > BATCH:
            yield batch
            batch, size = [], 0
        batch.append(name)
        size += length
    if batch:
        yield batch


def _unique_json_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate test graph JSON key {key!r}")
        result[key] = value
    return result


def load_graph(path):
    try:
        graph = json.loads(Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=_unique_json_object)
    except RecursionError as error:
        raise ValueError(f"{path}: test graph is nested too deeply") from error
    if not isinstance(graph, dict) or not isinstance(graph.get("tests"), dict) or not isinstance(graph.get("closures"), dict):
        raise ValueError(f"{path}: invalid test graph (expected tests and closures objects)")
    fields = ("registered", "arguments", "sets", "requires", "depends", "cleanups")
    for name, test in graph["tests"].items():
        if isinstance(test, dict):
            test.setdefault("cleanups", [])
        if (not isinstance(name, str) or not isinstance(test, dict) or "target" not in test
                or not (test["target"] is None or isinstance(test["target"], str))
                or any(not isinstance(test.get(field), list)
                       or any(not isinstance(item, str) for item in test[field]) for field in fields)):
            raise ValueError(f"{path}: invalid test graph entry {name!r}")
    for name, paths in graph["closures"].items():
        if not isinstance(name, str) or not isinstance(paths, list) or any(not isinstance(path, str) for path in paths):
            raise ValueError(f"{path}: invalid test graph closure {name!r}")
    for name, test in graph["tests"].items():
        if test["target"] is not None and test["target"] not in graph["closures"]:
            raise ValueError(f"{path}: invalid test graph entry {name!r}: missing closure for {test['target']!r}")
    return graph


def dump(build, out):
    repo, key = functools.lru_cache(maxsize=None)(build.repo), functools.lru_cache(maxsize=None)(build.key)
    deps = collections.defaultdict(set)
    current = None
    recorded = subprocess.run([build.program, "-C", build.path, "-t", "deps"], capture_output=True, check=True).stdout
    for line in recorded.splitlines():
        if not line.startswith(b" ") and b": #deps" in line:
            current = key(line.split(b": #deps")[0].decode(build.encoding))
        elif line.strip() and current:
            path = repo(dependency_path(line.strip(), build.path))
            if path:
                deps[current].add(path)
    listing, listed = build.tests()
    graph = listing["backtraceGraph"]
    arguments = collections.defaultdict(set)
    registrations = collections.Counter(test["name"] for test in listed)
    duplicate_names = {name for name, count in registrations.items() if count > 1}
    duplicate_registrations = build.test_registration_files(duplicate_names) if duplicate_names else {}
    for test in listed:
        for path in paths((test.get("command") or [])[1:]):
            output = build.output(path)
            if output is not None:
                arguments[test["name"]].add(output)
    outputs = set(build.outputs(sorted(set().union(*arguments.values()))))
    targets = ({build.target(t) for t in listed} - {None}) | outputs
    nodes = build.walk(sorted(targets))
    closures = {}
    for target in sorted(targets):
        files, seen, todo = set(), set(), [target]
        while todo:
            name = todo.pop()
            if name in seen:
                continue
            seen.add(name)
            path = repo(name)
            if path:
                files.add(path)
            files |= deps.get(key(name), set())
            todo.extend(nodes.get(name, {"inputs": []})["inputs"])
        closures[target] = sorted(files)
    tests = {}
    for test in listed:
        registered, node = set(), test.get("backtrace")
        while node is not None:
            registered.add(repo(graph["files"][graph["nodes"][node]["file"]]))
            node = graph["nodes"][node].get("parent")
        props = {p["name"]: p["value"] for p in test.get("properties", [])}
        inputs = {repo(a) for a in paths((test.get("command") or [])[1:])} - {None}
        inputs.update(path for target in arguments[test["name"]] & outputs for path in closures[target])
        entry = tests.setdefault(test["name"], {"registered": set(), "arguments": set(), "requires": set(),
                                                  "sets": set(), "depends": set(), "cleanups": set(),
                                                  "target": build.target(test) if registrations[test["name"]] == 1 else None})
        entry["registered"].update(registered - {None})
        if registrations[test["name"]] > 1:
            entry["registered"].update(duplicate_registrations[test["name"]])
        entry["arguments"].update(inputs)
        entry["requires"].update(props.get("FIXTURES_REQUIRED", []))
        entry["sets"].update(props.get("FIXTURES_SETUP", []))
        entry["depends"].update(props.get("DEPENDS", []))
        entry["cleanups"].update(props.get("FIXTURES_CLEANUP", []))
    for entry in tests.values():
        for field in ("registered", "arguments", "requires", "sets", "depends", "cleanups"):
            entry[field] = sorted(entry[field])
    with open(out, "w", encoding="utf-8") as file:
        json.dump({"tests": tests, "closures": closures}, file)
    print(f"{len(tests)} tests, {len(closures)} build targets, {len(deps)} objects with header deps")


def select(graph, changed, reasons=None, details=None):
    full = [f for f in changed if FULL.search(f)]
    if full:
        if details is not None:
            details.update({"by_input": {}, "direct_tests": None, "transitive_tests": None,
                            "unresolved_dependencies": []})
        return None, full
    tests, closures = graph["tests"], {t: set(f) for t, f in graph["closures"].items()}
    files = set(changed)
    ancestors = {path[:i] for path in files for i, char in enumerate(path) if char == "/"}
    unknown = {path for path in files if "/" in path and not LOCAL.search(path)}
    for scope in closures.values():
        if not unknown:
            break
        unknown.difference_update(unknown & scope)
    for test in tests.values():
        if not unknown:
            break
        unknown.difference_update(test["arguments"])
    dirs = tuple(f.rpartition("/")[0] + "/" for f in changed if "/" in f and (LOCAL.search(f) or f in unknown))
    affected = {target for target, scope in closures.items()
                if not files.isdisjoint(scope) or (dirs and any(path.startswith(dirs) for path in scope))}
    picked = set()
    for name, test in tests.items():
        arguments, registered = set(test["arguments"]), set(test["registered"])
        if (test["target"] is None or test["target"] in affected
                or not files.isdisjoint(registered) or not files.isdisjoint(arguments)
                or not ancestors.isdisjoint(arguments)
                or (dirs and any(path.startswith(dirs) for path in arguments | registered))):
            picked.add(name)
            if reasons is not None:
                scope = closures.get(test["target"], set()) | arguments
                reasons[name] = (["no build executable"] if test["target"] is None else [])
                reasons[name] += ["input: " + path for path in sorted(files & scope)]
                reasons[name] += ["directory argument: " + path + "/" for path in sorted(ancestors & arguments)]
                reasons[name] += ["registration: " + path for path in sorted(files & set(test["registered"]))]
                reasons[name] += ["directory: " + directory for directory in dirs
                                  if any(path.startswith(directory) for path in scope | set(test["registered"]))]
    direct = set(picked)
    if details is not None:
        by_input = {path: {"direct": [], "directory_fallback": [], "unmatched": []} for path in changed}
        for path in changed:
            directory = path.rpartition("/")[0] + "/" if "/" in path else ""
            path_ancestors = {path[:i] for i, char in enumerate(path) if char == "/"}
            for name in sorted(direct):
                test = tests[name]
                scope = closures.get(test["target"], set()) | set(test["arguments"])
                registered = set(test["registered"])
                if path in scope or path in registered:
                    by_input[path]["direct"].append(name)
                elif (directory and directory in dirs and
                      any(item.startswith(directory) for item in scope | registered)) or path_ancestors & set(test["arguments"]):
                    by_input[path]["directory_fallback"].append(name)
                elif test["target"] is None:
                    by_input[path]["unmatched"].append(name)
        details.update({"by_input": by_input, "direct_tests": sorted(direct)})
    setups, consumers = collections.defaultdict(set), collections.defaultdict(set)
    for name, test in tests.items():
        for fixture in test["sets"]:
            setups[fixture].add(name)
        for fixture in test["requires"]:
            consumers[fixture].add(name)
    todo = list(picked)
    unresolved = set()
    while todo:
        name = todo.pop()
        test = tests[name]
        for extra in set(test["depends"]).union(*(setups[f] for f in test["requires"]),
                                               *(consumers[f] for f in test["sets"]),
                                               *(consumers[f] for f in test.get("cleanups", []))):
            if extra not in tests:
                if details is not None and extra in test["depends"]:
                    unresolved.add((extra, name))
                continue
            if reasons is not None:
                if set(test.get("cleanups", [])) & set(tests[extra]["requires"]):
                    kind = "fixture consumer of cleanup: "
                elif set(test["requires"]) & set(tests[extra]["sets"]):
                    kind = "fixture setup for: "
                elif set(test["sets"]) & set(tests[extra]["requires"]):
                    kind = "fixture consumer of: "
                else:
                    kind = "dependency of: "
                reasons.setdefault(extra, []).append(kind + name)
            if extra not in picked:
                picked.add(extra)
                todo.append(extra)
    if details is not None:
        details["transitive_tests"] = sorted(picked - direct)
        details["unresolved_dependencies"] = [
            {"dependency": dependency, "required_by": name} for dependency, name in sorted(unresolved)]
    return picked, []


def selection_details(graph, changed, picked):
    if picked is None:
        return {"executable_outputs": None, "paths_without_exact_match": None}
    unmatched = set(changed)
    outputs = set()
    for name in picked:
        test = graph["tests"][name]
        unmatched.difference_update(test["arguments"])
        unmatched.difference_update(test["registered"])
        if test["target"] is not None:
            outputs.add(test["target"])
    for target in outputs:
        unmatched.difference_update(graph["closures"][target])
    return {"executable_outputs": sorted(outputs), "paths_without_exact_match": sorted(unmatched)}


def ctest_listing(command, *arguments):
    return json.loads(subprocess.run([*command, "--show-only=json-v1", *arguments],
                                     capture_output=True, text=True, encoding="utf-8", check=True).stdout)


def validate_ctest_listing(listing):
    if not isinstance(listing, dict) or not isinstance(listing.get("tests"), list):
        raise ValueError("expected an object with a tests array")
    for index, test in enumerate(listing["tests"]):
        if not isinstance(test, dict):
            raise ValueError(f"test entry {index} must be an object")
        if not isinstance(test.get("name"), str) or not test["name"].strip():
            raise ValueError(f"test entry {index} must have a nonblank string name")
    return listing


def ctest_tests(build_dir, *arguments):
    return ctest_listing(["ctest", "--test-dir", str(build_dir)], *arguments).get("tests", [])


def masked_test_verdicts(source):
    content, code = REGISTRATION._mask_cmake(source)
    parts = []
    verdicts = []
    position = 0
    depth = 0
    for command in VERDICT_COMMAND.finditer(code):
        if (paren := command["paren"]) is not None:
            depth += 1 if paren == "(" else -1
            continue
        arguments = command.span("arguments")
        if depth or not VERDICT_ARGUMENTS.fullmatch(content, *arguments):
            continue
        tokens = list(REGISTRATION.ARGUMENT.finditer(content, *arguments))
        if len(tokens) < 4 or len(tokens) % 2 or not TEST_NAME.fullmatch(tokens[0].group()):
            continue
        if tokens[1].group() != "PROPERTIES":
            continue
        name = tokens[0].group()
        for prop, value in zip(tokens[2::2], tokens[3::2]):
            if prop.group() not in VERDICT_PROPERTIES or not LITERAL_VERDICT.fullmatch(value.group()):
                continue
            parts.append(source[position:value.start()])
            parts.append('""')
            position = value.end()
            verdicts.append((name, prop.group(), value.group()))
    parts.append(source[position:])
    return "".join(parts), verdicts


def changed_verdict_tests(source_root, changed_paths, base_sha):
    if not base_sha or not re.fullmatch(r"[0-9a-f]{40}", base_sha) or not changed_paths:
        return set()
    names = set()
    for path in changed_paths:
        path = Path(path).as_posix()
        if not VERDICT_FRAGMENT.fullmatch(path) or (source_root / path).is_symlink():
            return set()
        try:
            previous = subprocess.run(
                ["git", "cat-file", "blob", f"{base_sha}:{path}"], cwd=source_root,
                capture_output=True, text=True, encoding="utf-8",
            )
            current = (source_root / path).read_text(encoding="utf-8")
        except (OSError, UnicodeError):
            return set()
        if previous.returncode:
            return set()
        old_masked, old_values = masked_test_verdicts(previous.stdout)
        new_masked, new_values = masked_test_verdicts(current)
        if old_masked != new_masked or [item[:2] for item in old_values] != [item[:2] for item in new_values]:
            return set()
        changed = {old[0] for old, new in zip(old_values, new_values) if old[2] != new[2]}
        if not changed:
            return set()
        names.update(changed)
    return names


def fixture_consumers(tests, selected):
    setups = {}
    consumers = collections.defaultdict(list)
    for index, test in enumerate(tests, 1):
        properties = {item["name"]: item["value"] for item in test.get("properties", [])}
        setups[index] = properties.get("FIXTURES_SETUP", [])
        for fixture in properties.get("FIXTURES_REQUIRED", []):
            consumers[fixture].append(index)
    added = set()
    pending = list(selected)
    while pending:
        for fixture in setups[pending.pop()]:
            for consumer in consumers[fixture]:
                if consumer not in selected and consumer not in added:
                    added.add(consumer)
                    pending.append(consumer)
    return sorted(added)


def verdict_test_names(build_dir, names):
    tests = ctest_tests(build_dir)
    indices = {index for index, test in enumerate(tests, 1) if test["name"] in names}
    if {tests[index - 1]["name"] for index in indices} != names:
        return set()
    indices.update(fixture_consumers(tests, indices))
    if any(prop["name"] in {"DEPENDS", "FIXTURES_CLEANUP"}
           for index in indices for prop in tests[index - 1].get("properties", [])):
        return set()
    return {tests[index - 1]["name"] for index in indices}


def changed_verdict_test_names(build_dir, source_root, changed_paths):
    names = changed_verdict_tests(source_root, changed_paths, os.environ.get("ANYPS5_CTEST_BASE_SHA"))
    return verdict_test_names(build_dir, names) if names else set()


@contextmanager
def ctest_index_file(indices):
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "indices.txt"
        path.write_text(indices + "\n", encoding="utf-8")
        yield str(path)


def disabled(test):
    return any(p.get("name") == "DISABLED" and p.get("value") is True for p in test.get("properties") or [])


def plan(build, graph, picked):
    _, listed = build.tests()
    indices = [i for i, t in enumerate(listed, 1)
               if not disabled(t) and (t["name"] in picked or t["name"] not in graph["tests"])]
    if not indices:
        skip = {build.target(t) for t in listed} - {None}
        return {}, [t for t in build.leaves() if t not in skip], len(listed)
    with ctest_index_file(CTEST_INDEX_PREFIX + ",".join(map(str, indices))) as index_file:
        _, selected = build.tests("-I", index_file)
    names = {t["name"] for t in selected}
    run = {i: t["name"] for i, t in enumerate(listed, 1) if t["name"] in names}
    if any(not t.get("command") for t in listed if t["name"] in names):
        return run, build.leaves(), len(listed)
    kept_tests = [t for t in listed if t["name"] in names]
    keep = {build.target(t) for t in kept_tests}
    keep.update(build.output(a) for t in kept_tests for a in paths(t.get("command") or []))
    skip = {build.target(t) for t in listed if t["name"] not in names} - keep - {None}
    targets = [t for t in build.leaves() if t not in skip]
    return run, targets + build.outputs(sorted(keep - set(targets) - {None})), len(listed)


def read_test_selection(path):
    text = path.read_text(encoding="utf-8-sig")
    if text.strip() == CTEST_INDEX_PREFIX:
        return {}

    def unique_indices(pairs):
        selection = {}
        for index, name in pairs:
            if index in selection:
                raise ValueError(f"duplicate test index: {index}")
            selection[index] = name
        return selection

    selection = json.loads(text, object_pairs_hook=unique_indices)
    if not isinstance(selection, dict) or any(
            not re.fullmatch("[1-9][0-9]*", index) or not isinstance(name, str)
            for index, name in selection.items()):
        raise ValueError("invalid test selection")
    return selection


def escape(name):
    return name.replace("$", "$$").replace(":", "$:").replace(" ", "$ ")


def ctest_failed_indices(command):
    listing = subprocess.run(
        [*command, "--show-only=human", "--rerun-failed", "-FA", ".*"],
        capture_output=True, text=True, encoding="utf-8", check=True).stdout
    indices = re.findall(r"^  Test +# *([1-9][0-9]*): ", listing, re.MULTILINE)
    total = re.search(r"^Total Tests: *([0-9]+)\s*\Z", listing, re.MULTILINE)
    if total is None or len(indices) != int(total[1]) or len(set(indices)) != len(indices):
        raise ValueError("could not read test indices from the CTest rerun listing")
    return set(indices)


def ctest_arguments(arguments):
    selectors = argparse.ArgumentParser(prog="select_tests.py ctest", add_help=False, allow_abbrev=False)
    selectors.add_argument("--rerun-failed", action="store_true")
    value_options = (
        (("-L", "--label-regex"), "label_regex"),
        (("-LE", "--label-exclude"), "label_exclude"),
        (("-R", "--tests-regex"), "tests_regex"),
        (("-E", "--exclude-regex"), "exclude_regex"),
        (("-I", "--tests-information"), "tests_information"),
        (("--tests-from-file",), "tests_from_file"),
        (("--exclude-from-file",), "exclude_from_file"),
    )
    for names, destination in value_options:
        selectors.add_argument(*names, dest=destination, action="append")
    selectors.add_argument("-U", "--union", nargs="?", const=True)
    value_flags = {name for names, _ in value_options for name in names}
    tokens = iter(arguments)
    normalized = []
    for argument in tokens:
        if argument in value_flags:
            value = next(tokens, None)
            if value is not None:
                argument = f"{argument}={value}"
        normalized.append(argument)
    selectors.add_argument("--preset", action="append", default=[])
    selectors.add_argument("-C", "--build-config", action="append", default=[])
    settings, remaining = selectors.parse_known_args(normalized)
    preset_args = [f"--preset={name}" for name in settings.preset]
    config_args = [arg for config in settings.build_config for arg in ("-C", config)]
    context_args = [*preset_args, *config_args]
    filter_args = [argument for names, destination in value_options
                   for value in (getattr(settings, destination) or []) for argument in (names[0], value)]
    if settings.union is not None:
        filter_args.append("-U")
        if settings.union is not True:
            filter_args.append(settings.union)
    index_only_selection = ["-U", "1", "-R", ".*", "-E", ".*"] if preset_args else []
    registry_args = [*context_args, *index_only_selection]
    execution_args = [*remaining, *context_args]
    return execution_args, registry_args, context_args, filter_args, settings.rerun_failed


def ctest_filtered_indices(registry, filtered):
    positions = collections.defaultdict(list)
    for index, test in enumerate(registry, 1):
        identity = json.dumps(test, sort_keys=True, separators=(",", ":"))
        positions[identity].append(index)
    counts = collections.Counter(json.dumps(test, sort_keys=True, separators=(",", ":")) for test in filtered)
    indices = set()
    for identity, count in counts.items():
        matches = positions.get(identity, [])
        if count != len(matches):
            raise ValueError("CTest filters cannot be mapped unambiguously to original test indices")
        indices.update(matches)
    return indices


def test_references(root, symbol, graph):
    if not re.fullmatch(r"[a-zA-Z_][a-zA-Z_0-9]*", symbol):
        raise ValueError("expected one C++ identifier")
    result = subprocess.run(["git", "grep", "--no-color", "--no-textconv", "--full-name", "--no-column",
                             "--no-heading", "--no-break", "--no-recurse-submodules", "-n", "-z", "-I",
                             "-F", "-w", "-e", symbol, "--",
                             ":(glob)core/**/tests/**/*.cpp", ":(glob)core/**/tests/**/*.hpp",
                             ":(glob)core/**/tests/**/*.h", ":(glob)core/**/tests/**/*.c"],
                            cwd=root, capture_output=True)
    if result.returncode not in (0, 1) or result.stderr:
        raise ValueError(result.stderr.decode("utf-8", "replace").strip() or f"git grep failed ({result.returncode})")
    lines = collections.defaultdict(list)
    data = result.stdout
    position = 0
    while position < len(data):
        end = data.index(b"\0", position)
        path = data[position:end].decode("utf-8")
        number = data.index(b"\0", end + 1)
        lines[path].append(int(data[end + 1:number]))
        position = data.index(b"\n", number + 1) + 1
    matches = {path: [] for path in lines}
    if graph is not None and lines:
        names = collections.defaultdict(list)
        for name, test in graph["tests"].items():
            if test["target"] is not None:
                names[test["target"]].append(name)
        for target in sorted(names):
            for path in lines.keys() & graph["closures"][target]:
                matches[path].append({"output": target, "tests": sorted(names[target])})
    return {"symbol": symbol, "references": [
        {"path": path, "lines": lines[path], "executables": matches[path] if graph is not None else None,
         "argument_tests": (sorted(name for name, test in graph["tests"].items()
                                    if path in test.get("arguments", [])) if graph is not None else None)}
        for path in sorted(lines)],
        "limits": "Text matches in tracked core/**/tests/**/*.{c,cpp,h,hpp} include comments and strings. "
                  "Saved executable inputs do not establish execution or behavioral coverage."}


def write_output(text):
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        except (AttributeError, OSError, ValueError):
            pass
        finally:
            os.close(devnull)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Select the tests whose build inputs a change touches")
    sub = parser.add_subparsers(dest="command", required=True)
    d = sub.add_parser("dump", help="write the test graph of a built tree")
    d.add_argument("build")
    d.add_argument("graph")
    s = sub.add_parser("select", help="write a ninja file and a ctest selection for a configured tree")
    s.add_argument("build")
    s.add_argument("graph")
    s.add_argument("changed", help="file with newline-separated or Git -z NUL-separated changed paths")
    e = sub.add_parser("explain", help="show direct file matches, transitive test additions and build outputs offline; CTest may add fixtures")
    e.add_argument("graph", type=Path)
    e.add_argument("changed", type=Path, help="file with newline-separated or Git -z NUL-separated changed paths")
    t = sub.add_parser("targets", help="print the build outputs that the tests matching a ctest regular expression, and the fixtures ctest adds to them, run")
    t.add_argument("build")
    t.add_argument("regex", help="ctest -R regular expression")
    r = sub.add_parser("references", help="find C++ test references and optional saved graph candidates",
                       description="Find an identifier in tracked C++ tests without building or running them.")
    r.add_argument("symbol", help="one identifier, for example sceAudioInGetGain")
    r.add_argument("--graph", type=Path, help="saved dump from the corresponding source revision and configuration")
    c = sub.add_parser("ctest", help="run ctest on a tree, limited to the selected tests if select wrote any")
    c.add_argument("build")
    c.add_argument("arguments", nargs=argparse.REMAINDER, help="ctest arguments")
    args = parser.parse_args(argv)
    if args.command == "references":
        try:
            graph = load_graph(args.graph) if args.graph is not None else None
            report = test_references(Path(__file__).resolve().parents[1], args.symbol, graph)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        write_output(json.dumps(report, indent=2, sort_keys=True) + "\n")
        return 0
    if args.command == "ctest":
        selected = Path(args.build, "select.tests")
        try:
            cache = read_cmake_cache(args.build)
        except (OSError, UnicodeDecodeError):
            cache = {}
        command = [ctest_program(cache), "--test-dir", args.build]
        try:
            selection = read_test_selection(selected)
        except FileNotFoundError:
            selection = None
        except (OSError, ValueError, RecursionError) as error:
            parser.error(f"{selected}: {error}. Run select again to regenerate the test selection")
        if not shutil.which(command[0]):
            parser.error(f"ctest not found: {command[0]}")
        if selection is None:
            return subprocess.run([*command, "--no-tests=error", *args.arguments]).returncode
        execution_args, registry_args, context_args, filter_args, rerun_failed = ctest_arguments(args.arguments)
        selected_indices = sorted(selection, key=int)
        indices = CTEST_INDEX_PREFIX + ",".join(selected_indices)
        with ctest_index_file(indices) as index_file:
            if selection:
                try:
                    listing = validate_ctest_listing(ctest_listing(command, "-I", index_file))
                    names = [test["name"] for test in listing["tests"]]
                    if collections.Counter(names) != collections.Counter(selection.values()):
                        parser.error(f"{selected}: CTest registration changed. Run select again and rebuild the selected targets")
                    expected = [selection[index] for index in sorted(selection, key=int)]
                    if registry_args:
                        identity = validate_ctest_listing(
                            ctest_listing(command, *registry_args, "-FA", ".*", "-I", index_file))
                        if [test["name"] for test in identity["tests"]] != expected:
                            parser.error(f"{selected}: CTest preset or configuration changes the saved test registration")
                    else:
                        identity = validate_ctest_listing(ctest_listing(command, "-FA", ".*", "-I", index_file))
                        if [test["name"] for test in identity["tests"]] != expected:
                            parser.error(f"{selected}: CTest registration changed. Run select again and rebuild the selected targets")
                    registry = validate_ctest_listing(ctest_listing(command, *registry_args))
                    filtered_args = registry_args if rerun_failed else [*context_args, *filter_args]
                    filtered = validate_ctest_listing(ctest_listing(command, *filtered_args))
                    filtered_indices = ctest_filtered_indices(registry["tests"], filtered["tests"])
                    selected_indices = [int(index) for index in sorted(selection, key=int)
                                        if int(index) in filtered_indices]
                    if rerun_failed:
                        failed_indices = ctest_failed_indices(command)
                        selected_indices = [index for index in selected_indices if str(index) in failed_indices]
                except subprocess.CalledProcessError as error:
                    parser.error(error.stderr.strip() or str(error))
                except (ValueError, RecursionError) as error:
                    parser.error(f"could not read the CTest test listing: {error}")
            Path(index_file).write_text(CTEST_INDEX_PREFIX + ",".join(map(str, selected_indices)) + "\n",
                                        encoding="utf-8")
            if selected_indices:
                execution_args.append("--no-tests=error")
            if any(argument.startswith("--preset=") for argument in context_args):
                execution_args.extend(("-U", "-R", ".*", "-E", ".*"))
            return subprocess.run([*command, *execution_args, "-I", index_file]).returncode
    if args.command == "explain":
        try:
            graph = load_graph(args.graph)
            changed = changed_paths(args.changed)
            reasons = {}
            details = {}
            picked, full = select(graph, changed, reasons, details)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        write_output(json.dumps({**selection_details(graph, changed, picked),
                                 "tests": sorted(picked) if picked is not None else None,
                                 "full_run_paths": full, "reasons": {name: sorted(set(why)) for name, why in reasons.items()},
                                 **details},
                                indent=2, sort_keys=True) + "\n")
        return 0
    try:
        build = Build(args.build)
    except (OSError, KeyError, ValueError) as error:
        parser.error(f"{args.build}: not a configured CMake build directory ({error})")
    if args.command == "targets":
        try:
            _, listed = build.tests("-R", args.regex)
        except json.JSONDecodeError as error:
            marker = "RegularExpression::compile():"
            _, found, tail = error.doc.partition(marker)
            diagnostic = marker + tail.partition("\n")[0] if found else str(error)
            parser.error(f"ctest -R {args.regex}: {diagnostic}")
        if not listed:
            parser.error(f"no test matches {args.regex}")
        wanted = {build.target(test) for test in listed}
        wanted.update(build.output(path) for test in listed for path in paths(test.get("command") or []))
        wanted.discard(None)
        for target in build.outputs(sorted(wanted)):
            print(target)
        return 0
    if args.command == "dump":
        dump(build, args.graph)
        return 0
    for name in ("select.ninja", "select.tests"):
        Path(build.path, name).unlink(missing_ok=True)
    if not os.path.exists(args.graph):
        print("full run: no test graph")
        return 0
    try:
        graph = load_graph(args.graph)
        changed = changed_paths(args.changed)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    picked, full = select(graph, changed)
    if picked is None:
        print(f"full run: {', '.join(full[:5])}")
        return 0
    run, targets, total = plan(build, graph, picked)
    Path(build.path, "select.ninja").write_text("include build.ninja\nbuild selected: phony "
                                                + " ".join(escape(t) for t in targets) + "\n", encoding=build.encoding)
    Path(build.path, "select.tests").write_text(json.dumps(run) + "\n", encoding="utf-8")
    print(f"selected {len(run)}/{total} tests, {len(targets)} build targets")
    return 0


if __name__ == "__main__":
    sys.exit(main())
