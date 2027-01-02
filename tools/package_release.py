import argparse
import gzip
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit, urlunsplit

import package_headers

ROOT = Path(__file__).resolve().parent.parent
WEB_FILES = ("index.html", "app.css", "app.mjs", "archive.mjs", "batch.mjs", "failure-report.mjs", "i18n.mjs", "output-directory.mjs", "worker.mjs",
             "native/relinker_wasm.mjs", "native/relinker_wasm.wasm", "LICENSE")
MAX_WEB_ARCHIVE_BYTES = 128 * 1024 * 1024
MAX_WEB_EXPANDED_BYTES = 128 * 1024 * 1024


def resolve_release_path(path):
    path = Path(path)
    try:
        resolved = Path(os.path.realpath(path))
    except OSError as error:
        raise ValueError(str(error)) from error
    if resolved.is_symlink():
        try:
            resolved.stat()
        except OSError as error:
            raise ValueError(f"{path}: release path is a symbolic link loop: {error}") from error
        raise ValueError(f"{path}: release path is a symbolic link loop")
    return resolved


def read_cmake_cache(build):
    cache = build / "CMakeCache.txt"
    if not cache.is_file():
        return {}
    values = {}
    for line in cache.read_text(encoding="utf-8-sig").split("\n"):
        name, separator, definition = line.partition(":")
        if separator:
            _, separator, value = definition.partition("=")
            if separator:
                values.setdefault(name, value)
    return values


def windows_runtime(build, cache_values=None):
    cache = build / "CMakeCache.txt"
    if not cache.is_file():
        raise RuntimeError(f"Missing CMakeCache.txt in build directory: {build}")
    if cache_values is None:
        cache_values = read_cmake_cache(build)
    compiler = cache_values.get("CMAKE_CXX_COMPILER", "")
    if compiler and not compiler.endswith("-NOTFOUND"):
        if Path(compiler).parent == Path("."):
            found = shutil.which(compiler)
            if not found:
                raise RuntimeError(f"CMAKE_CXX_COMPILER {compiler} in {cache} is not on PATH")
            compiler = os.path.abspath(found)
        return Path(compiler).parent
    raise RuntimeError(f"CMAKE_CXX_COMPILER is not configured in {cache}")


def validate_windows_import_library_names(names):
    seen = {}
    for name in names:
        folded = Path(name).name.casefold()
        previous = seen.get(folded)
        if previous is not None and previous != name:
            raise RuntimeError(
                f"Windows import library archive names collide case-insensitively: {previous} and {name}"
            )
        seen[folded] = name


def cmake_option(build, name, cache_values=None):
    if cache_values is None:
        cache_values = read_cmake_cache(build)
    value = cache_values.get(name, "OFF").upper()
    return value not in ("", "0", "OFF", "NO", "FALSE", "N", "IGNORE", "NOTFOUND") and not value.endswith("-NOTFOUND")


def tracy_runtime(platform, build, cache_values=None):
    if not cmake_option(build, "APS5_ENABLE_TRACY", cache_values):
        return []
    pattern = {"windows": "libTracyClient.dll", "linux": "libTracyClient.so.*", "macos": "libTracyClient.*.dylib"}[platform]
    directory = build / "core/libs/libs"
    clients = sorted(directory.glob(pattern))
    if len(clients) != 1 or not clients[0].is_file() or clients[0].stat().st_size == 0:
        raise RuntimeError(f"Missing or ambiguous Tracy runtime for APS5_ENABLE_TRACY: {directory / pattern}")
    return clients


def linux_sanitizer_build(platform, build, cache_values=None):
    return platform == "linux" and any(cmake_option(build, name, cache_values) for name in ("ANYPS5_ENABLE_ASAN", "ANYPS5_ENABLE_TSAN"))


def native_auxiliary_runtimes(platform, build, cache_values=None):
    names = {"linux": ("libmimalloc.so",), "windows": ("mimalloc.dll", "mimalloc-redirect.dll"), "macos": ("libmimalloc.dylib",)}[platform]
    if linux_sanitizer_build(platform, build, cache_values):
        names = ()
    return [build / "core/libs/libs" / name for name in names] + tracy_runtime(platform, build, cache_values)


def promote_native_assets(staging, output):
    files = sorted(staging.iterdir())
    backups = Path(tempfile.mkdtemp(prefix=".release-backup-", dir=output))
    try:
        for file in files:
            destination = output / file.name
            if os.path.lexists(destination):
                destination.replace(backups / file.name)
            file.replace(destination)
    except BaseException as error:
        failures = []
        for file in reversed(files):
            try:
                previous = backups / file.name
                if os.path.lexists(previous):
                    previous.replace(output / file.name)
                elif not file.exists():
                    (output / file.name).unlink()
            except OSError as recovery_error:
                failures.append(f"{file.name}: {recovery_error}")
        if failures:
            raise RuntimeError(f"Native release promotion failed: {error}; rollback failed: {'; '.join(failures)}; recovery files retained at {backups}") from error
        try:
            backups.rmdir()
        except OSError as cleanup_error:
            raise RuntimeError(f"Native release promotion failed: {error}; rollback completed but backup cleanup failed at {backups}: {cleanup_error}") from error
        raise
    shutil.rmtree(backups)


def dated_zip_info(name, epoch, mode=0o644):
    info = zipfile.ZipInfo(name, time.gmtime(max(epoch, 315532800))[:6])
    info.create_system = 3
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = (stat.S_IFREG | mode) << 16
    return info


def add_zip_file(archive, source, destination, epoch):
    if epoch is None:
        archive.write(source, arcname=destination)
        return
    metadata = source.stat()
    info = dated_zip_info(destination, epoch, 0o644 | (metadata.st_mode & 0o111))
    info.file_size = metadata.st_size
    with source.open("rb") as content, archive.open(info, "w") as member:
        shutil.copyfileobj(content, member)


def write_tar_archive(target, entries, epoch):
    if epoch is None:
        with tarfile.open(target, "w:gz", compresslevel=9, dereference=True) as archive:
            for source, destination in entries:
                archive.add(source, arcname=destination)
        return
    with target.open("wb") as output, gzip.GzipFile(filename="", mode="wb", fileobj=output, mtime=epoch, compresslevel=9) as compressed:
        with tarfile.open(fileobj=compressed, mode="w", dereference=True) as archive:
            for source, destination in entries:
                info = archive.gettarinfo(source, arcname=destination)
                info.uid = info.gid = 0
                info.uname = info.gname = ""
                info.mode = 0o644 | (info.mode & 0o111)
                info.mtime = epoch
                info.pax_headers = {}
                with source.open("rb") as content:
                    archive.addfile(info, content)


def stale_prx_files(libraries, expected, intentionally_excluded=()):
    excluded = set(expected) | set(intentionally_excluded)
    return sorted(library.name for library in libraries if library.is_file() and library.name not in excluded)


def package(platform, build, output, version):
    if not re.fullmatch(r"v[0-9A-Za-z][0-9A-Za-z._-]*", version) or version.endswith("."):
        raise ValueError(f"Invalid release tag for asset filenames: {version}")
    cache_values = read_cmake_cache(build)
    epoch = package_headers.source_date_epoch()
    libraries = sorted((build / "core/libs/libs").glob("*.prx"))
    expected = {f"{directory.name}.prx" for directory in (ROOT / "core/libs/prx").iterdir() if directory.is_dir() and not directory.name.startswith(".")}
    intentionally_excluded = set()
    if linux_sanitizer_build(platform, build, cache_values):
        intentionally_excluded.add("libSceAddressSanitizer.prx")
        expected.discard("libSceAddressSanitizer.prx")
    stale = stale_prx_files(libraries, expected, intentionally_excluded)
    missing = expected - {library.name for library in libraries}
    if missing:
        raise RuntimeError(f"Missing patched libraries: {', '.join(sorted(missing))}")
    executable = "relinker.exe" if platform == "windows" else "relinker"
    files = [library for library in libraries if library.name in expected]
    licenses = [(ROOT / "LICENSE", "libs/LICENSE")]
    if "libSceJemspace.prx" in expected:
        licenses.append((ROOT / "3rdparty/jemalloc/COPYING", "libs/licenses/jemalloc.txt"))
    if "libSceAgcDriver.prx" in expected:
        licenses.append((ROOT / "3rdparty/glslang/LICENSE.txt", "libs/licenses/glslang.txt"))
    if "libcurl.prx" in expected:
        licenses.append((ROOT / "3rdparty/curl/COPYING", "libs/licenses/curl.txt"))
    if expected & {"libcurl.prx", "libSceHttp2.prx"}:
        licenses.append((ROOT / "3rdparty/nghttp2/COPYING", "libs/licenses/nghttp2.txt"))
    if expected & {"libcurl.prx", "libSceSsl.prx"}:
        licenses.append((ROOT / "3rdparty/mbedtls/LICENSE", "libs/licenses/mbedtls.txt"))
    if "libharfbuzz.prx" in expected:
        licenses.append((ROOT / "3rdparty/harfbuzz/COPYING", "libs/licenses/harfbuzz.txt"))
        licenses.append((ROOT / "3rdparty/harfbuzz/src/ms-use/COPYING", "libs/licenses/harfbuzz-ms-use.txt"))
    if "libcairo.prx" in expected:
        licenses.append((ROOT / "3rdparty/cairo/COPYING", "libs/licenses/cairo.txt"))
        licenses.append((ROOT / "3rdparty/cairo/COPYING-LGPL-2.1", "libs/licenses/cairo-lgpl-2.1.txt"))
        licenses.append((ROOT / "3rdparty/cairo/COPYING-MPL-1.1", "libs/licenses/cairo-mpl-1.1.txt"))
        licenses.append((ROOT / "3rdparty/pixman/COPYING", "libs/licenses/pixman.txt"))
        licenses.append((ROOT / "3rdparty/libpng/LICENSE", "libs/licenses/libpng.txt"))
    if "libwebrtc.prx" in expected:
        licenses.append((ROOT / "3rdparty/libfvad/LICENSE", "libs/licenses/libfvad.txt"))
        licenses.append((ROOT / "3rdparty/libfvad/PATENTS", "libs/licenses/libfvad-patents.txt"))
        licenses.append((ROOT / "3rdparty/libyuv/LICENSE", "libs/licenses/libyuv.txt"))
        licenses.append((ROOT / "3rdparty/libyuv/PATENTS", "libs/licenses/libyuv-patents.txt"))
    if "libSceIcu.prx" in expected:
        licenses.append((ROOT / "3rdparty/icu/LICENSE", "libs/licenses/icu.txt"))
    if "libSceAjm.native.prx" in expected:
        licenses.append((ROOT / "3rdparty/vgmstream/COPYING", "libs/licenses/vgmstream.txt"))
    if expected & {"libSceAjm.prx", "libSceAjm.native.prx", "libSceAudiodec.prx", "libSceAudiodec.native.prx"}:
        licenses.append((ROOT / "3rdparty/LibAtrac9/LICENSE", "libs/licenses/libatrac9.txt"))
    if "libSceVorbisDec.prx" in expected:
        licenses.append((ROOT / "3rdparty/ogg/COPYING", "libs/licenses/ogg.txt"))
        licenses.append((ROOT / "3rdparty/vorbis/COPYING", "libs/licenses/vorbis.txt"))
    if expected & {"libSceOpusDec.prx", "libSceOpusCeltDec.prx"}:
        licenses.append((ROOT / "3rdparty/opus/COPYING", "libs/licenses/opus.txt"))
    if "libSceNKWebKit.prx" in expected:
        licenses.append((ROOT / "3rdparty/quickjs/LICENSE", "libs/licenses/quickjs.txt"))
    if "libSceJxr.prx" in expected:
        licenses.append((ROOT / "3rdparty/jxrlib/LICENSE", "libs/licenses/jxrlib.txt"))
    needs_jpeg_notices = bool(expected & {"libSceAgcDriver.prx", "libSceImageUtil.prx", "libSceJpegDec.prx",
                                          "libSceJpegEnc.prx", "libSceJpegParser.prx",
                                          "libSceNKWebKitRequirements.prx", "libSceZlib.prx"})
    if needs_jpeg_notices:
        for name in ("LICENSE.md", "README.ijg"):
            licenses.append((ROOT / "3rdparty/libjpeg-turbo" / name, "libs/licenses/libjpeg-turbo/" + name))
    if "libSceNKWebKitRequirements.prx" in expected:
        licenses.extend((ROOT / "3rdparty" / source, "libs/licenses/" + destination) for source, destination in (
            ("sqlite/LICENSE.md", "sqlite.txt"),
            ("libwpe/COPYING", "libwpe.txt"),
            ("libpsl/COPYING", "libpsl/COPYING"),
            ("libpsl/src/LICENSE.chromium", "libpsl/LICENSE.chromium"),
            ("libpsl/list/LICENSE", "libpsl/list/LICENSE"),
            ("libpsl/list/public_suffix_list.dat", "libpsl/list/public_suffix_list.dat"),
            ("libxml2/Copyright", "libxml2/Copyright"),
        ))
        notices = ROOT / "core/libs/prx/libSceNKWebKitRequirements/libxml2-NOTICES.txt"
        licenses.append((notices, "libs/licenses/libxml2/NOTICES.txt"))
    if "libfontconfig.prx" in expected:
        licenses.append((ROOT / "3rdparty/fontconfig/COPYING", "libs/licenses/fontconfig.txt"))
        licenses.append((ROOT / "core/libs/prx/libfontconfig/Unicode-LICENSE.txt", "libs/licenses/fontconfig-unicode.txt"))
    if platform == "windows":
        runtime = windows_runtime(build, cache_values)
        files.extend(runtime / name for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"))
        winpthreads_notice = ROOT / "core/libs/Winpthreads-COPYING.txt"
        licenses.append((winpthreads_notice, "libs/licenses/winpthreads.txt"))
    licenses.append((ROOT / "3rdparty/mimalloc/LICENSE", "libs/licenses/mimalloc.txt"))
    if expected & {"libc.prx", "libSceAgcDriver.prx"}:
        licenses.append((ROOT / "3rdparty/zstd/LICENSE", "libs/licenses/zstd.txt"))
    if expected & {"libSceAjm.native.prx", "libSceAudiodec.prx", "libSceAvPlayer.prx", "libSceVdecCore.prx", "libSceVideodec2.prx"}:
        ffmpeg_manifest = build / "release-ffmpeg-notices.txt"
        if not ffmpeg_manifest.is_file():
            raise RuntimeError(f"Missing FFmpeg notice manifest: {ffmpeg_manifest}; reconfigure the build")
        ffmpeg_notices = Path(ffmpeg_manifest.read_text(encoding="utf-8").removesuffix("\n"))
        if not ffmpeg_notices.is_absolute():
            raise RuntimeError(f"Invalid FFmpeg notice directory in: {ffmpeg_manifest}")
        licenses.extend((ffmpeg_notices / name, "libs/licenses/ffmpeg/" + name) for name in ("copyright", "SOURCE.txt"))
    auxiliary_runtimes = native_auxiliary_runtimes(platform, build, cache_values)
    if any(runtime.name.startswith("libTracyClient.") for runtime in auxiliary_runtimes):
        licenses.append((ROOT / "3rdparty/tracy/LICENSE", "libs/licenses/tracy.txt"))
    files.extend(auxiliary_runtimes)
    unpatched = [(build / "core/libs/libs/unpatched" / name, "libs/" + name) for name in sorted(expected)]
    unpatched.extend((file, "libs/" + file.name) for file in files if file.suffix != ".prx")
    if platform == "windows":
        manifest = build / "core/libs/release-implibs.txt"
        imports = {}
        directory = (build / "core/libs/libs/implib").resolve()
        with manifest.open(encoding="utf-8") as records:
            for record in records:
                line = record.removesuffix("\n")
                name, separator, value = line.partition("=")
                if not separator or not value or name in imports:
                    raise RuntimeError(f"Invalid import library manifest: {manifest}")
                path = Path(value)
                if not path.is_absolute() or path.resolve().parent != directory or path.suffix != ".a":
                    raise RuntimeError(f"Invalid import library path: {value}")
                imports[name] = path
        validate_windows_import_library_names(path.name for path in imports.values())
        if set(imports) != {Path(name).stem for name in expected} or len({path.name for path in imports.values()}) != len(imports):
            raise RuntimeError("Import library manifest does not match release libraries")
        unpatched.extend((imports[name], "libs/implib/" + imports[name].name) for name in sorted(imports))
    binary = build / "core/relinker" / executable
    needs_freetype_notices = bool(expected & {"libharfbuzz.prx", "libSceFreeType.prx", "libSceFreeTypeOt.prx", "libSceFontFt.prx"})
    if needs_freetype_notices:
        for source, name in (("LICENSE.TXT", "freetype-licenses.txt"), ("docs/FTL.TXT", "freetype-ftl.txt"), ("src/bdf/README", "freetype-bdf.txt"), ("src/pcf/README", "freetype-pcf.txt")):
            licenses.append((ROOT / "3rdparty/freetype" / source, "libs/licenses/" + name))
    for file in [*files, binary, *(source for source, _ in licenses), *(source for source, _ in unpatched)]:
        if not file.is_file() or file.stat().st_size == 0:
            raise RuntimeError(f"Missing or empty release file: {file}")
    asset = f"relinker-{version}.exe" if platform == "windows" else f"relinker-{version}"
    archives = {
        f"prx-{platform}-{version}": [(file, "libs/" + file.name) for file in files],
        f"prx-{platform}-unpatched-{version}": unpatched,
    }
    names = [stem + suffix for stem in archives for suffix in (".zip", ".tar.gz")] + [asset]
    if platform == "windows":
        companion = asset + ".winpthreads-license.txt"
        names.append(companion)
    for name in names:
        destination = output / name
        if destination.exists() and not destination.is_file():
            raise RuntimeError(f"Release destination is not a file: {destination}")
        if os.name == "nt" and os.path.lexists(destination):
            attributes = destination.lstat().st_file_attributes
            if attributes & stat.FILE_ATTRIBUTE_DIRECTORY:
                raise RuntimeError(f"Release destination is not a file: {destination}")
            if attributes & stat.FILE_ATTRIBUTE_READONLY:
                raise RuntimeError(f"Release destination is read-only: {destination}")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".release-", dir=output) as temporary:
        staging = Path(temporary)
        if needs_freetype_notices:
            attribution = staging / "freetype-attribution.txt"
            with attribution.open("w", encoding="utf-8", newline="\n") as notice:
                notice.write("This software is based in part on the work of the FreeType Team.\nhttps://freetype.org/\n")
            licenses.append((attribution, "libs/licenses/freetype-attribution.txt"))
        if needs_jpeg_notices:
            jpeg_attribution = staging / "jpeg-attribution.txt"
            with jpeg_attribution.open("w", encoding="utf-8", newline="\n") as notice:
                notice.write("This software is based in part on the work of the Independent JPEG Group.\n")
            licenses.append((jpeg_attribution, "libs/licenses/libjpeg-turbo/attribution.txt"))
        for stem, entries in archives.items():
            with zipfile.ZipFile(staging / (stem + ".zip"), "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9, strict_timestamps=False) as archive:
                for source, destination in entries + licenses:
                    add_zip_file(archive, source, destination, epoch)
            write_tar_archive(staging / (stem + ".tar.gz"), entries + licenses, epoch)
        shutil.copy2(binary, staging / asset)
        if platform == "windows":
            shutil.copy2(winpthreads_notice, staging / companion)
        if needs_freetype_notices:
            attribution.unlink()
        if needs_jpeg_notices:
            jpeg_attribution.unlink()
        promote_native_assets(staging, output)
    return stale


def release_link_targets(revision):
    git = ["git", "-C", str(ROOT)]
    tree = subprocess.check_output([*git, "ls-tree", "-rzt", revision], encoding="utf-8")
    directories = {"."}
    commits = {}
    for item in tree.split("\0"):
        if item.startswith("040000 tree "):
            directories.add(item.split("\t", 1)[1])
        elif item.startswith("160000 commit "):
            metadata, path = item.split("\t", 1)
            commits[path] = metadata.rsplit(" ", 1)[1]
    if not commits:
        return directories, {}
    config = subprocess.check_output(
        [*git, "config", "--blob", f"{revision}:.gitmodules", "--no-includes", "--null", "--list"]
    ).decode("utf-8")
    values = dict(entry.split("\n", 1) for entry in config.split("\0") if "\n" in entry)
    links = {}
    for name, path in values.items():
        if name.startswith("submodule.") and name.endswith(".path") and path in commits:
            url = values[name.removesuffix(".path") + ".url"].removesuffix(".git")
            links[path] = f"{url}/tree/{commits[path]}" if url.startswith("https://github.com/") else url
    return directories, links


def release_link_destinations(text, masked):
    boundaries = re.compile(r"[()\s]")
    pattern = re.compile(r"\[[^\]]+\]\(([ \t]*(?:(?:\r\n?|\n)[ \t]*)?)(<[^<>\r\n]*>|(?!<))")
    for match in pattern.finditer(masked):
        if match[1] != text[match.start(1):match.end(1)]:
            continue
        start, end = match.span(2)
        if start != end:
            yield start, end
            continue
        depth = 0
        for token in boundaries.finditer(masked, end):
            character = token[0]
            if character == "(":
                depth += 1
            elif character == ")" and depth:
                depth -= 1
            else:
                if depth == 0:
                    yield start, token.start()
                break


def release_document(document, repository, revision, directories, submodule_links):
    from check_conventions import BACKSLASH_ESCAPE, link_syntax

    text = document.read_bytes().decode("utf-8")
    parts = []
    cursor = 0
    for start, end in release_link_destinations(text, link_syntax(text)):
        destination = text[start:end]
        angle = destination.startswith("<")
        url = destination[1:-1] if angle else destination
        if not url or re.match(r"[A-Za-z][A-Za-z0-9+.-]*:|//|#", url):
            continue
        url = urlsplit(BACKSLASH_ESCAPE.sub(r"\1", url))
        if not url.path:
            continue
        path = unquote(url.path)
        target = (ROOT / path.lstrip("/") if path.startswith("/") else document.parent / path).resolve()
        if not target.is_relative_to(ROOT):
            continue
        location = target.relative_to(ROOT)
        submodule = next((parent for parent in (location, *location.parents) if parent.as_posix() in submodule_links), None)
        if submodule is not None:
            upstream = urlsplit(submodule_links[submodule.as_posix()])
            upstream_path = upstream.path
            if location != submodule and upstream.netloc == "github.com":
                upstream_path += "/" + quote(location.relative_to(submodule).as_posix())
            absolute = urlunsplit((upstream.scheme, upstream.netloc, upstream_path, url.query, url.fragment))
        else:
            name = location.as_posix()
            route = "tree" if name in directories else "blob"
            path = f"/{repository}/{route}/{revision}"
            if name != ".":
                path += f"/{quote(name)}"
            absolute = urlunsplit(("https", "github.com", path, url.query, url.fragment))
        parts.extend((text[cursor:start], f"<{absolute}>" if angle else absolute))
        cursor = end
    parts.append(text[cursor:])
    return "".join(parts).encode("utf-8")


def collect_docs(source, output, revision=None):
    if revision is not None:
        repository = os.environ.get("GITHUB_REPOSITORY", "boykopovar/AnyPS5")
        if not re.fullmatch(r"[0-9a-f]{40}", revision):
            raise ValueError("Documentation release revision must be a full commit SHA")
        if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository):
            raise ValueError("GITHUB_REPOSITORY must be an owner/repository name")
        if not source.is_relative_to(ROOT):
            raise ValueError("Documentation must be inside the checkout when using --revision")
        try:
            checkout = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "--verify", "HEAD"], encoding="ascii").strip()
        except subprocess.CalledProcessError as error:
            raise ValueError("Cannot read the documentation checkout's HEAD") from error
        if checkout != revision:
            raise ValueError("Documentation release revision must match the checkout's HEAD")
        try:
            directories, submodule_links = release_link_targets(revision)
        except subprocess.CalledProcessError as error:
            raise ValueError(f"Cannot read release link targets at {revision}: {error}") from error
    if not source.is_dir():
        raise RuntimeError(f"Documentation source is not a directory: {source}")
    documents = sorted(document for document in source.rglob("*.md") if document.is_file())
    if not documents:
        raise RuntimeError(f"No Markdown documents found in {source}")
    archives = {}
    if source == ROOT / "docs/user":
        documents.append(ROOT / "README.md")
        translations = ROOT / "docs/translations"
        members = set()
        for document in sorted(translations.glob("*/*.md"), key=Path.as_posix):
            member = document.relative_to(translations).as_posix()
            if member.casefold() in members:
                raise RuntimeError(f"Duplicate translation: {member}")
            members.add(member.casefold())
            guide = "USAGE" if document.name == "run-report.md" else document.stem
            archives.setdefault(f"{guide}.translations.zip", []).append((member, document))
    if revision is not None:
        release_documents = set(documents)
        release_documents.update(document for entries in archives.values() for _, document in entries)
        for document in sorted(release_documents):
            relative = document.relative_to(ROOT).as_posix()
            try:
                subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{revision}:{relative}"],
                               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            except subprocess.CalledProcessError as error:
                raise ValueError(f"Documentation input is not present at requested revision: {relative}") from error
            result = subprocess.run(["git", "-C", str(ROOT), "diff", "--quiet", revision, "--", relative],
                                    check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if result.returncode == 1:
                raise ValueError(f"Documentation input differs from requested revision: {relative}")
            if result.returncode != 0:
                raise ValueError(f"Cannot compare documentation input with requested revision: {relative}")
    assets = [document.name for document in documents] + list(archives)
    names = {file.name.casefold() for file in output.iterdir()} if output.exists() else set()
    for name in assets:
        if name.casefold() in names:
            raise RuntimeError(f"Duplicate release asset name: {name}")
        names.add(name.casefold())
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".docs-", dir=output) as temporary:
        staging = Path(temporary)
        for document in documents:
            target = staging / document.name
            if revision is None:
                shutil.copy2(document, target)
            else:
                target.write_bytes(release_document(document, repository, revision, directories, submodule_links))
                shutil.copystat(document, target)
        epoch = package_headers.source_date_epoch() if archives else None
        for name, entries in archives.items():
            with zipfile.ZipFile(staging / name, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
                for member, document in entries:
                    content = document.read_bytes() if revision is None else release_document(document, repository, revision, directories, submodule_links)
                    archive.writestr(dated_zip_info(member, epoch or 0), content)
        try:
            for name in assets:
                (staging / name).replace(output / name)
        except BaseException as error:
            failures = []
            for name in reversed(assets):
                staged = staging / name
                if staged.exists():
                    continue
                published = output / name
                try:
                    published.replace(staged)
                except OSError as recovery_error:
                    failures.append(f"{published}: {recovery_error}")
            if failures:
                raise RuntimeError(f"Documentation promotion failed: {error}; rollback failed: {'; '.join(failures)}; remaining published documents require recovery") from error
            raise


def package_web(build, output, version, revision):
    if not re.fullmatch(r"v[0-9A-Za-z][0-9A-Za-z._-]*", version) or version.endswith("."):
        raise ValueError(f"Invalid release tag for asset filenames: {version}")
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Web release revision must be a full commit SHA")
    epoch = package_headers.source_date_epoch()
    source = build / "web"
    entries = [((ROOT if name == "LICENSE" else source) / name, name) for name in WEB_FILES]
    for file, _ in entries:
        if not file.is_file() or file.stat().st_size == 0:
            raise RuntimeError(f"Missing or empty web release file: {file}")
    name = f"web-{version}.zip"
    destination = output / name
    if destination.exists() and not destination.is_file():
        raise RuntimeError(f"Release destination is not a file: {destination}")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".release-", dir=output) as temporary:
        asset = Path(temporary) / name
        with zipfile.ZipFile(asset, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9, strict_timestamps=False) as archive:
            for file, member in entries:
                add_zip_file(archive, file, member, epoch)
            manifest = "web-release.json" if epoch is None else dated_zip_info("web-release.json", epoch)
            archive.writestr(manifest, json.dumps({"tag": version, "revision": revision}) + "\n")
        if asset.stat().st_size > MAX_WEB_ARCHIVE_BYTES:
            raise RuntimeError(f"Compressed web release exceeds {MAX_WEB_ARCHIVE_BYTES} bytes")
        with zipfile.ZipFile(asset) as archive:
            expanded_size = sum(entry.file_size for entry in archive.infolist())
        if expanded_size > MAX_WEB_EXPANDED_BYTES:
            raise RuntimeError(f"Expanded web release exceeds {MAX_WEB_EXPANDED_BYTES} bytes")
        asset.replace(destination)


def main(argv=None):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(epilog="Set SOURCE_DATE_EPOCH to reproduce archive metadata for native, web and header packages.")
    parser.add_argument("--platform", choices=("linux", "windows", "web", "headers"))
    parser.add_argument("--build", type=Path)
    parser.add_argument("--version")
    parser.add_argument("--revision", help="full commit SHA for web bundles or standalone documentation links")
    parser.add_argument("--docs", type=Path,
                        help="collect Markdown files from this directory. docs/user also includes the root README and translation archives. With --revision, use a clean checkout of "
                        "that commit and set GITHUB_REPOSITORY to its GitHub repository when packaging a fork")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--report-stale", action="store_true",
                        help="list ignored PRX files after native packaging")
    args = parser.parse_args(argv)
    if args.report_stale and args.platform not in ("linux", "windows"):
        parser.error("--report-stale requires --platform linux or --platform windows")
    try:
        output = resolve_release_path(args.output)
        if args.docs is not None:
            if args.platform is not None or args.build is not None or args.version is not None:
                parser.error("--docs cannot be combined with --platform, --build or --version")
            collect_docs(resolve_release_path(args.docs), output, args.revision)
        elif args.platform == "headers":
            if args.version is None or args.build is not None or args.revision is not None:
                parser.error("--platform headers requires --version and does not accept --build or --revision")
            package_headers.package(ROOT, output, args.version)
        else:
            if args.platform is None or args.build is None or args.version is None:
                parser.error("--platform, --build and --version are required when --docs is not specified")
            build = resolve_release_path(args.build)
            if args.platform == "web":
                if args.revision is None:
                    parser.error("--revision is required for --platform web")
                package_web(build, output, args.version, args.revision)
            else:
                if args.revision is not None:
                    parser.error("--revision requires --platform web")
                stale = package(args.platform, build, output, args.version)
                if args.report_stale:
                    print("Ignored PRX files:")
                    print("\n".join(stale) if stale else "(none)")
    except (RuntimeError, ValueError, OSError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    sys.exit(main())
