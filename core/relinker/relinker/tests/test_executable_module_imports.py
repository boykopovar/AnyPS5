import ctypes
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import tempfile

from guest_import_fixtures import dynamic
from test_guest_intel_trampolines import PLAIN_SITE, guest_fixture, main_fixture
from test_guest_module_directories import needed_libraries
from test_macos_executable_exports import exports as macos_exports
from test_macos_output import MachO


PROVIDED = 43
RESOLVED = 'Needed module {} is resolved on the executable (--executable-module {})'
NAMED = ('--executable-module', 'SyntheticMain')
HOST_LIBRARY = 'Needed module {0} resolved on the executable (--executable-module) is also a host library: {1}'


def executable(needed=(), info=0x12, visibility=0, section=1, value=0x4020, tls=False):
    image = main_fixture()
    struct.pack_into('<I', image, 68, 7)
    strings = b'\0relay#A#B\0provide#A#A\0consumer.prx\0'
    owner_offset = 23
    needed_offsets = []
    for name in needed:
        needed_offsets.append(len(strings))
        strings += name.encode() + b'\0'
    image[0x4800:0x4800 + len(strings)] = strings
    struct.pack_into('<IIIIII', image, 0x4840, 1, 3, 1, 0, 2, 0)
    struct.pack_into('<IBBHQQ', image, 0x4898, 1, 0x12, 0, 0, 0, 0)
    struct.pack_into('<IBBHQQ', image, 0x48b0, 11, info, visibility, section, value, 8 if tls else 6)
    struct.pack_into('<QQq', image, 0x4900, 0x4a20, (1 << 32) | 6, 0)
    dynamic(image, 0x4600, 120, [(5, 0x4800), (10, len(strings)), (6, 0x4880), (11, 24),
                                 (4, 0x4840), (7, 0x4900), (8, 24), (9, 24),
                                 (0x6100003f, 72), (1, owner_offset), (0x61000045, (1 << 48) | owner_offset)]
            + [(1, offset) for offset in needed_offsets])
    if tls:
        struct.pack_into('<IIQQQQQQ', image, 176, 7, 4, 0x4f80, 0x4f80, 0x4f80, 8, 64, 16)
    image[0x4000:0x400f] = b'\x48\x83\xec\x08\xff\x15' + struct.pack('<i', 0x4a20 - 0x400a) + b'\x48\x83\xc4\x08\xc3'
    image[0x4020:0x4026] = b'\xb8' + struct.pack('<I', PROVIDED) + b'\xc3'
    return image


def consumer(symbol='provide', info=0x12, needed='SyntheticMain', module='SyntheticMain', relocation=6, qualifier='#A#B', export='relay', also=(), init=False):
    image = guest_fixture(PLAIN_SITE)
    strings = b'\0' + export.encode() + b'#A#A\0' + (symbol + qualifier).encode() + b'\0' + needed.encode() + b'\0'
    needed_offset = len(strings) - len(needed) - 1
    if module != needed:
        strings += module.encode() + b'\0'
    module_offset = len(strings) - len(module) - 1
    also_offsets = []
    for name in also:
        also_offsets.append(len(strings))
        strings += name.encode() + b'\0'
    image[0x800:0x800 + len(strings)] = strings
    struct.pack_into('<IIIIII', image, 0x840, 1, 3, 1, 0, 2, 0)
    struct.pack_into('<IBBHQQ', image, 0x898, 1, 0x12, 0, 1, 0x1000, 15)
    struct.pack_into('<IBBHQQ', image, 0x8b0, 11, info, 0, 0, 0, 0)
    struct.pack_into('<QQq', image, 0x900, 0x2320, (2 << 32) | relocation, 0)
    dynamic(image, 0x600, 176, [(5, 0x2200), (10, len(strings)), (6, 0x2280), (11, 24),
                                (4, 0x2240), (7, 0x2300), (8, 24), (9, 24),
                                (1, needed_offset), (0x61000045, (1 << 48) | module_offset)]
            + [(1, offset) for offset in also_offsets] + ([(12, 0x1010)] if init else []))
    code = b'\x48\x83\xec\x08\xff\x15' + struct.pack('<i', 0x2320 - 0x100a) + b'\x48\x83\xc4\x08\xc3'
    image[0x400:0x400 + len(code)] = code
    return image


def convert(relinker, work, name, system, options=(), guest=None, main=None, extra=None, extra_directory='sce_module', libraries=()):
    case = work / name / system
    (case / 'sce_module').mkdir(parents=True)
    (case / 'sce_module' / 'consumer.prx').write_bytes(consumer() if guest is None else guest)
    (case / extra_directory).mkdir(exist_ok=True)
    for filename, image in (extra or {}).items():
        (case / extra_directory / filename).write_bytes(image)
    for library in libraries:
        (case / 'libs').mkdir(exist_ok=True)
        (case / 'libs' / library).write_bytes(b'')
    source = case / 'input.elf'
    source.write_bytes(main if main is not None else executable(('probe.so',) if system == 'linux' else ()))
    output = case / ('output.exe' if system == 'windows' else 'output.elf')
    flags = {'windows': ['--windows', '--registry'], 'linux': [], 'macos': ['--macos']}[system]
    result = subprocess.run([str(relinker), *flags, *options, str(source), str(output)],
                            capture_output=True, text=True, timeout=20)
    return result, output, case / 'app0' / 'sce_module' / 'consumer.prx.guest.prx'


def windows_library_path(name):
    return ('libs\\' + name + '\0').encode('utf-16le')


def needed_json(output):
    return ''.join(path.read_text() for path in sorted(output.parent.glob('*.needed.json')))


def run_windows(output):
    return subprocess.run([str(output)], capture_output=True, text=True, timeout=20)


def native_linux():
    return sys.platform == 'linux' and platform.machine() == 'x86_64'


def run_linux(work, output):
    probe = work / 'probe.so'
    if not probe.exists():
        source = work / 'probe.c'
        source.write_text(
            '#define _GNU_SOURCE\n#include <dlfcn.h>\n#include <unistd.h>\n'
            'void check(void) {\n'
            '    int (*function)(void) = dlsym(RTLD_DEFAULT, "relay#guest");\n'
            '    _exit(function ? function() : 1);\n'
            '}\n')
        subprocess.run([os.environ.get('CC', 'cc'), '-shared', '-fPIC', str(source), '-o', str(probe), '-ldl', '-Wl,-init,check'], check=True)
    (output.parent / 'libs').mkdir(exist_ok=True)
    shutil.copyfile(probe, output.parent / 'libs' / 'probe.so')
    output.chmod(0o755)
    return subprocess.run([str(output)], capture_output=True, text=True, timeout=20)


def uleb(data, position):
    value = shift = 0
    while True:
        byte = data[position]
        position += 1
        value |= (byte & 0x7f) << shift
        shift += 7
        if not byte & 0x80:
            return value, position


def bind_dylibs(data):
    offset, size = MachO(data).dyld_info[2:4]
    stream = data[offset:offset + size]
    dylibs = {}
    dylib = None
    position = 0
    while position < len(stream):
        opcode = stream[position]
        position += 1
        kind, immediate = opcode & 0xf0, opcode & 0x0f
        if kind == 0x00:
            break
        if kind in (0x10, 0x30):
            dylib = (kind, immediate)
        elif kind == 0x20:
            value, position = uleb(stream, position)
            dylib = (kind, value)
        elif kind == 0x40:
            end = stream.index(0, position)
            dylibs[stream[position:end].decode()] = dylib
            position = end + 1
        elif kind in (0x60, 0x70, 0x80, 0xa0):
            _, position = uleb(stream, position)
        elif kind == 0xc0:
            _, position = uleb(stream, position)
            _, position = uleb(stream, position)
    return dylibs


def main_for(system, **attributes):
    return executable(('probe.so',) if system == 'linux' else (), **attributes)


def check_resolved(relinker, work):
    for label, guest, options, needed, option, attributes in (
            ('plain', consumer(), NAMED, 'SyntheticMain', 'SyntheticMain', {}),
            ('option-suffix', consumer(), ('--executable-module', 'SyntheticMain.prx'), 'SyntheticMain', 'SyntheticMain.prx', {}),
            ('needed-suffix', consumer(needed='SyntheticMain.sprx'), NAMED, 'SyntheticMain.sprx', 'SyntheticMain', {}),
            ('two-options', consumer(), NAMED + ('--executable-module', 'SyntheticMain.prx'), 'SyntheticMain', 'SyntheticMain', {}),
            ('untyped-import', consumer(info=0x10), NAMED, 'SyntheticMain', 'SyntheticMain', {}),
            ('untyped-export', consumer(), NAMED, 'SyntheticMain', 'SyntheticMain', {'info': 0x10}),
            ('protected-export', consumer(), NAMED, 'SyntheticMain', 'SyntheticMain', {'visibility': 3})):
        for system in ('windows', 'linux', 'macos'):
            result, output, module = convert(relinker, work, 'resolved-' + label, system, options, guest, main_for(system, **attributes))
            assert result.returncode == 0, (label, system, result.stdout, result.stderr)
            assert result.stdout.count('is resolved on the executable') == 1, (label, system, result.stdout)
            assert RESOLVED.format(needed, option) in result.stdout, (label, system, result.stdout)
            assert 'Warning' not in result.stdout + result.stderr, (label, system, result.stdout, result.stderr)
            data = module.read_bytes()
            if system == 'windows':
                assert 'SyntheticMain'.encode('utf-16le') not in output.read_bytes(), label
                assert 'SyntheticMain' not in needed_json(output), (label, needed_json(output))
                if os.name == 'nt':
                    run = run_windows(output)
                    assert run.returncode == PROVIDED, (label, run.returncode, run.stdout, run.stderr)
            elif system == 'linux':
                assert not any('SyntheticMain' in name for name in needed_libraries(data)), (label, needed_libraries(data))
                assert not any('SyntheticMain' in name for name in needed_libraries(output.read_bytes())), label
                if native_linux():
                    run = run_linux(work, output)
                    assert run.returncode == PROVIDED, (label, run.returncode, run.stdout, run.stderr)
            else:
                assert not any('SyntheticMain' in name for name in MachO(data).dylibs), (label, MachO(data).dylibs)
                assert not any('SyntheticMain' in name for name in MachO(output.read_bytes()).dylibs), label
                assert bind_dylibs(data).get('_provide') == (0x30, 0x0e), (label, bind_dylibs(data))
                assert '_provide' in macos_exports(output.read_bytes()), label
    for system in ('windows', 'linux', 'macos'):
        result, output, module = convert(relinker, work, 'two-spellings', system, NAMED, consumer(needed='SyntheticMain.prx'), main_for(system),
                                         {'second.prx': consumer(needed='SyntheticMain.sprx', export='other')})
        assert result.returncode == 0, (system, result.stdout, result.stderr)
        assert result.stdout.count('is resolved on the executable') == 2, (system, result.stdout)
        if system == 'windows' and os.name == 'nt':
            run = run_windows(output)
            assert run.returncode == PROVIDED, (run.returncode, run.stdout, run.stderr)
        if system == 'linux' and native_linux():
            run = run_linux(work, output)
            assert run.returncode == PROVIDED, (run.returncode, run.stdout, run.stderr)
    for system in ('windows', 'linux', 'macos'):
        result, output, module = convert(relinker, work, 'absolute-export', system, NAMED, consumer(info=0x10),
                                         main_for(system, info=0x10, section=0xfff1, value=PROVIDED))
        if system == 'windows':
            assert result.returncode == 2 and 'The executable does not export provide, which ' in result.stderr, (result.stdout, result.stderr)
        else:
            assert result.returncode == 0, (system, result.stdout, result.stderr)


def check_unnamed(relinker, work):
    for label, options in (('unnamed', ()), ('misspelled', ('--executable-module', 'SyntheticMian'))):
        for system in ('windows', 'linux', 'macos'):
            result, output, module = convert(relinker, work, label, system, options)
            assert result.returncode == 0, (label, system, result.stdout, result.stderr)
            assert 'is resolved on the executable' not in result.stdout, (label, system, result.stdout)
            warned = 'Warning: --executable-module SyntheticMian matches no needed module' in result.stdout
            assert warned == (label == 'misspelled'), (label, system, result.stdout)
            data = module.read_bytes()
            if system == 'windows':
                assert windows_library_path('SyntheticMain') in output.read_bytes(), label
                assert 'SyntheticMain' in needed_json(output), label
                if os.name == 'nt':
                    run = run_windows(output)
                    assert run.returncode != 0 and 'Failed to load module: ' in run.stderr and 'SyntheticMain' in run.stderr, \
                        (label, run.returncode, run.stdout, run.stderr)
            elif system == 'linux':
                assert 'SyntheticMain' in needed_libraries(data), (label, needed_libraries(data))
                if native_linux():
                    run = run_linux(work, output)
                    assert run.returncode != 0 and 'SyntheticMain: cannot open shared object file' in run.stderr, \
                        (label, run.returncode, run.stdout, run.stderr)
            else:
                assert '@rpath/SyntheticMain' in MachO(data).dylibs, (label, MachO(data).dylibs)
    for system in ('windows', 'linux', 'macos'):
        result, output, module = convert(relinker, work, 'all-excluded', system, NAMED + ('--exclude-sce-module', 'consumer.prx'))
        assert result.returncode == 0 and not module.exists(), (system, result.stdout, result.stderr)
        assert 'Warning: --executable-module SyntheticMain matches no needed module' in result.stdout, (system, result.stdout)


def check_rejected(relinker, work):
    for label, guest, main, options, extra, expected in (
            ('missing', consumer('absent'), None, NAMED, None,
             'The executable does not export absent, which '),
            ('hidden', consumer(), executable(visibility=2), NAMED, None,
             'The executable does not export provide, which '),
            ('tls-import', consumer(info=0x16, relocation=16), None, NAMED, None,
             'Unsupported TLS import from the executable: provide, which '),
            ('tls-export', consumer(), executable(info=0x16, value=0, tls=True), NAMED, None,
             'Unsupported TLS import from the executable: provide, which '),
            ('type', consumer(), executable(info=0x11), NAMED, None,
             'Guest import/export type mismatch: provide, which '),
            ('bundled', consumer(needed='helper.prx', module='helper'), None, ('--executable-module', 'helper'),
             {'helper.prx': guest_fixture(PLAIN_SITE)}, '--executable-module helper names a bundled module: helper.prx'),
            ('executable-needs', consumer(), executable(('SyntheticMain',)), NAMED, None,
             '--executable-module SyntheticMain names a library the executable needs: SyntheticMain'),
            ('executable-needs-suffix', consumer(), executable(('SyntheticMain.prx',)), NAMED, None,
             '--executable-module SyntheticMain names a library the executable needs: SyntheticMain.prx')):
        for system in ('windows', 'linux', 'macos'):
            result, output, module = convert(relinker, work, 'rejected-' + label, system, options, guest, main, extra)
            assert result.returncode == 2 and expected in result.stderr, (label, system, result.returncode, result.stdout, result.stderr)
            assert not output.exists() and not module.exists(), (label, system)
    for system in ('windows', 'linux', 'macos'):
        result, output, module = convert(relinker, work, 'weak-absent', system, NAMED, consumer('absent', 0x22))
        assert result.returncode == 0, (system, result.stdout, result.stderr)
        assert output.exists() and module.exists(), system
    for system in ('windows', 'linux', 'macos'):
        result, output, module = convert(relinker, work, 'host-slot', system, ('--executable-module', 'libc'),
                                         consumer(needed='libc.prx', module='libc'), executable(('libkernel.prx',)))
        if system == 'linux':
            assert result.returncode == 0, (system, result.stdout, result.stderr)
            assert not any(name.endswith('libc.prx') for name in needed_libraries(module.read_bytes())), needed_libraries(module.read_bytes())
            assert 'libc.prx' not in needed_libraries(output.read_bytes()), needed_libraries(output.read_bytes())
        else:
            assert result.returncode == 2 and HOST_LIBRARY.format('libc.prx', 'libc.prx') in result.stderr, (system, result.returncode, result.stdout, result.stderr)
            assert not output.exists(), system
    kernel = ('--executable-module', 'libkernel')
    for label, options, guest, extra, directory, libraries, main, library, rejected in (
            ('init', kernel, consumer(needed='libkernel.prx', module='libkernel', init=True), None, 'sce_module', (), None,
             ('libkernel.prx',) * 2, ('linux', 'macos')),
            ('deferred-init', kernel + ('--module-dir', 'plugins'), None,
             {'later.prx': consumer(needed='libkernel.prx', module='libkernel', export='later', init=True)}, 'plugins', (), None,
             ('libkernel.prx',) * 2, ('linux', 'macos')),
            ('other-init', kernel, consumer(needed='libkernel.prx', module='libkernel'),
             {'other.prx': consumer(needed='libSceOther.prx', module='libSceOther', export='other', init=True)}, 'sce_module', (), None,
             ('libkernel.prx',) * 2, ('linux', 'macos')),
            ('libc-internal', ('--executable-module', 'libc'), consumer(needed='libc.prx', module='libc', also=('libSceLibcInternal.prx',)), None, 'sce_module', (), None,
             ('libc.prx',) * 2, ('windows', 'linux', 'macos')),
            ('kernel-sys', ('--executable-module', 'libkernel_sys'), consumer(needed='libkernel_sys.prx', module='libkernel_sys'), None, 'sce_module',
             ('libkernel_sys.prx',), executable(('libkernel.prx',)), ('libkernel_sys.prx',) * 2, ('windows', 'linux', 'macos')),
            ('other-deferred-init', kernel + ('--module-dir', 'plugins'), consumer(needed='libkernel.prx', module='libkernel'),
             {'later.prx': consumer(needed='libSceOther.prx', module='libSceOther', export='later', init=True)}, 'plugins', (), None,
             ('libkernel.prx',) * 2, ('linux', 'macos')),
            ('alias', ('--executable-module', 'libSceSsl2', '--module-dir', 'plugins'), None,
             {'later.prx': consumer(needed='libSceSsl2.prx', module='libSceSsl2', export='later', also=('libSceSsl.prx',))}, 'plugins', (), None,
             ('libSceSsl2.prx', 'libSceSsl.prx'), ('windows', 'linux', 'macos'))):
        for system in ('windows', 'linux', 'macos'):
            result, output, module = convert(relinker, work, 'added-' + label, system, options, guest, main, extra, directory, libraries)
            if system in rejected:
                assert result.returncode == 2 and HOST_LIBRARY.format(*library) in result.stderr, (label, system, result.returncode, result.stdout, result.stderr)
                assert not output.exists() and not module.exists(), (label, system)
            else:
                assert result.returncode == 0 and module.exists(), (label, system, result.stdout, result.stderr)
    result, output, module = convert(relinker, work, 'unscoped', 'windows', NAMED, consumer(qualifier=''))
    assert result.returncode == 0, (result.stdout, result.stderr)
    if os.name == 'nt':
        run = run_windows(output)
        assert run.returncode != 0 and 'FAIL: unresolved ELF import provide\n' in run.stderr, (run.returncode, run.stdout, run.stderr)


def main():
    if os.name == 'nt':
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    relinker = Path(sys.argv[1]).resolve()
    check = {'resolved': check_resolved, 'unnamed': check_unnamed, 'rejected': check_rejected}[sys.argv[2]]
    with tempfile.TemporaryDirectory(prefix='anyps5-executable-module-') as directory:
        check(relinker, Path(directory))
    print('Executable module imports: ' + sys.argv[2] + ' cases passed')


if __name__ == '__main__':
    main()
