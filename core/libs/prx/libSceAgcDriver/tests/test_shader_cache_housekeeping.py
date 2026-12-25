import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def native(path):
    return Path('\\\\?\\' + str(path)) if os.name == 'nt' else path


def snapshot(directory):
    return {str(path.relative_to(directory)): None if path.is_dir() else path.read_bytes()
            for path in directory.rglob('*')}


def main():
    executable = str(Path(sys.argv[1]).resolve())
    mode = sys.argv[2]
    assert mode in ('plain', 'plain-long', 'plain-no-prune', 'plain-cap', 'plain-seed', 'extended', 'extended-long', 'device', 'device-long')
    if mode == 'plain-cap':
        return cap_scenario(executable)
    if mode == 'plain-seed':
        return seed_scenario(executable)
    assert os.name == 'nt' or mode.startswith('plain')
    no_prune = mode == 'plain-no-prune'
    sandbox = Path(tempfile.mkdtemp(prefix='aps5-housekeeping-')).resolve()
    temporary = Path(tempfile.gettempdir()).resolve()
    try:
        outside = sandbox / 'outside'
        outside.mkdir()
        environment = dict(os.environ, ANYPS5_NO_SHADER_CACHE='0',
                           ANYPS5_SHADER_CACHE_DIR=str(sandbox / 'bootstrap'),
                           TZ='AAA+12' if time.localtime().tm_gmtoff >= 0 else 'AAA-12')
        environment.pop('APS5_SHADER_CACHE_NO_PRUNE', None)

        def run():
            return subprocess.run([executable, '--housekeeping-safety'], cwd=outside,
                                  env=environment, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, errors='replace', timeout=5)

        bootstrap = run()
        assert bootstrap.returncode == 0, bootstrap.stdout
        match = re.search(r'housekeeping version ([0-9a-f]{16})', bootstrap.stdout)
        assert match, bootstrap.stdout
        version = match.group(1)
        siblings = [digit + version[1:] for digit in '0123' if digit != version[0]]
        root = sandbox / 'cache-\u00e4\u6f22'
        if mode.endswith('long'):
            while len(str(root)) < 230:
                root /= 'd' * 40
            root /= 'd' * max(1, 269 - len(str(root)))
            assert len(str(root)) >= 270
        root = native(root)
        current = root / version
        current.mkdir(parents=True)
        old = time.time() - 30 * 24 * 3600
        for parent in (root, outside):
            for index, name in enumerate(siblings):
                folder = parent / name
                folder.mkdir()
                (folder / 'sentinel').write_bytes(b'preserve outside the cache root')
                if index != 1:
                    (folder / 'last-used').write_bytes(b'')
                    os.utime(folder / 'last-used', (old if index == 0 else time.time() - 60 * index,) * 2)
                os.utime(folder, (old, old))
        (outside / 'outside.tmp.1').write_bytes(b'not a cache temporary')
        os.utime(outside / 'outside.tmp.1', (old, old))
        if os.name == 'nt':
            import _winapi
            try:
                _winapi.CreateJunction(str(outside), str(root / siblings[0] / 'outside-link'))
            except PermissionError:
                print('junction creation unavailable in this environment')
        for name in ('shader.bin', 'old.tmp.1', 'fresh.tmp.1', 'last-used'):
            (current / name).write_bytes(b'cached bytes')
        for name in ('shader.bin', 'old.tmp.1', 'last-used'):
            os.utime(current / name, (old, old))
        before = snapshot(outside)
        if mode.startswith('extended'):
            environment['ANYPS5_SHADER_CACHE_DIR'] = str(root)
        elif mode.startswith('device'):
            environment['ANYPS5_SHADER_CACHE_DIR'] = '\\\\.\\' + str(root)[4:]
        else:
            environment['ANYPS5_SHADER_CACHE_DIR'] = str(root)[4:] if os.name == 'nt' else str(root)
        if no_prune:
            environment['APS5_SHADER_CACHE_NO_PRUNE'] = 'yes'
        elif mode == 'plain-long':
            environment['APS5_SHADER_CACHE_NO_PRUNE'] = ''
        started = time.time()
        try:
            result = run()
        except subprocess.TimeoutExpired as error:
            assert snapshot(outside) == before, 'housekeeping changed files outside its root'
            raise AssertionError('housekeeping did not return within five seconds; child terminated') from error
        assert snapshot(outside) == before, 'housekeeping changed files outside its root'
        assert result.returncode == 0, result.stdout
        assert 'housekeeping version ' + version in result.stdout, result.stdout
        assert (current / 'last-used').stat().st_mtime >= started - 2, 'active cache stamp was not refreshed'
        for name in siblings[:2] + siblings[3:]:
            if no_prune:
                assert (root / name / 'sentinel').read_bytes() == b'preserve outside the cache root'
            else:
                assert not (root / name).exists(), 'stale cache directory was not removed'
        assert (root / siblings[2] / 'sentinel').read_bytes() == b'preserve outside the cache root'
        assert not (current / 'old.tmp.1').exists(), 'old temporary file was not removed'
        assert (current / 'fresh.tmp.1').read_bytes() == b'cached bytes'
        assert (current / 'shader.bin').read_bytes() == b'cached bytes'
        print(mode + ': returned, active stamp refreshed, outside tree intact, eviction policy verified')
        if no_prune:
            environment['APS5_SHADER_CACHE_NO_PRUNE'] = '0'
            result = run()
            assert snapshot(outside) == before, 'housekeeping changed files outside its root'
            assert result.returncode == 0, result.stdout
            for name in siblings[:2] + siblings[3:]:
                assert not (root / name).exists(), 'a stale cache directory was kept with the switch set to 0'
            assert (root / siblings[2] / 'sentinel').read_bytes() == b'preserve outside the cache root'
    finally:
        assert sandbox.parent == temporary and sandbox.name.startswith('aps5-housekeeping-')
        shutil.rmtree(native(sandbox))


def cap_scenario(executable):
    sandbox = Path(tempfile.mkdtemp(prefix='aps5-housekeeping-')).resolve()
    temporary = Path(tempfile.gettempdir()).resolve()
    try:
        root = native(sandbox / 'cache')
        environment = dict(os.environ, ANYPS5_NO_SHADER_CACHE='0', ANYPS5_SHADER_CACHE_DIR=str(root))
        environment.pop('APS5_SHADER_CACHE_NO_PRUNE', None)
        environment.pop('APS5_SHADER_CACHE_MAX_MB', None)

        def run():
            result = subprocess.run([executable, '--housekeeping-safety'], cwd=sandbox, env=environment,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                    errors='replace', timeout=5)
            assert result.returncode == 0, result.stdout
            return result.stdout

        match = re.search(r'housekeeping version ([0-9a-f]{16})', run())
        assert match
        version = match.group(1)
        current = root / version
        now = time.time()

        def version_folder(name, hours_ago, kib):
            folder = root / name
            folder.mkdir(parents=True, exist_ok=True)
            (folder / 'shader.bin').write_bytes(b'x' * (kib * 1024))
            (folder / 'last-used').write_bytes(b'')
            os.utime(folder / 'last-used', (now - hours_ago * 3600,) * 2)
            return folder

        others = [digit + version[1:] for digit in '0123' if digit != version[0]]
        (current / 'shader.bin').write_bytes(b'x' * (600 * 1024))
        newest = version_folder(others[0], 1, 600)
        older = [version_folder(others[1], 2, 600), version_folder(others[2], 3, 600)]
        run()
        assert newest.exists(), 'the most recently used other version was removed'
        assert not any(folder.exists() for folder in older), 'more than one other version was kept'

        environment['APS5_SHADER_CACHE_MAX_MB'] = '1'
        run()
        assert not newest.exists(), 'the size cap did not remove the other version'
        assert (current / 'shader.bin').stat().st_size == 600 * 1024, 'the size cap touched the active version'

        (current / 'more.bin').write_bytes(b'x' * (1024 * 1024))
        extra = version_folder(others[1], 1, 100)
        run()
        assert not extra.exists(), 'the size cap kept an other version while over the cap'
        assert (current / 'more.bin').exists() and (current / 'shader.bin').exists(), 'the active version was trimmed'

        environment['APS5_SHADER_CACHE_MAX_MB'] = '0'
        extra = version_folder(others[1], 1, 100)
        run()
        assert extra.exists(), 'APS5_SHADER_CACHE_MAX_MB=0 still applied a cap'
        shutil.rmtree(extra)
        stamped = version_folder(others[0], 2, 100)
        leftover = version_folder(others[2], 3, 100)
        (leftover / 'last-used').unlink()
        run()
        assert stamped.exists() and not leftover.exists(), 'a version without a stamp outranked a stamped one'
        print('plain-cap: one other version kept, size cap removes other versions only')
    finally:
        assert sandbox.parent == temporary and sandbox.name.startswith('aps5-housekeeping-')
        shutil.rmtree(native(sandbox))



def seed_scenario(executable):
    sandbox = Path(tempfile.mkdtemp(prefix='aps5-housekeeping-')).resolve()
    temporary = Path(tempfile.gettempdir()).resolve()
    try:
        root = native(sandbox / 'cache')
        environment = dict(os.environ, ANYPS5_NO_SHADER_CACHE='0', ANYPS5_SHADER_CACHE_DIR=str(root),
                           APS5_SHADER_CACHE_MAX_MB='1')
        environment.pop('APS5_SHADER_CACHE_NO_PRUNE', None)

        def run():
            result = subprocess.run([executable, '--housekeeping-safety'], cwd=sandbox, env=environment,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                    errors='replace', timeout=5)
            assert result.returncode == 0, result.stdout
            return result.stdout

        match = re.search(r'housekeeping version ([0-9a-f]{16})', run())
        assert match
        version = match.group(1)
        current = root / version
        now = time.time()
        uuid = '0' * 32
        seeded = 'vk-pipelines-000d-002a-00000000-' + uuid + '.bin'
        stale = 'vk-pipelines-000d-002a-00000001-' + uuid + '.bin'
        fresh = 'vk-pipelines-10005-0000-00000000-' + uuid + '.bin'

        def write(path, size, hours_ago):
            path.write_bytes(b'x' * size)
            os.utime(path, (now - hours_ago * 3600,) * 2)

        def version_folder(name, hours_ago):
            folder = root / name
            folder.mkdir(parents=True)
            write(folder / 'shader.bin', 600 * 1024, hours_ago)
            write(folder / 'last-used', 0, hours_ago)
            return folder

        others = [digit + version[1:] for digit in '0123' if digit != version[0]]
        write(current / 'shader.bin', 600 * 1024, 0)
        previous = version_folder(others[0], 1)
        older = version_folder(others[1], 2)
        write(previous / seeded, 4096, 1)
        write(previous / (seeded + '.seeded'), 9, 1)
        write(older / seeded, 4096, 3)
        write(older / stale, 4096, 20 * 24)
        write(older / fresh, 4096, 2)
        contents = {name: (current / name).read_bytes() for name in ('shader.bin',)}

        def listing(folder):
            return sorted(path.name for path in folder.iterdir()) if folder.exists() else None

        run()
        assert listing(previous) == [seeded], 'the newest pipeline cache file was not the only file kept of the previous version'
        assert listing(older) == sorted([stale, fresh]), 'an older version kept more than the newest copy of each pipeline cache file'
        assert (previous / seeded).stat().st_size == 4096 and (older / stale).stat().st_size == 4096
        assert all((current / name).read_bytes() == data for name, data in contents.items()), 'housekeeping touched the active version'

        run()
        assert listing(previous) == [seeded] and listing(older) == sorted([stale, fresh]), 'a second start without a seed marker removed a kept pipeline cache file'

        (current / (seeded + '.seeded')).write_bytes(b'none\n')
        run()
        assert not previous.exists(), 'the kept pipeline cache file or its folder survived the seed marker'
        assert listing(older) == [fresh], 'a seed marker did not release an unseeded file older than 14 days or released a newer one'

        (current / (fresh + '.seeded')).write_bytes(b'none\n')
        run()
        assert not older.exists(), 'the last kept pipeline cache file or its folder survived its seed marker'
        assert listing(current) == sorted(['last-used', 'shader.bin', seeded + '.seeded', fresh + '.seeded']), 'housekeeping changed the active version'
        print('plain-seed: the newest copy of each pipeline cache file outlived its version until the active version was seeded')
    finally:
        assert sandbox.parent == temporary and sandbox.name.startswith('aps5-housekeeping-')
        shutil.rmtree(native(sandbox))


if __name__ == '__main__':
    main()
