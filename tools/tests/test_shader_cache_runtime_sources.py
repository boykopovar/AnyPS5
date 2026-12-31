from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import select_tests


EXPLICIT_ARGS = (
    len(sys.argv) >= 3
    and __name__ == "__main__"
    and Path(sys.argv[1]).is_dir()
)
if EXPLICIT_ARGS:
    SOURCE = Path(sys.argv.pop(1))
    CMAKE = sys.argv.pop(1)
else:
    SOURCE = Path(__file__).resolve().parents[2] / 'core/shader/recompiler'
    CMAKE = shutil.which('cmake') or 'cmake'


class Fixture:
    def __init__(self, root, spirv_tools=False):
        self.root = root
        self.recompiler = root / 'core/shader/recompiler'
        self.build = root / 'build'
        self.calls = 0
        for directory, directories, files in os.walk(SOURCE, followlinks=False):
            for path in (Path(directory), *(Path(directory) / name for name in directories + files)):
                if path.is_symlink() or getattr(path.lstat(), 'st_file_attributes', 0) & 0x400:
                    raise AssertionError('The source fixture contains a reparse point')
        shutil.copytree(SOURCE, self.recompiler)
        header = root / 'core/libs/prx/libc/include/HostThreadLocal.hpp'
        header.parent.mkdir(parents=True)
        header.write_text('struct FixtureThreadLocal {};\n', encoding='utf-8')
        slot = root / 'core/libs/prx/libc/include/HostThreadSlot.hpp'
        slot.write_text('struct FixtureThreadSlot {};\n', encoding='utf-8')
        (header.parent / 'HostThread.hpp').write_text('struct FixtureHostThread {};\n', encoding='utf-8')
        shared = root / 'core/libs/prx/libc/include/general/AtomicSharedPtr.hpp'
        shared.parent.mkdir(parents=True)
        shared.write_text('struct FixtureAtomicSharedPtr {};\n', encoding='utf-8')
        remove_tree = root / 'core/libs/prx/libc/include/RemoveTree.hpp'
        remove_tree.parent.mkdir(parents=True, exist_ok=True)
        remove_tree.write_text('struct FixtureRemoveTree {};\n', encoding='utf-8')
        self.guard = root / 'driver.cpp'
        self.guard.write_text('int fixture_driver;\n', encoding='utf-8')
        compiler = root / ('compiler.cmd' if os.name == 'nt' else 'compiler')
        self.compiler = compiler
        if os.name == 'nt':
            compiler.write_text('@echo off\nif "%*"=="-print-sysroot" exit /b 0\nif "%*"=="--version" exit /b 0\nif "%*"=="-v --help" exit /b 0\nif "%*"=="-Wl,--help" exit /b 0\nif "%*"=="-Wl,--version" exit /b 0\n>>"%~dp0compiler-invoked" echo %*\nexit /b 99\n', encoding='utf-8')
        else:
            compiler.write_text('#!/bin/sh\nif [ "$#" -eq 1 ]; then case "$1" in -print-sysroot|--version|-Wl,--help|-Wl,--version) exit 0;; esac; fi\nif [ "$#" -eq 2 ] && [ "$1" = "-v" ] && [ "$2" = "--help" ]; then exit 0; fi\nprintf "%s\\n" "$*" >> "$(dirname "$0")/compiler-invoked"\nexit 99\n', encoding='utf-8')
            compiler.chmod(0o755)
        mode = 'ON' if spirv_tools else 'OFF'
        (root / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.20)
set(CMAKE_CXX_COMPILER "{compiler.as_posix()}")
set(CMAKE_CXX_COMPILER_ID GNU)
set(CMAKE_CXX_COMPILER_VERSION 15.2.0)
set(CMAKE_CXX_COMPILER_ID_RUN TRUE)
set(CMAKE_CXX_COMPILER_FORCED TRUE)
set(CMAKE_CXX_COMPILER_WORKS TRUE)
set(CMAKE_CXX_ABI_COMPILED TRUE)
set(CMAKE_CXX_STANDARD_COMPUTED_DEFAULT 17)
set(CMAKE_CXX_EXTENSIONS_COMPUTED_DEFAULT ON)
set(CMAKE_CXX_COMPILE_FEATURES cxx_std_20)
project(ShaderCacheSourceFixture LANGUAGES CXX)
set(ANYPS5_ENABLE_SPIRV_TOOLS {mode})
set(ANYPS5_USE_SYSTEM_DEPS ON)
set(ANYPS5_SYSTEM_DEPS_STAMP fixture)
add_library(fixture_runtime INTERFACE)
add_library(glslang INTERFACE)
add_library(SPIRV INTERFACE)
add_library(SPIRV-Tools-opt INTERFACE)
add_library(SPIRV-Tools-static INTERFACE)
include("${{CMAKE_CURRENT_SOURCE_DIR}}/core/shader/recompiler/CMakeLists.txt")
add_shader_recompiler(shader_recompiler_probe fixture_runtime GUARD_SOURCES "${{CMAKE_CURRENT_SOURCE_DIR}}/driver.cpp")
get_target_property(runtimeSources shader_recompiler_probe SOURCES)
list(JOIN runtimeSources "\\n" runtimeSources)
file(GENERATE OUTPUT "${{CMAKE_CURRENT_BINARY_DIR}}/runtime-sources-$<CONFIG>.txt" CONTENT "${{runtimeSources}}\\n")
''', encoding='utf-8')
        self.configure()

    def cmake_configure(self, build, generator, *options):
        result = subprocess.run([CMAKE, '-S', str(self.root), '-B', str(build), '-G', generator, *options],
                                capture_output=True, encoding='utf-8', errors='replace', timeout=120)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        if (self.root / 'compiler-invoked').exists():
            raise AssertionError('The generator fixture invoked a compiler: ' + (self.root / 'compiler-invoked').read_text(encoding='utf-8'))

    def configure(self, flags='', *options):
        self.cmake_configure(self.build, 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_CXX_FLAGS={flags}', *options)
        self.generated = self.build / 'shader_recompiler_probe_generated'
        self.listing = self.generated / 'sources.txt'
        ninja = (self.build / 'build.ninja').read_text(encoding=select_tests.Build(self.build).encoding)
        command = next(line for line in ninja.splitlines() if line.startswith('  COMMAND = ') and 'ShaderCacheVersion.cmake' in line and '-DEXTRA=' in line)
        self.extra = re.search(r'"-DEXTRA=([^"]*)"', command).group(1)
        self.compiled = []
        for line in ninja.splitlines():
            match = re.match(r'build .*: CXX_COMPILER__shader_recompiler_probe_[^ ]+ (.*?) \|\|', line)
            if match:
                self.compiled.append(Path(match.group(1).replace('$:', ':').replace('$ ', ' ')))

    def version(self, success=True, trace=False):
        self.calls += 1
        output = self.build / f'probe-version-{self.calls}.cpp'
        traced = self.build / f'probe-version-{self.calls}.trace'
        tracing = ['--trace-expand', f'--trace-redirect={traced}'] if trace else []
        result = subprocess.run([CMAKE, *tracing, f'-DROOT={self.root.as_posix()}',
                                 f'-DRECOMPILER_DIR={self.recompiler.as_posix()}',
                                 f'-DLIST_FILE={self.listing.as_posix()}', f'-DOUTPUT={output.as_posix()}',
                                 f'-DEXTRA={self.extra}', '-P', str(self.recompiler / 'ShaderCacheVersion.cmake')],
                                capture_output=True, encoding='utf-8', errors='replace', timeout=60)
        if not success:
            if result.returncode == 0 or output.exists():
                raise AssertionError('The generator accepted an unkeyed dependency')
            return result.stdout + result.stderr
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        text = output.read_text(encoding='utf-8')
        versions = (re.search(r'FinalStepVersion = 0x([0-9a-f]+)ull', text).group(1), re.search(r'FrontVersion = 0x([0-9a-f]+)ull', text).group(1))
        if not trace:
            return versions
        digests = {}
        for manifest, relative, digest in re.findall(r'string\(APPEND (manifest|finalManifest) (\S+) ([0-9a-f]{64})', traced.read_text(encoding='utf-8', errors='replace')):
            digests[self.root / relative] = (manifest == 'finalManifest', digest)
        traced.unlink()
        return versions, digests

    def sources(self, section='sources'):
        return {Path(line.split(' ', 1)[1]) for line in self.listing.read_text(encoding='utf-8').splitlines() if line.startswith(section + ' ')}


@unittest.skipUnless(EXPLICIT_ARGS or (shutil.which('ninja') and shutil.which(CMAKE) and SOURCE.is_dir()), 'ninja, cmake, and shader recompiler source required')
class ShaderCacheRuntimeSourceTests(unittest.TestCase):
    def fixture(self, spirv_tools=False):
        temporary = tempfile.TemporaryDirectory(prefix='shader_cache_sources_')
        self.addCleanup(temporary.cleanup)
        return Fixture(Path(temporary.name), spirv_tools)

    def test_driver_edit_checks_guard_without_regenerating_version(self):
        fixture = self.fixture()
        output = fixture.generated / 'ShaderCacheVersion.cpp'
        command = [CMAKE, '--build', str(fixture.build), '--target',
                   output.relative_to(fixture.build).as_posix(), 'shader_recompiler_probe_cache_guard']
        subprocess.run(command, check=True, capture_output=True, timeout=60)
        stamp = fixture.generated / 'guard.stamp'
        self.assertTrue(stamp.is_file())
        fixture.version()
        self.assertEqual(output.read_bytes(), (fixture.build / 'probe-version-1.cpp').read_bytes())
        fixture.guard.write_text('ShaderRecompiler::UnreviewedFixtureCall();\n', encoding='utf-8')
        result = subprocess.run([CMAKE, '--build', str(fixture.build), '--target', 'shader_recompiler_probe'],
                                capture_output=True, text=True, timeout=60)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('has not been reviewed', result.stdout + result.stderr)
        self.assertFalse((fixture.root / 'compiler-invoked').exists())
        self.assertNotIn('Hashing the shader recompiler sources', result.stdout)
        fixture.guard.write_text('int fixed;\n', encoding='utf-8')
        subprocess.run(command, check=True, capture_output=True, timeout=60)

    def test_compiler_metadata_queries_and_compilation_guard(self):
        fixture = self.fixture()
        allowed = [('-print-sysroot',), ('--version',), ('-v', '--help'), ('-Wl,--help',), ('-Wl,--version',)]
        rejected = [('-v', '--help', 'fixture.cpp'), ('-v', '--help', '-c', 'fixture.cpp'),
                    ('--help', '-v'), ('-v',), ('--help',), ('-c', 'fixture.cpp'),
                    ('fixture.cpp', '-o', 'fixture.exe'), ('--version', 'fixture.cpp'),
                    ('-print-sysroot', 'fixture.cpp'), ('-Wl,--help', 'fixture.cpp'), ('-Wl,--version', '-c', 'fixture.cpp')]
        script = fixture.root / 'metadata.cmake'
        lines = ['cmake_minimum_required(VERSION 3.20)',
                 f'set(CMAKE_CXX_COMPILER "{fixture.compiler.as_posix()}")',
                 'include(Platform/Apple-GNU)',
                 'cmake_gnu_set_sysroot_flag(CXX)',
                 'cmake_gnu_set_osx_deployment_target_flag(CXX)']
        for args in allowed:
            arguments = ' '.join(f'"{arg}"' for arg in args)
            lines += [f'execute_process(COMMAND "${{CMAKE_CXX_COMPILER}}" {arguments} RESULT_VARIABLE result)',
                      'if(NOT result EQUAL 0)', 'message(FATAL_ERROR "Metadata query was rejected")', 'endif()']
        marker = fixture.root / 'compiler-invoked'
        lines += [f'if(EXISTS "{marker.as_posix()}")',
                  'message(FATAL_ERROR "Compiler metadata reached the compilation guard")', 'endif()']
        for args in rejected:
            arguments = ' '.join(f'"{arg}"' for arg in args)
            lines += [f'execute_process(COMMAND "${{CMAKE_CXX_COMPILER}}" {arguments} RESULT_VARIABLE result)',
                      'if(NOT result EQUAL 99)', 'message(FATAL_ERROR "Unexpected compiler arguments were accepted")', 'endif()']
        script.write_text('\n'.join(lines) + '\n', encoding='utf-8')
        result = subprocess.run([CMAKE, '-P', str(script)], capture_output=True,
                                encoding='utf-8', errors='replace', timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(len(marker.read_text(encoding='utf-8').splitlines()), len(rejected))


    def assertRuntimeSourceGraph(self, fixture, enabled):
        generated = {fixture.generated / 'ShaderCacheVersion.cpp', fixture.generated / 'RequestFieldTable.cpp'}
        selected = {Path(line) for line in (fixture.build / 'runtime-sources-Release.txt').read_text(encoding='utf-8').splitlines()}
        self.assertEqual(set(fixture.compiled), selected)
        self.assertTrue(generated.isdisjoint(fixture.sources()))
        self.assertEqual({path for path in fixture.sources() if path.suffix in ('.cpp', '.cc', '.cxx')}, selected - generated)
        self.assertIn(fixture.recompiler / 'tests/DummyShaders.cpp', fixture.sources())
        self.assertEqual(fixture.recompiler / 'SpirvBackend/src/SpirvOptimizer.cpp' in fixture.sources(), enabled)

    def assertEditsChangeVersion(self, fixture, edits):
        previous = fixture.version()
        for name, final in edits:
            with self.subTest(edit=name):
                path = fixture.recompiler / name
                before = path.read_bytes()
                path.write_bytes(before + b'\n')
                try:
                    changed = fixture.version()
                    self.assertEqual((changed[0] != previous[0], changed[1] != previous[1]), (final, not final), name)
                finally:
                    path.write_bytes(before)
        self.assertEqual(fixture.version(), previous)
        return previous

    def assertRejected(self, fixture, path, text, message):
        before = path.read_bytes()
        path.write_text(text, encoding='utf-8')
        try:
            self.assertIn(message, fixture.version(False))
        finally:
            path.write_bytes(before)

    def test_version_inputs_without_spirv_tools(self):
        fixture = self.fixture()
        self.assertRuntimeSourceGraph(fixture, False)
        previous = self.assertEditsChangeVersion(fixture, (
            ('Recompiler.cpp', False), ('tests/DummyShaders.cpp', False), ('tests/DummyShaders.hpp', False),
            ('BdaAbi.hpp', False), ('CMakeLists.txt', False), ('ShaderCacheVersion.cmake', True)))
        unhashed = [fixture.recompiler / name for name in ('tests/CacheFileReadTests.cpp', 'tests/RequestSerializerTests.cpp', 'SpirvBackend/src/SpirvOptimizer.cpp')]
        for path in unhashed[:2]:
            self.assertNotIn(path, fixture.sources())
        originals = [path.read_bytes() for path in unhashed]
        for path, before in zip(unhashed, originals):
            path.write_bytes(before + b'\n')
        self.assertEqual(fixture.version(), previous)
        for path, before in zip(unhashed, originals):
            path.write_bytes(before)
        source = fixture.recompiler / 'Recompiler.cpp'
        text = source.read_text(encoding='utf-8')
        with self.subTest(rejected='uncompiled internal include'):
            self.assertRejected(fixture, source, '#include "tests/CacheFileReadTests.cpp"\n' + text, 'does not hash')
        with self.subTest(rejected='unhashed external include'):
            (fixture.root / 'external.hpp').write_text('int external_fixture;\n', encoding='utf-8')
            self.assertRejected(fixture, source, '#include "../../../external.hpp"\n' + text, 'does not hash')
        with self.subTest(rejected='unreviewed driver call'):
            self.assertRejected(fixture, fixture.guard, 'ShaderRecompiler::UnreviewedFixtureCall();\n', 'has not been reviewed')
        (fixture.recompiler / 'tests/NewFixture.cpp').write_text('int new_fixture;\n', encoding='utf-8')
        fixture.configure()
        self.assertEqual(fixture.version(), previous)
        fixture.configure('-DSHADER_CACHE_FIXTURE=1')
        changed = fixture.version()
        self.assertNotEqual(changed[0], previous[0])
        self.assertNotEqual(changed[1], previous[1])

    def test_version_inputs_with_spirv_tools(self):
        fixture = self.fixture(True)
        self.assertRuntimeSourceGraph(fixture, True)
        previous = self.assertEditsChangeVersion(fixture, (
            ('SpirvBackend/src/SpirvOptimizer.cpp', True), ('SpirvBackend/include/SpirvBackend/SpirvOptimizer.hpp', True),
            ('SpirvOptimizer.cmake', True), ('PatchSpirvTools.cmake', True),
            ('ShaderDiskCache.cpp', False), ('CacheKey.hpp', False), ('SpirvBackend/src/SpirvEmitter.cpp', False),
            ('Translation/src/InstructionTranslator.cpp', False)))
        final = fixture.sources('final')
        sources = {path for path in fixture.sources() if path.exists()}
        self.assertTrue(final)
        self.assertLessEqual(final, sources)
        _, hashed = fixture.version(trace=True)
        for path in sorted(sources):
            with self.subTest(hashed=path.relative_to(fixture.root).as_posix()):
                self.assertIn(path, hashed)
                self.assertEqual(hashed[path][0], path in final)
        for path in final:
            path.write_bytes(path.read_bytes() + b'\n')
        changed, finalEdited = fixture.version(trace=True)
        self.assertNotEqual(changed[0], previous[0])
        self.assertEqual(changed[1], previous[1])
        for path in sources - final:
            path.write_bytes(path.read_bytes() + b'\n')
        both, allEdited = fixture.version(trace=True)
        self.assertEqual(both[0], changed[0])
        self.assertNotEqual(both[1], changed[1])
        for path in sorted(sources):
            with self.subTest(edited=path.relative_to(fixture.root).as_posix()):
                self.assertNotEqual(allEdited[path][1], hashed[path][1])
                self.assertEqual(finalEdited[path][1] != hashed[path][1], path in final)

    def test_final_step_dependencies_outside_its_list_are_rejected(self):
        fixture = self.fixture(True)
        source = fixture.recompiler / 'SpirvBackend/src/SpirvOptimizer.cpp'
        header = fixture.recompiler / 'SpirvBackend/include/SpirvBackend/SpirvOptimizer.hpp'
        script = fixture.recompiler / 'SpirvOptimizer.cmake'
        unhashed = fixture.recompiler / 'tests/CacheFileReadTests.cpp'
        self.assertNotIn(unhashed, fixture.sources())
        source.write_text('#include "Recompiler.hpp"\n#include <CacheKey.hpp>\n' + source.read_text(encoding='utf-8'), encoding='utf-8')
        header.write_text(header.read_text(encoding='utf-8').replace('#include <cstdint>', '#include "BdaAbi.hpp"\n#include <BindlessImageAbi.hpp>\n#include <cstdint>'), encoding='utf-8')
        script.write_text(script.read_text(encoding='utf-8') + ''.join([
            'include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Quoted.cmake")\n',
            'include( ${CMAKE_CURRENT_LIST_DIR}/Unquoted.cmake )\n',
            'INCLUDE("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Upper.cmake")\n',
            'Include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Mixed.cmake")\n',
            'include(CheckCXXSourceCompiles)\n',
            'include("${PROJECT_SOURCE_DIR}/cmake/Elsewhere.cmake")\n']), encoding='utf-8')
        fixture.listing.write_text(fixture.listing.read_text(encoding='utf-8') + f'final {unhashed.as_posix()}\n', encoding='utf-8')
        output = fixture.version(False)
        for message in ('is part of the final shader step but includes core/shader/recompiler/Recompiler.hpp',
                        'is part of the final shader step but includes core/shader/recompiler/CacheKey.hpp',
                        'is part of the final shader step but includes core/shader/recompiler/BdaAbi.hpp',
                        'is part of the final shader step but includes core/shader/recompiler/BindlessImageAbi.hpp',
                        'is part of the final shader step but includes Quoted.cmake',
                        'is part of the final shader step but includes Unquoted.cmake',
                        'is part of the final shader step but includes Upper.cmake',
                        'is part of the final shader step but includes Mixed.cmake',
                        'includes CheckCXXSourceCompiles, which the shader disk cache check cannot resolve',
                        'includes ${PROJECT_SOURCE_DIR}/cmake/Elsewhere.cmake, which the shader disk cache check cannot resolve',
                        'is listed as part of the final shader step but is not hashed'):
            with self.subTest(message=message):
                self.assertIn(message, output)

    def test_final_step_nested_script_include_resolves_its_directory(self):
        fixture = self.fixture(True)
        nested = fixture.recompiler / 'optimizer/Nested.cmake'
        nested.parent.mkdir()
        nested.write_text('set(nested_fixture ON)\n', encoding='utf-8')
        script = fixture.recompiler / 'SpirvOptimizer.cmake'
        script.write_text(script.read_text(encoding='utf-8') + 'include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/optimizer/Nested.cmake")\n', encoding='utf-8')
        listing = fixture.listing.read_text(encoding='utf-8')
        self.assertIn('is part of the final shader step but includes optimizer/Nested.cmake', fixture.version(False))
        fixture.listing.write_text(listing + f'sources {nested.as_posix()}\nfinal {nested.as_posix()}\n', encoding='utf-8')
        fixture.version()

    def test_system_package_include_is_accepted(self):
        fixture = self.fixture(True)
        packages = tempfile.TemporaryDirectory(prefix='shader_cache_packages_')
        self.addCleanup(packages.cleanup)
        include = Path(packages.name) / 'include'
        header = include / 'spirv/unified1/spirv.hpp'
        header.parent.mkdir(parents=True)
        header.write_text('namespace spv {}\n', encoding='utf-8')
        fixture.configure('', f'-DANYPS5_SPIRV_HEADERS_INCLUDE_DIR={include.as_posix()}')
        self.assertNotIn(include, fixture.sources('includes'))
        fixture.version()
        (fixture.root / 'external.hpp').write_text('int external_fixture;\n', encoding='utf-8')
        source = fixture.recompiler / 'Recompiler.cpp'
        source.write_text('#include "../../../external.hpp"\n' + source.read_text(encoding='utf-8'), encoding='utf-8')
        self.assertIn('does not hash', fixture.version(False))

    def test_multi_config_builds_separate_versions(self):
        fixture = self.fixture()
        build = fixture.root / 'multi-config'
        debug_flags = '-DCMAKE_CXX_FLAGS_DEBUG="-DSHADER_CACHE_HEADER=<vector>"'
        fixture.cmake_configure(build, 'Ninja Multi-Config', '-DCMAKE_CONFIGURATION_TYPES=Debug;Release',
                                f'{debug_flags} -DSHADER_CACHE_FIXTURE=1',
                                '-DCMAKE_CXX_FLAGS_RELEASE=-DSHADER_CACHE_FIXTURE=2')

        def build_version(configuration):
            sources = (build / f'runtime-sources-{configuration}.txt').read_text(encoding='utf-8').splitlines()
            output = next(Path(source) for source in sources if Path(source).name == 'ShaderCacheVersion.cpp')
            result = subprocess.run([CMAKE, '--build', str(build), '--config', configuration,
                                     '--target', output.relative_to(build).as_posix()],
                                    capture_output=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = output.read_text(encoding='utf-8')
            version = tuple(re.search(rf'{name} = 0x([0-9a-f]+)ull', text).group(1) for name in ('FinalStepVersion', 'FrontVersion'))
            return output, version

        debug_output, debug_version = build_version('Debug')
        release_output, release_version = build_version('Release')
        self.assertNotEqual(debug_version[0], release_version[0])
        self.assertNotEqual(debug_version[1], release_version[1])
        self.assertNotEqual(debug_output, release_output)
        fixture.cmake_configure(build, 'Ninja Multi-Config', f'{debug_flags} -DSHADER_CACHE_FIXTURE=3')
        changed = build_version('Debug')[1]
        self.assertNotEqual(changed[0], debug_version[0])
        self.assertNotEqual(changed[1], debug_version[1])
        self.assertEqual(build_version('Release')[1], release_version)


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def shard_suite(index, count):
    if count <= 0 or index < 0 or index >= count:
        raise ValueError('shard index must be within the shard count')
    tests = sorted(iter_test_cases(unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])), key=lambda test: test.id())
    return unittest.TestSuite(test for position, test in enumerate(tests) if position % count == index)


class ShardTests(unittest.TestCase):
    def test_shards_run_each_case_once(self):
        discovered = sorted(test.id() for test in iter_test_cases(unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])))
        for count in range(1, len(discovered) + 2):
            with self.subTest(count=count):
                sharded = [test.id() for index in range(count) for test in iter_test_cases(shard_suite(index, count))]
                self.assertEqual(sorted(sharded), discovered)

    def test_registered_shard_count_gives_each_case_its_own_shard(self):
        discovered = list(iter_test_cases(unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])))
        registered = re.findall(r'^    def test_', Path(__file__).read_text(encoding='utf-8'), re.M)
        self.assertEqual(len(registered), len(discovered))
        for index in range(len(registered)):
            with self.subTest(index=index):
                self.assertEqual(len(list(iter_test_cases(shard_suite(index, len(registered))))), 1)

    def test_invalid_shard_is_rejected(self):
        for index, count in ((0, 0), (-1, 2), (2, 2)):
            with self.subTest(index=index, count=count), self.assertRaises(ValueError):
                shard_suite(index, count)


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--shard':
        if len(sys.argv) != 3 or '/' not in sys.argv[2]:
            print('usage: test_shader_cache_runtime_sources.py [SOURCE CMAKE] --shard INDEX/COUNT', file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split('/', 1))
            suite = shard_suite(shard_index, shard_count)
        except ValueError as error:
            print(f'invalid shard: {error}', file=sys.stderr)
            raise SystemExit(2)
        raise SystemExit(0 if unittest.TextTestRunner().run(suite).wasSuccessful() else 1)
    unittest.main()
