#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/RenameDot.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "tests/TemporaryFile.hpp"
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <functional>
#include <latch>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#include <winioctl.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <sys/inotify.h>
#endif

#ifdef _WIN32
static bool g_invalidParameter = false;
static void RecordInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, std::uintptr_t) { g_invalidParameter = true; }
#endif
static void Check(bool value, int line) {
    if (!value) {
#ifdef _WIN32
        const auto nativeError = ::GetLastError();
#else
        const auto nativeError = errno;
#endif
        const auto guestError = *__error_nid_postfix();
#ifdef _WIN32
        std::fprintf(stderr, "Filesystem check failed at line %d (guest errno %d, Win32 error %lu)\n",
            line, guestError, static_cast<unsigned long>(nativeError));
#else
        std::fprintf(stderr, "Filesystem check failed at line %d (guest errno %d, host errno %d)\n",
            line, guestError, nativeError);
#endif
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool ChflagsThrows(const std::filesystem::path& path, std::uint64_t flags, const char* names) {
    try {
        chflags_nid_postfix(path.string().c_str(), flags);

    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), names) != nullptr;
    }
    return false;
}

static bool FchflagsThrows(int descriptor, std::uint64_t flags, const char* names) {
    try {
        fchflags_nid_postfix(descriptor, flags);

    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), names) != nullptr;
    }
    return false;
}

static std::string CaptureStderr(const std::function<void()>& action) {
    std::FILE* capture = TemporaryFile::Open();
    Require(capture != nullptr);
    std::fflush(stderr);
#ifdef _WIN32
    const int stream = ::_fileno(stderr);
    const int saved = ::_dup(stream);
    Require(saved >= 0 && ::_dup2(::_fileno(capture), stream) == 0);
#else
    const int stream = ::fileno(stderr);
    const int saved = ::dup(stream);
    Require(saved >= 0 && ::dup2(::fileno(capture), stream) >= 0);
#endif
    action();
    std::fflush(stderr);
#ifdef _WIN32
    Require(::_dup2(saved, stream) == 0);
    ::_close(saved);
#else
    Require(::dup2(saved, stream) >= 0);
    ::close(saved);
#endif
    Require(std::fseek(capture, 0, SEEK_SET) == 0);
    std::string output;
    char buffer[512];
    for (;;) {
        const auto bytes = std::fread(buffer, 1, sizeof(buffer), capture);
        output.append(buffer, bytes);
        if (bytes != sizeof(buffer)) break;
    }
    std::fclose(capture);
    return output;
}

static void TestParentTraversal() {
    const auto root = std::filesystem::path("anyps5-parent-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root / "Existing"));
    const auto present = (root / "present.txt").generic_string();
    { std::ofstream file(present); file << "preserved"; }
    const auto directory = (root / "victim").generic_string();
    Require(std::filesystem::create_directory(directory));
    const auto checkInvalid = [&](const std::string& prefix, int error) {
        const auto path = prefix + "/present.txt";
        const auto missingLeaf = prefix + "/new.txt";
        const int kernelError = static_cast<int>(0x80020000u | static_cast<unsigned>(error));
        FileStat status{};
        Require(stat_nid_postfix(path.c_str(), &status) == -1 && *__error_nid_postfix() == error);
        Require(lstat_nid_postfix(path.c_str(), &status) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelStat(path.c_str(), &status) == kernelError);
        Require(open_nid_postfix(path.c_str(), 0, 0) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelOpen(path.c_str(), 0x601, 0600) == kernelError);
        Require(sceKernelOpen(missingLeaf.c_str(), 0x601, 0600) == kernelError);
        Require(access_nid_postfix(path.c_str(), 0) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelCheckReachability(path.c_str()) == kernelError);
        Require(chmod_nid_postfix(path.c_str(), 0400) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelChmod_nid_postfix(path.c_str(), 0400) == kernelError);
        Require(sceKernelTruncate_nid_postfix(path.c_str(), 0) == kernelError);
        Require(sceKernelUtimes_nid_postfix(path.c_str(), nullptr) == kernelError);
        Require(unlink_nid_postfix(path.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelUnlink(path.c_str()) == kernelError);
        Require(remove_nid_postfix(path.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(rename_nid_postfix(path.c_str(), missingLeaf.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(rename_nid_postfix(present.c_str(), missingLeaf.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelRename(path.c_str(), missingLeaf.c_str()) == kernelError);
        Require(sceKernelRename(present.c_str(), missingLeaf.c_str()) == kernelError);
        const auto victim = prefix + "/victim";
        Require(rmdir_nid_postfix(victim.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelRmdir(victim.c_str()) == kernelError);
        Require(remove_nid_postfix(victim.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(mkdir_nid_postfix(missingLeaf.c_str(), 0700) == -1 && *__error_nid_postfix() == error);
        Require(sceKernelMkdir(missingLeaf.c_str(), 0700) == kernelError);
        Require(chdir_nid_postfix(prefix.c_str()) == -1 && *__error_nid_postfix() == error);
        Require(opendir_nid_postfix(prefix.c_str()) == nullptr && *__error_nid_postfix() == error);
        Require(fopen_nid_postfix(path.c_str(), "wb") == nullptr && *__error_nid_postfix() == error);
        auto* stream = fopen_nid_postfix(present.c_str(), "rb");
        Require(stream != nullptr);
        const int descriptor = stream->GuestState().descriptor;
        Require(freopen_nid_postfix(path.c_str(), "wb", stream) == nullptr && *__error_nid_postfix() == error);
        Require(!DescriptorIsOpen_nid_no_patch(descriptor));
        std::ifstream file(present);
        std::string contents;
        std::getline(file, contents);
        Require(contents == "preserved" && std::filesystem::is_directory(directory));
        Require(!std::filesystem::exists(root / "new.txt"));
    };
    checkInvalid(root.generic_string() + "/missing/..", 2);
    checkInvalid(root.generic_string() + "/present.txt/..", 20);
    checkInvalid(root.generic_string() + "/present.txt/child/../..", 20);
    checkInvalid("/" + root.generic_string() + "/missing/..", 2);
    checkInvalid(root.generic_string() + "/missing/../../" + root.generic_string(), 2);
    AddPathAlias_nid_no_patch("parent-test-mount", std::filesystem::absolute(root).string().c_str());
    const auto missingCreate = root.generic_string() + "/missing-create/";
    const int creates[] = {SCE_KERNEL_O_CREAT, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC};
    for (const char* name : {"/parent-test-mount/missing-create/", missingCreate.c_str()}) {
        for (const int create : creates) {
            Require(sceKernelOpen(name, SCE_KERNEL_O_WRONLY | create, 0600) == SCE_KERNEL_ERROR_ENOENT);
            Require(open_nid_postfix(name, SCE_KERNEL_O_WRONLY | create, 0600) == -1 && *__error_nid_postfix() == 2);
        }
    }
    Require(!std::filesystem::exists(root / "missing-create"));
#ifdef _WIN32
    const auto nativeRoot = std::filesystem::absolute(root).generic_string();
    const auto nativeMissing = nativeRoot + "/missing-create/";
    const auto nativePresent = nativeRoot + "/present.txt/";
    const auto nativeBelowFile = nativeRoot + "/present.txt/child/";
    for (const int create : creates) {
        Require(sceKernelOpen(nativeMissing.c_str(), SCE_KERNEL_O_WRONLY | create, 0600) == SCE_KERNEL_ERROR_ENOENT);
        Require(open_nid_postfix(nativeMissing.c_str(), SCE_KERNEL_O_WRONLY | create, 0600) == -1 && *__error_nid_postfix() == 2);
        Require(sceKernelOpen(nativePresent.c_str(), SCE_KERNEL_O_WRONLY | create, 0600) == SCE_KERNEL_ERROR_ENOTDIR);
        Require(open_nid_postfix(nativePresent.c_str(), SCE_KERNEL_O_WRONLY | create, 0600) == -1 && *__error_nid_postfix() == 20);
        Require(sceKernelOpen(nativeBelowFile.c_str(), SCE_KERNEL_O_WRONLY | create, 0600) == SCE_KERNEL_ERROR_ENOTDIR);
    }
    Require(!std::filesystem::exists(root / "missing-create") && std::filesystem::file_size(root / "present.txt") == 9);
#endif
    checkInvalid("/PARENT-TEST-MOUNT/missing/..", 2);
    checkInvalid("/parent-test-mount/present.txt/..", 20);
    FileStat status{};
    Require(sceKernelStat("/parent-test-mount/existing/../present.txt", &status) == 0 && status.st_size == 9);
    for (const char* name : {"/parent-test-mount/present.txt/.", "/parent-test-mount/present.txt/./"}) {
        Require(stat_nid_postfix(name, &status) == -1 && *__error_nid_postfix() == 20);
        Require(sceKernelStat(name, &status) == static_cast<int>(0x80020014u));
        Require(access_nid_postfix(name, 0) == -1 && *__error_nid_postfix() == 20);
        Require(open_nid_postfix(name, 0, 0) == -1 && *__error_nid_postfix() == 20);
        Require(mkdir_nid_postfix(name, 0755) == -1 && *__error_nid_postfix() == 20);
    }
    Require(stat_nid_postfix("/parent-test-mount/missing/.", &status) == -1 && *__error_nid_postfix() == 2);
    Require(stat_nid_postfix("/parent-test-mount/existing/.", &status) == 0 && (status.st_mode & 0170000) == 0040000);
    Require(access_nid_postfix("/parent-test-mount/existing/./", 0) == 0);
    Require(TrimTrailingSeparators_nid_no_patch("/") == "/");
    Require(TrimTrailingSeparators_nid_no_patch("/mount/dir//") == "/mount/dir");
    Require(TrimTrailingSeparators_nid_no_patch("dir/") == "dir");
#ifdef _WIN32
    Require(TrimTrailingSeparators_nid_no_patch("C:\\") == "C:\\");
    Require(TrimTrailingSeparators_nid_no_patch("C:/") == "C:/");
    Require(TrimTrailingSeparators_nid_no_patch("C:\\dir\\") == "C:\\dir");
    Require(TrimTrailingSeparators_nid_no_patch("C:\\\\") == "C:\\");
    Require(TrimTrailingSeparators_nid_no_patch("C:\\folder\\\\") == "C:\\folder");
#endif
    std::filesystem::create_directory(root / "dot-victim");
    for (const char* name : {"/parent-test-mount/dot-victim/.", "/parent-test-mount/dot-victim/..", "/parent-test-mount/dot-victim/./", "/parent-test-mount/dot-victim/../"}) {
        Require(unlink_nid_postfix(name) == -1 && *__error_nid_postfix() == 1);
        Require(rmdir_nid_postfix(name) == -1 && *__error_nid_postfix() == 22);
        Require(sceKernelUnlink(name) == static_cast<int>(0x80020001u));
        Require(sceKernelRmdir(name) == static_cast<int>(0x80020016u));
    }
    Require(unlink_nid_postfix("/parent-test-mount/present.txt/.") == -1 && *__error_nid_postfix() == 20);
    Require(rename_nid_postfix("/parent-test-mount/present.txt/.", "/parent-test-mount/dot-renamed") == -1 && *__error_nid_postfix() == 20);
    Require(rename_nid_postfix("/parent-test-mount/present.txt/..", "/parent-test-mount/dot-renamed") == -1 && *__error_nid_postfix() == 20);
    Require(rmdir_nid_postfix("/parent-test-mount/missing/..") == -1 && *__error_nid_postfix() == 2);
    Require(std::filesystem::is_directory(root / "dot-victim") && std::filesystem::is_regular_file(root / "present.txt"));
    std::filesystem::remove(root / "dot-victim");
    for (const char* name : {"slash-unlink", "slash-remove", "slash-rename", "slash-open", "slash-kernel"}) std::ofstream(root / name) << "kept";
    Require(unlink_nid_postfix("/parent-test-mount/slash-unlink/") == -1 && *__error_nid_postfix() == 20);
    Require(remove_nid_postfix("/parent-test-mount/slash-remove/") == -1 && *__error_nid_postfix() == 20);
    Require(rename_nid_postfix("/parent-test-mount/slash-rename/", "/parent-test-mount/slash-renamed") == -1 && *__error_nid_postfix() == 20);
    Require(open_nid_postfix("/parent-test-mount/slash-open/", 0, 0) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelUnlink("/parent-test-mount/slash-kernel/") == static_cast<int>(0x80020014u));
    Require(rename_nid_postfix("/parent-test-mount/slash-remove", "/parent-test-mount/slash-open/") == -1 && *__error_nid_postfix() == 20);
    Require(stat_nid_postfix("/parent-test-mount/slash-open/", &status) == -1 && *__error_nid_postfix() == 20);
    Require(access_nid_postfix("/parent-test-mount/slash-open/", 0) == -1 && *__error_nid_postfix() == 20);
    Require(chmod_nid_postfix("/parent-test-mount/slash-open/", 0644) == -1 && *__error_nid_postfix() == 20);
    Require(mkdir_nid_postfix("/parent-test-mount/slash-open/", 0755) == -1 && *__error_nid_postfix() == 20);
    Require(rmdir_nid_postfix("/parent-test-mount/slash-open/") == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelOpen("/parent-test-mount/slash-open/", 0x601, 0600) == static_cast<int>(0x80020014u));
    Require(unlink_nid_postfix((root.generic_string() + "/slash-kernel/").c_str()) == -1 && *__error_nid_postfix() == 20);
    for (const char* name : {"slash-unlink", "slash-remove", "slash-rename", "slash-open", "slash-kernel"}) Require(std::filesystem::is_regular_file(root / name));
    Require(!std::filesystem::exists(root / "slash-renamed"));
    Require(sceKernelStat("/parent-test-mount/Existing/", &status) == 0 && (status.st_mode & 0170000) == 0040000);
    const int listed = sceKernelOpen("/parent-test-mount/Existing/", 0x20000, 0);
    Require(listed >= 0 && sceKernelClose(listed) == 0);
    Require(mkdir_nid_postfix("/parent-test-mount/slash-directory/", 0755) == 0 && std::filesystem::is_directory(root / "slash-directory"));
    Require(rmdir_nid_postfix("/parent-test-mount/slash-directory/") == 0 && !std::filesystem::exists(root / "slash-directory"));
    RemovePathAlias_nid_no_patch("parent-test-mount");
    std::error_code linkError;
    std::filesystem::create_directory_symlink("Existing", root / "directory-link", linkError);
    if (!linkError) {
        Require(sceKernelStat((root.generic_string() + "/directory-link/../present.txt").c_str(), &status) == 0 && status.st_size == 9);
        std::filesystem::create_symlink("present.txt", root / "file-link");
        std::filesystem::create_directory_symlink("missing", root / "dangling-link");
        checkInvalid(root.generic_string() + "/file-link/..", 20);
        checkInvalid(root.generic_string() + "/dangling-link/..", 2);
    }
    Require(chdir_nid_postfix(root.generic_string().c_str()) == 0);
    Require(sceKernelStat("missing/../present.txt", &status) == static_cast<int>(0x80020002u));
    Require(sceKernelStat("present.txt/..", &status) == static_cast<int>(0x80020014u));
    Require(sceKernelStat("EXISTING/../present.txt", &status) == 0 && status.st_size == 9);
    const int created = sceKernelOpen("Existing/../new.txt", 0x601, 0600);
    Require(created >= 0 && sceKernelClose(created) == 0);
    Require(chdir_nid_postfix("/") == 0);
    std::filesystem::remove_all(root);
}

static void TestRelinkedModuleNames() {
    const auto root = std::filesystem::path("anyps5-relinked-names-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root));
    const auto original = (root / "Plugin.prx").generic_string();
    const auto relinked = original + ".guest.prx";
    FileStat status{};
    Require(sceKernelStat(original.c_str(), &status) == static_cast<int>(0x80020002u));
    Require(lstat_nid_postfix(original.c_str(), &status) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelCheckReachability(original.c_str()) == static_cast<int>(0x80020002u));
    Require(sceKernelOpen(original.c_str(), 0, 0) == static_cast<int>(0x80020002u));
    const auto missing = (root / "missing-content.pak").string();
    int openResult = 0;
    const auto openLog = CaptureStderr([&] { openResult = sceKernelOpen(missing.c_str(), 0, 0); });
    Require(openResult == static_cast<int>(0x80020002u));
    Require(openLog.find("path=" + missing) != std::string::npos);
    Require(openLog.find("resolvedPath=") != std::string::npos && openLog.find("missing-content.pak") != std::string::npos);
    Require(openLog.find("result=0x80020002") != std::string::npos);
    { std::ofstream file(relinked); file << "relinked"; }
    Require(sceKernelStat(original.c_str(), &status) == 0 && status.st_size == 8);
    Require(stat_nid_postfix(original.c_str(), &status) == 0 && status.st_size == 8);
    Require(lstat_nid_postfix(original.c_str(), &status) == 0 && status.st_size == 8);
    Require(sceKernelCheckReachability(original.c_str()) == 0);
    const int opened = sceKernelOpen(original.c_str(), 0, 0);
    Require(opened >= 0 && sceKernelClose(opened) == 0);
    Require(sceKernelStat((root / "Other.prx").generic_string().c_str(), &status) == static_cast<int>(0x80020002u));
    Require(!std::filesystem::exists(original));
    { std::ofstream file(original); file << "original-bytes"; }
    Require(sceKernelStat(original.c_str(), &status) == 0 && status.st_size == 14);
    Require(std::filesystem::remove(original));
    const int created = sceKernelOpen(original.c_str(), 0x601, 0600);
    Require(created >= 0 && sceKernelClose(created) == 0);
    Require(std::filesystem::file_size(original) == 0 && std::filesystem::file_size(relinked) == 8);
    std::filesystem::remove_all(root);
}

static void TestOriginalGuestModulePreference() {
    const auto root = std::filesystem::absolute("anyps5-original-module-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root));
    const auto host = root.string();
    AddPathAlias_nid_no_patch("/module-test", host.c_str());
    constexpr auto guest = "/module-test/plugin.prx";
    const auto original = root / "plugin.prx";
    const auto converted = root / "plugin.prx.guest.prx";
    { std::ofstream file(converted); file << "converted-module"; }
    for (const std::string_view header : {
             std::string_view("\x4f\x15\x3d\x1d", 4),
             std::string_view("\x54\x14\xf5\xee", 4),
             std::string_view("\x7f" "ELF\x02\x01\0\0\0\0\0\0\0\0\0\0\x18\xfe", 18),
         }) {
        { std::ofstream file(original, std::ios::binary); file.write(header.data(), header.size()); }
        Require(ResolvePreferredModulePath_nid_no_patch(guest) == converted);
        Require(ResolvePathOrRelinkedModule_nid_no_patch(guest) == original);
        Require(ResolveArchivedPath_nid_no_patch(guest, true) == original);
        Require(ResolvePath_nid_no_patch(guest) == original);
        FileStat status{};
        Require(sceKernelStat(guest, &status) == 0 && status.st_size == static_cast<std::int64_t>(header.size()));
        Require(lstat_nid_postfix(guest, &status) == 0 && status.st_size == static_cast<std::int64_t>(header.size()));
        const int fd = sceKernelOpen(guest, 0, 0);
        Require(fd >= 0);
        std::string contents(header.size(), '\0');
        Require(sceKernelRead(fd, contents.data(), contents.size()) == static_cast<std::int64_t>(header.size()));
        Require(sceKernelClose(fd) == 0);
        Require(contents == header);
    }
    Require(std::filesystem::remove(original));
    Require(ResolvePathOrRelinkedModule_nid_no_patch(guest) == converted);
    Require(ResolveArchivedPath_nid_no_patch(guest, true) == converted);
    { std::ofstream file(original, std::ios::binary); file.write("\x4f\x15\x3d\x1d", 4); }
    Require(std::filesystem::remove(converted));
    Require(ResolvePreferredModulePath_nid_no_patch(guest) == original);
    { std::ofstream file(converted); file << "converted-module"; }
    { std::ofstream file(original); file << "native-module"; }
    Require(ResolvePreferredModulePath_nid_no_patch(guest) == original);
    RemovePathAlias_nid_no_patch("/module-test");
    std::filesystem::remove_all(root);
}

static void TestRelinkedModuleNameCase() {
    const auto root = std::filesystem::path("anyps5-relinked-case-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root));
    { std::ofstream file(root / "librenoircore.ps5.prx.guest.prx"); file << "relinked"; }
    const auto requested = (root / "libRenoirCore.PS5.prx").generic_string();
    FileStat status{};
    Require(sceKernelStat(requested.c_str(), &status) == 0 && status.st_size == 8);
    Require(stat_nid_postfix(requested.c_str(), &status) == 0 && status.st_size == 8);
    Require(sceKernelCheckReachability(requested.c_str()) == 0);
    const int opened = sceKernelOpen(requested.c_str(), 0, 0);
    Require(opened >= 0 && sceKernelClose(opened) == 0);
    Require(sceKernelStat((root / "libRenoirCore.PS5.prx2").generic_string().c_str(), &status) == static_cast<int>(0x80020002u));
    std::filesystem::remove_all(root);
}

#ifdef _WIN32
static void TestCaseSensitiveHostDirectory() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-sensitive-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
    const auto handle = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(handle != INVALID_HANDLE_VALUE);
    struct { ULONG flags; } information{FILE_CS_FLAG_CASE_SENSITIVE_DIR};
    constexpr auto caseSensitiveInfo = static_cast<FILE_INFO_BY_HANDLE_CLASS>(23);
    const bool enabled = SetFileInformationByHandle(handle, caseSensitiveInfo, &information, sizeof(information));
    const auto error = GetLastError();
    CloseHandle(handle);
    if (!enabled && (error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED)) {
        std::printf("case-sensitive host directory unavailable: %lu\n", error);
        std::filesystem::remove(root);
        return;
    }
    Require(enabled);
    { std::ofstream file(root / "File.txt"); file << "payload"; }
    Require(std::filesystem::create_directory(root / "Sub"));
    Require(std::filesystem::create_directory(root / "Both"));
    Require(std::filesystem::create_directory(root / "both"));
    { std::ofstream file(root / "libCase.prx.guest.prx"); file << "module"; }
    const auto host = root.string();
    AddPathAlias_nid_no_patch("/sensitive-host", host.c_str());
    Require(ResolvePath_nid_no_patch("/sensitive-host/file.txt") == root / "File.txt");
    Require(ResolvePath_nid_no_patch("/sensitive-host/sub") == root / "Sub");
    Require(ResolvePath_nid_no_patch("/sensitive-host/absent.txt") == root / "absent.txt");
    Require(ResolvePath_nid_no_patch("/sensitive-host/sub/absent.txt") == root / "Sub" / "absent.txt");
    Require(ResolvePath_nid_no_patch("/sensitive-host/Absent/Deeper/file.txt") == root / "Absent" / "Deeper" / "file.txt");
    Require(ResolvePathOrRelinkedModule_nid_no_patch("/sensitive-host/libcase.prx") == root / "libCase.prx.guest.prx");
    bool ambiguous = false;
    try { ResolvePath_nid_no_patch("/sensitive-host/BOTH/file.txt"); }
    catch (const std::runtime_error& failure) { ambiguous = std::strstr(failure.what(), "Ambiguous case-insensitive guest path") != nullptr; }
    Require(ambiguous);
    RemovePathAlias_nid_no_patch("/sensitive-host");
    std::filesystem::remove_all(root);
}

static std::filesystem::path ExtendedPath(const std::filesystem::path& path) {
    const auto& native = path.native();
    if (native.starts_with(L"\\\\?\\") || native.starts_with(L"\\\\.\\")) return path;
    return native.starts_with(L"\\\\") ? std::filesystem::path(L"\\\\?\\UNC\\" + native.substr(2))
                                            : std::filesystem::path(L"\\\\?\\" + native);
}

static void TestLongHostPathStat() {
    auto root = std::filesystem::absolute(std::filesystem::temp_directory_path()).lexically_normal();
    if (root.filename().empty()) root = root.parent_path();
    root /= L"anyps5-stat-long-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
    auto deep = root;
    while (deep.native().size() < MAX_PATH + 24) deep /= std::wstring(40, L'd');
    std::vector<std::filesystem::path> directories{root};
    Require(::CreateDirectoryW(ExtendedPath(root).c_str(), nullptr) != 0);
    auto directory = root;
    for (const auto& component : std::filesystem::path(deep).lexically_relative(root)) {
        directory /= component;
        Require(::CreateDirectoryW(ExtendedPath(directory).c_str(), nullptr) != 0);
        directories.push_back(directory);
    }
    const auto file = deep / L"payload.bin";
    const auto handle = ::CreateFileW(ExtendedPath(file).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(handle != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    const bool wrote = ::WriteFile(handle, "metadata", 8, &written, nullptr) != 0 && written == 8;
    ::CloseHandle(handle);
    Require(wrote);
    const auto host = deep.string();
    AddPathAlias_nid_no_patch("/long-stat-host", host.c_str());
    FileStat status{};
    Require(ResolvePath_nid_no_patch("/long-stat-host/payload.bin").native().size() > MAX_PATH);
    Require(sceKernelStat("/long-stat-host/payload.bin", &status) == 0 && status.st_size == 8);
    Require(lstat_nid_postfix("/long-stat-host/payload.bin", &status) == 0 && status.st_size == 8 &&
        (status.st_mode & 0170000) == 0100000);
    Require(sceKernelStat("/long-stat-host/missing.bin", &status) == static_cast<int>(0x80020002u));
    Require(lstat_nid_postfix("/long-stat-host/missing.bin", &status) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelStat("/long-stat-host/", &status) == 0 && (status.st_mode & 0170000) == 0040000);
    const int opened = sceKernelOpen("/long-stat-host/payload.bin", 0, 0);
    char content[8]{};
    Require(opened >= 0 && sceKernelRead(opened, content, sizeof content) == 8 && std::memcmp(content, "metadata", 8) == 0 && sceKernelClose(opened) == 0);
    const int listed = sceKernelOpen("/long-stat-host/", 0x20000, 0);
    Require(listed >= 0);
    std::vector<char> longListing(4096);
    std::vector<std::string> longNames;
    for (int count = sceKernelGetdents(listed, longListing.data(), static_cast<int>(longListing.size())); count > 0;
         count = sceKernelGetdents(listed, longListing.data(), static_cast<int>(longListing.size()))) {
        for (int offset = 0; offset < count;) {
            std::uint16_t length = 0;
            std::memcpy(&length, longListing.data() + offset + 4, sizeof length);
            Require(length >= 8);
            longNames.emplace_back(longListing.data() + offset + 8);
            offset += length;
        }
    }
    std::sort(longNames.begin(), longNames.end());
    Require((longNames == std::vector<std::string>{".", "..", "payload.bin"}));
    Require(sceKernelClose(listed) == 0);
    RemovePathAlias_nid_no_patch("/long-stat-host");
    const auto extendedHost = ExtendedPath(deep).string();
    AddPathAlias_nid_no_patch("/long-stat-extended", extendedHost.c_str());
    Require(ResolvePath_nid_no_patch("/long-stat-extended/payload.bin").native().starts_with(L"\\\\?\\"));
    Require(sceKernelStat("/long-stat-extended/payload.bin", &status) == 0 && status.st_size == 8);
    Require(lstat_nid_postfix("/long-stat-extended/payload.bin", &status) == 0 && status.st_size == 8 &&
        (status.st_mode & 0170000) == 0100000);
    Require(sceKernelStat("/long-stat-extended/missing.bin", &status) == static_cast<int>(0x80020002u));
    Require(lstat_nid_postfix("/long-stat-extended/missing.bin", &status) == -1 && *__error_nid_postfix() == 2);
    RemovePathAlias_nid_no_patch("/long-stat-extended");
    Require(::DeleteFileW(ExtendedPath(file).c_str()) != 0);
    for (auto path = directories.rbegin(); path != directories.rend(); ++path)
        Require(::RemoveDirectoryW(ExtendedPath(*path).c_str()) != 0);
}

static void TestWindowsVerbatimPathLive() {
    auto root = std::filesystem::absolute(std::filesystem::temp_directory_path()).lexically_normal();
    if (root.filename().empty()) root = root.parent_path();
    root /= L"anyps5-verbatim-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(::CreateDirectoryW(root.c_str(), nullptr) != 0);
    const auto host = root.string();
    AddPathAlias_nid_no_patch("/verbatim-test", host.c_str());

    std::error_code error;
    const auto dosPath = NativeVerbatimPath_nid_no_patch(root / L"nul.txt", error);
    Require(!error);
    Require(dosPath.native().starts_with(L"\\\\?\\"));

    const auto dotPath = NativeVerbatimPath_nid_no_patch(root / L"file.", error);
    Require(!error);
    Require(dotPath.native().starts_with(L"\\\\?\\"));

    const auto spacePath = NativeVerbatimPath_nid_no_patch(root / L"file ", error);
    Require(!error);
    Require(spacePath.native().starts_with(L"\\\\?\\"));

    const auto normalPath = NativeVerbatimPath_nid_no_patch(root / L"regular.txt", error);
    Require(!error);
    Require(!normalPath.native().starts_with(L"\\\\?\\"));

    const auto alreadyVerbatim = NativeVerbatimPath_nid_no_patch(dosPath, error);
    Require(!error);
    Require(alreadyVerbatim == dosPath);

    const int fdDot = sceKernelOpen("/verbatim-test/file.", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdDot >= 0);
    sceKernelClose(fdDot);

    FileStat sbDot{};
    Require(sceKernelStat("/verbatim-test/file.", &sbDot) == 0);
    Require(sceKernelUnlink("/verbatim-test/file.") == 0);
    Require(sceKernelStat("/verbatim-test/file.", &sbDot) == static_cast<int>(0x80020002u));

    const int fdNul = sceKernelOpen("/verbatim-test/nul", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdNul >= 0);
    sceKernelClose(fdNul);

    FileStat sbNul{};
    Require(sceKernelStat("/verbatim-test/nul", &sbNul) == 0);
    Require(sceKernelUnlink("/verbatim-test/nul") == 0);
    Require(sceKernelStat("/verbatim-test/nul", &sbNul) == static_cast<int>(0x80020002u));

    const int fdPlain = sceKernelOpen("/verbatim-test/file", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdPlain >= 0);
    Require(sceKernelWrite(fdPlain, "A", 1) == 1);
    sceKernelClose(fdPlain);

    const int fdSibling = sceKernelOpen("/verbatim-test/file.", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdSibling >= 0);
    Require(sceKernelWrite(fdSibling, "BB", 2) == 2);
    sceKernelClose(fdSibling);

    FileStat sbPlain{}, sbSibling{};
    Require(sceKernelStat("/verbatim-test/file", &sbPlain) == 0);
    Require(sceKernelStat("/verbatim-test/file.", &sbSibling) == 0);
    Require(sbPlain.st_size == 1);
    Require(sbSibling.st_size == 2);
    Require(sceKernelUnlink("/verbatim-test/file") == 0);
    Require(sceKernelUnlink("/verbatim-test/file.") == 0);

    Require(sceKernelMkdir("/verbatim-test/d.", 0777) == 0);
    const int fdSave = sceKernelOpen("/verbatim-test/d./save", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdSave >= 0);
    sceKernelClose(fdSave);
    FileStat sbSave{};
    Require(sceKernelStat("/verbatim-test/d./save", &sbSave) == 0);
    Require(sceKernelUnlink("/verbatim-test/d./save") == 0);
    Require(sceKernelRmdir("/verbatim-test/d.") == 0);

    Require(mkdir_nid_postfix("/verbatim-test/posix_d.", 0777) == 0);
    const int fdPosixSave = open_nid_postfix("/verbatim-test/posix_d./save", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdPosixSave >= 0);
    close_nid_postfix(fdPosixSave);
    FileStat sbPosixSave{};
    Require(sceKernelStat("/verbatim-test/posix_d./save", &sbPosixSave) == 0);
    Require(unlink_nid_postfix("/verbatim-test/posix_d./save") == 0);
    Require(rmdir_nid_postfix("/verbatim-test/posix_d.") == 0);

    const int fdOrig = sceKernelOpen("/verbatim-test/orig.", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdOrig >= 0);
    sceKernelClose(fdOrig);
    Require(rename_nid_postfix("/verbatim-test/orig.", "/verbatim-test/renamed.") == 0);
    FileStat sbRename{};
    Require(sceKernelStat("/verbatim-test/orig.", &sbRename) == static_cast<int>(0x80020002u));
    Require(sceKernelStat("/verbatim-test/renamed.", &sbRename) == 0);
    Require(sceKernelRename("/verbatim-test/renamed.", "/verbatim-test/kernel_renamed.") == 0);
    Require(sceKernelStat("/verbatim-test/renamed.", &sbRename) == static_cast<int>(0x80020002u));
    Require(sceKernelStat("/verbatim-test/kernel_renamed.", &sbRename) == 0);
    Require(sceKernelUnlink("/verbatim-test/kernel_renamed.") == 0);

    const int fdReach = sceKernelOpen("/verbatim-test/reach.", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdReach >= 0);
    sceKernelClose(fdReach);
    Require(sceKernelCheckReachability("/verbatim-test/reach.") == 0);
    Require(sceKernelUnlink("/verbatim-test/reach.") == 0);
    Require(sceKernelCheckReachability("/verbatim-test/reach.") == static_cast<int>(0x80020002u));

    const int fdTrunc = sceKernelOpen("/verbatim-test/trunc.", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdTrunc >= 0);
    Require(sceKernelWrite(fdTrunc, "12345678", 8) == 8);
    sceKernelClose(fdTrunc);
    Require(sceKernelTruncate_nid_postfix("/verbatim-test/trunc.", 4) == 0);
    FileStat sbTrunc{};
    Require(sceKernelStat("/verbatim-test/trunc.", &sbTrunc) == 0);
    Require(sbTrunc.st_size == 4);
    Require(sceKernelChmod_nid_postfix("/verbatim-test/trunc.", 0644) == 0);
    Require(sceKernelUnlink("/verbatim-test/trunc.") == 0);

    Require(sceKernelMkdir("/verbatim-test/aux.dir", 0777) == 0);
    const int fdAux = sceKernelOpen("/verbatim-test/aux.dir/file", SCE_KERNEL_O_CREAT | SCE_KERNEL_O_RDWR, 0666);
    Require(fdAux >= 0);
    sceKernelClose(fdAux);
    Require(sceKernelUnlink("/verbatim-test/aux.dir/file") == 0);
    Require(sceKernelRmdir("/verbatim-test/aux.dir") == 0);

    const auto rootLength = root.native().size();
    if (rootLength + 2 <= 250) {
        const std::string dir250Name(250 - rootLength - 1, 'd');
        const std::string dir250Guest = "/verbatim-test/" + dir250Name;
        Require(sceKernelMkdir(dir250Guest.c_str(), 0777) == 0);
        Require(sceKernelRmdir(dir250Guest.c_str()) == 0);
    }

    RemovePathAlias_nid_no_patch("/verbatim-test");
    ::RemoveDirectoryW(root.c_str());
}

static void TestWindowsVerbatimUncPath() {
    std::error_code error;
    const auto absolute = WindowsAbsolutePath_nid_no_patch(LR"(\\server\share\data\..\levels)", error);
    Require(!error);
    Require(absolute.native() == LR"(\\server\share\levels)");
    const auto clamped = WindowsAbsolutePath_nid_no_patch(LR"(\\server\share\..\..\levels)", error);
    Require(!error);
    Require(clamped.native() == LR"(\\server\share\levels)");
    const auto share = WindowsAbsolutePath_nid_no_patch(L"//server/share", error);
    Require(!error);
    Require(share.native() == LR"(\\server\share)");
    const auto clampedVerbatim = NativeVerbatimPath_nid_no_patch(LR"(\\server\share\..\levels\intro)", error);
    Require(!error);
    Require(clampedVerbatim.native() == LR"(\\server\share\levels\intro)");
    const auto driveRelative = WindowsAbsolutePath_nid_no_patch(L"C:levels", error);
    Require(!error);
    Require(driveRelative.is_absolute() && driveRelative.filename() == L"levels");
    Require(WindowsAbsolutePath_nid_no_patch(L"", error).empty() && error);
    error.clear();
    const auto plain = NativeVerbatimPath_nid_no_patch(LR"(\\server\share\data\..\levels\intro)", error);
    Require(!error);
    Require(plain.native() == LR"(\\server\share\levels\intro)");
    const auto forward = NativeVerbatimPath_nid_no_patch(L"//server/share/levels/intro", error);
    Require(!error);
    Require(forward.native() == LR"(\\server\share\levels\intro)");
    const auto device = NativeVerbatimPath_nid_no_patch(LR"(\\server\share\nul.txt)", error);
    Require(!error);
    Require(device.native() == LR"(\\?\UNC\server\share\nul.txt)");
    const std::wstring component(120, L'a');
    const auto longPath = NativeVerbatimPath_nid_no_patch(LR"(\\server\share\)" + component + L"\\" + component, error);
    Require(!error);
    Require(longPath.native() == LR"(\\?\UNC\server\share\)" + component + L"\\" + component);
}
#endif

static void TestWindowsVerbatimPath() {
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("nul")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("NUL")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("con")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("CON")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("prn")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("PRN")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("aux")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("AUX")));
    for (char digit = '1'; digit <= '9'; ++digit) {
        Require(IsDosDeviceStem_nid_no_patch(std::string("com") + digit));
        Require(IsDosDeviceStem_nid_no_patch(std::string("COM") + digit));
        Require(IsDosDeviceStem_nid_no_patch(std::string("lpt") + digit));
        Require(IsDosDeviceStem_nid_no_patch(std::string("LPT") + digit));
    }
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("com\xC2\xB9")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("COM\xC2\xB9")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("com\xC2\xB2")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("COM\xC2\xB2")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("com\xC2\xB3")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("COM\xC2\xB3")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("lpt\xC2\xB9")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("LPT\xC2\xB9")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("lpt\xC2\xB2")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("LPT\xC2\xB2")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("lpt\xC2\xB3")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("LPT\xC2\xB3")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"com\u00b9")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"COM\u00b9")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"com\u00b2")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"COM\u00b2")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"com\u00b3")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"COM\u00b3")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"lpt\u00b9")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"LPT\u00b9")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"lpt\u00b2")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"LPT\u00b2")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"lpt\u00b3")));
    Require(IsDosDeviceStem_nid_no_patch(std::wstring_view(L"LPT\u00b3")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("com\xC2\xB4")));
    Require(!IsDosDeviceStem_nid_no_patch(std::wstring_view(L"com\u00b4")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("conin$")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("CONIN$")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("conout$")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("CONOUT$")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("con. ")));
    Require(IsDosDeviceStem_nid_no_patch(std::string_view("nul  ")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("null")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("conflict")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("auxiliary")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("com10")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("lpt10")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("regular")));
    Require(!IsDosDeviceStem_nid_no_patch(std::string_view("clock$")));

    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("nul")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("nul.txt")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("NUL.TXT")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("con.dat")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("aux.bin")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("com1.log")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("lpt9.out")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("conin$.txt")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("CONOUT$.dat")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("con .txt")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("file.")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("file ")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("name.txt.")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("name.txt ")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("...")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("com\xC2\xB9.txt")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("LPT\xC2\xB3.out")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"COM\u00b9.txt")));
    Require(ComponentNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"LPT\u00b3.log")));

    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view(".")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("..")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("regular.txt")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("file.nul")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view(".nul")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("null.txt")));
    Require(!ComponentNeedsVerbatimPrefix_nid_no_patch(std::string_view("conflict.dat")));

    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\title\nul)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\title\nul.txt)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\title\file.)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\title\file )")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\nul\save.dat)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\dir.\save.dat)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\dir \save.dat)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(\\server\share\nul)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(\\server\share\file.)")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:/games/title/nul")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:/games/title/file.")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("//server/share/nul")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:nul")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:file.")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:file ")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"COM\u00b9.txt")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"LPT\u00b3.log")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:/games/title/com\xC2\xB9.txt")));
    Require(PathNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"C:/games/title/COM\u00b9.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(C:\games\title\file.txt)")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(\\server\share\file.txt)")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:/games/title/file.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("//server/share/file.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:file.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("C:/games/title/com10.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::wstring_view(L"C:/games/title/COM10.txt")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(\\?\C:\games\title\nul)")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view(R"(\\.\C:\games\title\nul)")));
    Require(!PathNeedsVerbatimPrefix_nid_no_patch(std::string_view("//?/C:/games/title/nul")));

    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(C:\games\title\nul)")) == R"(\\?\C:\games\title\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string("C:/games/title/nul")) == R"(\\?\C:\games\title\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(C:\games\title\file.)")) == R"(\\?\C:\games\title\file.)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string("C:/games/title/file.")) == R"(\\?\C:\games\title\file.)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(C:\games\title\file )")) == R"(\\?\C:\games\title\file )");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(\\server\share\nul)")) == R"(\\?\UNC\server\share\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string("//server/share/nul")) == R"(\\?\UNC\server\share\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(\\server\share\file.)")) == R"(\\?\UNC\server\share\file.)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(\\?\C:\games\title\nul)")) == R"(\\?\C:\games\title\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string(R"(\\?\UNC\server\share\nul)")) == R"(\\?\UNC\server\share\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::string("//?/C:/games/title/nul")) == R"(\\?\C:\games\title\nul)");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::wstring(L"C:\\games\\title\\nul")) == L"\\\\?\\C:\\games\\title\\nul");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::wstring(L"C:/games/title/nul")) == L"\\\\?\\C:\\games\\title\\nul");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::wstring(L"\\\\server\\share\\nul")) == L"\\\\?\\UNC\\server\\share\\nul");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::wstring(L"//server/share/nul")) == L"\\\\?\\UNC\\server\\share\\nul");
    Require(FormatVerbatimWindowsPath_nid_no_patch(std::wstring(L"\\\\?\\C:\\games\\title\\nul")) == L"\\\\?\\C:\\games\\title\\nul");

    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\file.txt)")) == R"(C:\games\title\file.txt)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\nul)")) == R"(\\?\C:\games\title\nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("C:/games/title/nul")) == R"(\\?\C:\games\title\nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\con.dat)")) == R"(\\?\C:\games\title\con.dat)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\aux.bin)")) == R"(\\?\C:\games\title\aux.bin)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\com1.log)")) == R"(\\?\C:\games\title\com1.log)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\lpt9.out)")) == R"(\\?\C:\games\title\lpt9.out)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\file.)")) == R"(\\?\C:\games\title\file.)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("C:/games/title/file.")) == R"(\\?\C:\games\title\file.)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\file )")) == R"(\\?\C:\games\title\file )");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(\\server\share\nul)")) == R"(\\?\UNC\server\share\nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("//server/share/nul")) == R"(\\?\UNC\server\share\nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(\\server\share\file.)")) == R"(\\?\UNC\server\share\file.)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("C:nul")) == R"(\\?\C:nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("C:file.")) == R"(\\?\C:file.)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::wstring_view(L"COM\u00b9.txt")) == L"\\\\?\\COM\u00b9.txt");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::wstring_view(L"LPT\u00b3.log")) == L"\\\\?\\LPT\u00b3.log");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view("C:/games/title/com\xC2\xB9.txt")) == R"(\\?\C:\games\title\com)" "\xC2\xB9.txt");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::wstring_view(L"C:/games/title/COM\u00b9.txt")) == L"\\\\?\\C:\\games\\title\\COM\u00b9.txt");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\null.txt)")) == R"(C:\games\title\null.txt)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\file.nul)")) == R"(C:\games\title\file.nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(C:\games\title\com10.txt)")) == R"(C:\games\title\com10.txt)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(\\?\C:\games\title\nul)")) == R"(\\?\C:\games\title\nul)");
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(R"(\\?\UNC\server\share\nul)")) == R"(\\?\UNC\server\share\nul)");
    const std::string path247 = "C:\\" + std::string(232, 'a') + "\\regular.txt";
    Require(path247.size() == 247);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path247)) == path247);
    const std::string path248 = "C:\\" + std::string(233, 'a') + "\\regular.txt";
    Require(path248.size() == 248);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path248)) == R"(\\?\)" + path248);
    const std::string path259 = "C:\\" + std::string(244, 'a') + "\\regular.txt";
    Require(path259.size() == 259);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path259)) == R"(\\?\)" + path259);
    const std::string path260 = "C:\\" + std::string(245, 'a') + "\\regular.txt";
    Require(path260.size() == 260);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path260)) == R"(\\?\)" + path260);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path248), WindowsMaxPathLength) == path248);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(path260), WindowsMaxPathLength) == R"(\\?\)" + path260);
    const std::wstring wPath247 = L"C:\\" + std::wstring(232, L'a') + L"\\regular.txt";
    Require(wPath247.size() == 247);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::wstring_view(wPath247)) == wPath247);
    const std::wstring wPath248 = L"C:\\" + std::wstring(233, L'a') + L"\\regular.txt";
    Require(wPath248.size() == 248);
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::wstring_view(wPath248)) == L"\\\\?\\" + wPath248);
    const std::string longPath = "C:\\" + std::string(300, 'a') + "\\regular.txt";
    Require(MakeVerbatimWindowsPathForTest_nid_no_patch(std::string_view(longPath)) == R"(\\?\)" + longPath);

#ifdef _WIN32
    TestWindowsVerbatimPathLive();
#endif
}

#ifdef __linux__
static int DirectoryOpens(int watch) {
    alignas(inotify_event) char buffer[4096];
    int opens = 0;
    for (ssize_t size; (size = read(watch, buffer, sizeof buffer)) > 0;) {
        for (char* event = buffer; event < buffer + size; event += sizeof(inotify_event) + reinterpret_cast<inotify_event*>(event)->len)
            if (reinterpret_cast<inotify_event*>(event)->mask & IN_OPEN) ++opens;
    }
    return opens;
}

static void TestMissingPathListsDirectoryOnce() {
    const auto root = std::filesystem::path("anyps5-missing-listing-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root));
    { std::ofstream file(root / "present.txt"); file << "present"; }
    const int watch = inotify_init1(IN_NONBLOCK);
    Require(watch >= 0 && inotify_add_watch(watch, root.c_str(), IN_OPEN | IN_CLOSE_NOWRITE) >= 0);
    const auto missing = (root / "Missing.txt").generic_string();
    FileStat status{};
    Require(sceKernelStat(missing.c_str(), &status) == static_cast<int>(0x80020002u) && DirectoryOpens(watch) == 1);
    Require(sceKernelCheckReachability(missing.c_str()) == static_cast<int>(0x80020002u) && DirectoryOpens(watch) == 1);
    Require(sceKernelOpen(missing.c_str(), 0, 0) == static_cast<int>(0x80020002u) && DirectoryOpens(watch) == 1);
    close(watch);
    { std::ofstream file(root / "plugin.prx.guest.prx"); file << "lower"; }
    { std::ofstream file(root / "Plugin.prx.guest.prx"); file << "upper"; }
    Require(sceKernelStat((root / "PLUGIN.prx").generic_string().c_str(), &status) == static_cast<int>(0x80020002u));
    std::filesystem::remove_all(root);
}
#endif

static void CheckNmount() {
    char fstype[] = "fstype";
    char fspath[] = "fspath";
    char errmsg[] = "errmsg";
    char nofstype[] = "nofstype";
    char readonly[] = "ro";
    char ufs[] = "ufs";
    char unterminated[] = {'u', 'f', 's'};
    char mnt[] = "/mnt";
    const auto fails = [](std::vector<KernelIovec> vectors, int error, int flags = 0) {
        *__error_nid_postfix() = 0;
        Require(nmount_nid_postfix(vectors.data(), static_cast<unsigned int>(vectors.size()), flags) == -1 && *__error_nid_postfix() == error);
    };
    const KernelIovec typeName{fstype, sizeof(fstype)};
    const KernelIovec typeValue{ufs, sizeof(ufs)};
    const KernelIovec pathName{fspath, sizeof(fspath)};
    const KernelIovec pathValue{mnt, sizeof(mnt)};
    const std::vector<KernelIovec> good{typeName, typeValue, pathName, pathValue};
    for (const int flags : {0, 1, 0x4000, 0x10000, -1}) fails(good, 1, flags);
    fails({typeName, typeValue, pathName, pathValue, {readonly, sizeof(readonly)}, {nullptr, 0}}, 1);
    fails({pathName, pathValue, typeName, typeValue}, 1);

    const KernelIovec none{nullptr, 0};
    *__error_nid_postfix() = 0;
    Require(nmount_nid_postfix(good.data(), 0, 0) == -1 && *__error_nid_postfix() == 22);
    Require(nmount_nid_postfix(good.data(), 2, 0) == -1 && *__error_nid_postfix() == 22);
    Require(nmount_nid_postfix(good.data(), 3, 0) == -1 && *__error_nid_postfix() == 22);
    Require(nmount_nid_postfix(nullptr, 5, 0) == -1 && *__error_nid_postfix() == 22);
    Require(nmount_nid_postfix(nullptr, 1026, 0) == -1 && *__error_nid_postfix() == 22);
    Require(nmount_nid_postfix(nullptr, 4, 0) == -1 && *__error_nid_postfix() == 14);
    Require(nmount_nid_postfix(reinterpret_cast<const KernelIovec*>(0x10), 4, 0) == -1 && *__error_nid_postfix() == 14);
    Require(nmount_nid_postfix(nullptr, 1024, 0) == -1 && *__error_nid_postfix() == 14);

    fails({{nullptr, sizeof(fstype)}, typeValue, pathName, pathValue}, 14);
    fails({{reinterpret_cast<void*>(0x10), sizeof(fstype)}, typeValue, pathName, pathValue}, 14);
    fails({typeName, {nullptr, sizeof(ufs)}, pathName, pathValue}, 14);
    fails({typeName, {reinterpret_cast<void*>(0x10), sizeof(ufs)}, pathName, pathValue}, 14);
    fails({typeName, typeValue, pathName, {reinterpret_cast<void*>(0x10), sizeof(mnt)}}, 14);
    fails({{fstype, sizeof(fstype) - 1}, typeValue, pathName, pathValue}, 22);
    fails({none, typeValue, pathName, pathValue}, 22);
    fails({{nullptr, 65537}, typeValue, pathName, pathValue}, 22);
    fails({typeName, {ufs, 65537}, pathName, pathValue}, 22);
    fails({{reinterpret_cast<void*>(0x10), 5}, typeValue, pathName, pathValue}, 14);
    fails({{fstype, sizeof(fstype) - 1}, {reinterpret_cast<void*>(0x10), 4}, pathName, pathValue}, 22);

    fails({pathName, pathValue, none, none}, 22);
    fails({typeName, none, pathName, pathValue}, 22);
    fails({typeName, {unterminated, sizeof(unterminated)}, pathName, pathValue}, 22);
    fails({typeName, typeValue, pathName, none}, 22);
    fails({typeName, typeValue, pathName, {unterminated, sizeof(unterminated)}}, 22);
    fails({typeName, typeValue, {nofstype, sizeof(nofstype)}, none, pathName, pathValue}, 22);
    fails({typeName, typeValue, pathName, pathValue, {nofstype, sizeof(nofstype)}, none}, 22);
    fails({{nofstype, sizeof(nofstype)}, none, typeName, typeValue, pathName, pathValue}, 1);
    fails({typeName, {unterminated, sizeof(unterminated)}, typeName, typeValue, pathName, pathValue}, 1);
    char nonofstype[] = "nonofstype";
    fails({typeName, typeValue, {nofstype, sizeof(nofstype)}, none, {nonofstype, sizeof(nonofstype)}, none, pathName, pathValue}, 1);
    fails({typeName, typeValue, typeName, {unterminated, sizeof(unterminated)}, pathName, pathValue}, 22);

    std::string fifteen(15, 'f');
    std::string sixteen(16, 'f');
    std::string path87(87, 'p');
    std::string path88(88, 'p');
    fails({typeName, {fifteen.data(), fifteen.size() + 1}, pathName, pathValue}, 1);
    fails({typeName, {sixteen.data(), sixteen.size() + 1}, pathName, pathValue}, 63);
    fails({typeName, typeValue, pathName, {path87.data(), path87.size() + 1}}, 1);
    fails({typeName, typeValue, pathName, {path88.data(), path88.size() + 1}}, 63);

    std::vector<char> large(65421, 'x');
    large.back() = '\0';
    fails({pathName, pathValue, typeName, {large.data(), large.size()}}, 63);
    large.push_back('\0');
    fails({pathName, pathValue, typeName, {large.data(), large.size()}}, 22);

    char message[32];
    std::memset(message, 'x', sizeof(message));
    fails({{errmsg, sizeof(errmsg)}, {message, sizeof(message)}, pathName, pathValue}, 22);
    char expected[sizeof(message)]{};
    std::memcpy(expected, "Invalid fstype", sizeof("Invalid fstype"));
    Require(std::memcmp(message, expected, sizeof(message)) == 0);
    std::memset(message, 'x', sizeof(message));
    fails({{errmsg, sizeof(errmsg)}, {message, sizeof(message)}, typeName, typeValue}, 22);
    std::memset(expected, 0, sizeof(expected));
    std::memcpy(expected, "Invalid fspath", sizeof("Invalid fspath"));
    Require(std::memcmp(message, expected, sizeof(message)) == 0);
    char shortMessage[8];
    std::memset(shortMessage, 'x', sizeof(shortMessage));
    fails({{errmsg, sizeof(errmsg)}, {shortMessage, sizeof(shortMessage)}, pathName, pathValue}, 22);
    Require(std::memcmp(shortMessage, "Invalid ", 8) == 0);
    std::memset(message, 'x', sizeof(message));
    fails({{errmsg, sizeof(errmsg)}, {message, sizeof(message)}, typeName, typeValue, pathName, pathValue}, 1);
    for (const char value : message) Require(value == 'x');
    fails({{errmsg, sizeof(errmsg)}, none, pathName, pathValue}, 22);
    fails({{errmsg, sizeof(errmsg)}, {reinterpret_cast<void*>(0x10), 8}, pathName, pathValue}, 14);
}

static void TestPathResolutionKeepsErrno() {
    const auto root = std::filesystem::absolute("anyps5-resolution-errno-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directories(root));
    AddPathAlias_nid_no_patch("/resolution-errno", root.string().c_str());
    constexpr int Untouched = 71;
    errno = Untouched;
    static_cast<void>(ResolvePath_nid_no_patch("/resolution-errno/path.bin"));
    Require(errno == Untouched);
    static_cast<void>(ResolvePathOrRelinkedModule_nid_no_patch("/resolution-errno/module.bin"));
    Require(errno == Untouched);
    static_cast<void>(ResolveArchivedPath_nid_no_patch("/resolution-errno/archived.bin", false));
    Require(errno == Untouched);
    static_cast<void>(ResolveDiskPath_nid_no_patch("/resolution-errno/disk.bin"));
    Require(errno == Untouched);
    auto* stream = fopen_nid_postfix("/resolution-errno/stream.bin", "w");
    Require(stream != nullptr && errno == Untouched);
    Require(fclose_nid_postfix(stream) == 0);
    errno = Untouched;
    auto* directory = fopen_nid_postfix("/resolution-errno", "r");
    Require(directory != nullptr && errno == Untouched);
    Require(fclose_nid_postfix(directory) == 0);
    RemovePathAlias_nid_no_patch("/resolution-errno");
    std::filesystem::remove_all(root);
}

int main() {
    TestParentTraversal();
    TestRelinkedModuleNames();
    TestRelinkedModuleNameCase();
    TestOriginalGuestModulePreference();
    TestWindowsVerbatimPath();
    TestPathResolutionKeepsErrno();
#ifdef _WIN32
    TestWindowsVerbatimUncPath();
    TestCaseSensitiveHostDirectory();
    TestLongHostPathStat();
#endif
#ifdef __linux__
    TestMissingPathListsDirectoryOnce();
#endif
    Require(chmod_nid_postfix(nullptr, 0600) == -1 && *__error_nid_postfix() == 14);
    Require(sceKernelChmod_nid_postfix(nullptr, 0600) == static_cast<int>(0x8002000eu));
    Require(chmod_nid_postfix("", 0600) == -1 && *__error_nid_postfix() == 2);
    Require(chmod_nid_postfix("anyps5_missing_chmod_path", 0600) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelChmod_nid_postfix("anyps5_missing_chmod_path", 0600) == static_cast<int>(0x80020002u));
    Require(sceKernelStat("anyps5_missing_chmod_path", nullptr) == static_cast<int>(0x80020002u));
    Require(sceKernelStat(".", nullptr) == static_cast<int>(0x8002000eu));
    Require(sceKernelDebugOutText(-1, "text") == static_cast<int>(0x80020016u));
    std::uint64_t throttling[4] = {1, 2, 3, 4};
    static int throttlingHostWrites = 0;
    const auto throttlingHook = [](std::uintptr_t, std::size_t) {
        ++throttlingHostWrites;
        errno = 99;
    };
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(throttlingHook);
    errno = 71;
    *__error_nid_postfix() = 71;
    Require(sceKernelWriteThrottlingStatus(throttling) == static_cast<int>(0x80020003u));
    Require(throttlingHostWrites > 0);
    Require(errno == 71 && *__error_nid_postfix() == 71);
    Require(throttling[0] == 1 && throttling[1] == 2 && throttling[2] == 3 && throttling[3] == 4);
    Require(sceKernelWriteThrottlingStatus(nullptr) == static_cast<int>(0x80020016u));
    throttlingHostWrites = 0;
    errno = 71;
    *__error_nid_postfix() = 71;
    Require(sceKernelWriteThrottlingStatus(reinterpret_cast<std::uint64_t*>(0x10)) == static_cast<int>(0x8002000eu));
    Require(throttlingHostWrites > 0);
    Require(errno == 71 && *__error_nid_postfix() == 71);
#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t roSize = sysInfo.dwPageSize;
    void* const roPage = VirtualAlloc(nullptr, roSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr);
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, roSize, PAGE_READONLY, &oldProtect) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const std::size_t roSize = static_cast<std::size_t>(pageSize);
    void* const roPage = mmap(nullptr, roSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED);
#endif
    throttlingHostWrites = 0;
    errno = 71;
    *__error_nid_postfix() = 71;
    Require(sceKernelWriteThrottlingStatus(static_cast<std::uint64_t*>(roPage)) == static_cast<int>(0x8002000eu));
    Require(throttlingHostWrites > 0);
    Require(errno == 71 && *__error_nid_postfix() == 71);
#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(roPage, roSize) == 0);
#endif
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(sceKernelDebugOutText(0, nullptr) == static_cast<int>(0x8002000eu));
    Require(sceKernelDebugOutText(0, reinterpret_cast<const char*>(0x10)) == static_cast<int>(0x8002000eu));
    auto* captured = TemporaryFile::Open();
    Require(captured != nullptr);
#ifdef _WIN32
    const int saved = ::_dup(::_fileno(stderr));
    Require(saved >= 0 && ::_dup2(::_fileno(captured), ::_fileno(stderr)) == 0);
#else
    const int saved = ::dup(::fileno(stderr));
    Require(saved >= 0 && ::dup2(::fileno(captured), ::fileno(stderr)) == ::fileno(stderr));
#endif
    const int debugResult = sceKernelDebugOutText(3, "%s%d literal\n");
#ifdef _WIN32
    Require(::_dup2(saved, ::_fileno(stderr)) == 0 && ::_close(saved) == 0);
#else
    Require(::dup2(saved, ::fileno(stderr)) == ::fileno(stderr) && ::close(saved) == 0);
#endif
    Require(debugResult == 0);
    std::rewind(captured);
    char debugText[64]{};
    Require(std::fread(debugText, 1, sizeof(debugText), captured) == 23);
    Require(std::strcmp(debugText, "[debug:3] %s%d literal\n") == 0);
    Require(std::fclose(captured) == 0);
    Require(pipe_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 14);
    int descriptors[2] = {-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0 && descriptors[0] >= 0 && descriptors[1] >= 0);
    const char payload[] = {'A', '\0', '\r', '\n', '\x1a', 'Z'};
    Require(write_nid_postfix(descriptors[1], payload, sizeof(payload)) == sizeof(payload));
    Require(close_nid_postfix(descriptors[1]) == 0);
    char received[sizeof(payload)]{};
    Require(read_nid_postfix(descriptors[0], received, sizeof(received)) == sizeof(received));
    Require(std::memcmp(received, payload, sizeof(payload)) == 0);
    Require(read_nid_postfix(descriptors[0], received, sizeof(received)) == 0);
    {
        int unseekable[2] = {-1, -1};
        Require(pipe_nid_postfix(unseekable) == 0 && write_nid_postfix(unseekable[1], "pipe", 4) == 4);
        for (const int end : unseekable) {
            for (int whence = 0; whence < 3; ++whence) {
                Require(lseek_nid_postfix(end, 0, whence) == -1 && *__error_nid_postfix() == 29);
                Require(sceKernelLseek(end, 1, whence) == static_cast<int>(0x8002001du));
                Require(lseek_nid_postfix(end, -1, whence) == -1 && *__error_nid_postfix() == 29);
                Require(sceKernelLseek(end, -100, whence) == static_cast<int>(0x8002001du));
            }
            for (const int whence : {-1, 3, 4, 5}) {
                Require(lseek_nid_postfix(end, 0, whence) == -1 && *__error_nid_postfix() == 29);
                Require(sceKernelLseek(end, 0, whence) == static_cast<int>(0x8002001du));
            }
        }
        char piped[8]{};
        Require(read_nid_postfix(unseekable[0], piped, sizeof(piped)) == 4 && std::memcmp(piped, "pipe", 4) == 0);
        Require(close_nid_postfix(unseekable[0]) == 0 && close_nid_postfix(unseekable[1]) == 0);
        Require(lseek_nid_postfix(unseekable[0], 0, 1) == -1 && *__error_nid_postfix() == 9);
    }
    {
        std::filesystem::remove("creat_probe.bin");
        int created = creat_nid_postfix("creat_probe.bin", 0644);
        Require(created >= 0 && write_nid_postfix(created, "abc", 3) == 3);
        Require(close_nid_postfix(created) == 0 && std::filesystem::file_size("creat_probe.bin") == 3);
        created = creat_nid_postfix("creat_probe.bin", 0644);
        Require(created >= 0 && close_nid_postfix(created) == 0 && std::filesystem::file_size("creat_probe.bin") == 0);
        Require(std::filesystem::remove("creat_probe.bin"));
    }
    {
        int ends[2] = {-1, -1};
        Require(pipe_nid_postfix(ends) == 0 && write_nid_postfix(ends[1], "abc", 3) == 3);
        for (const int end : ends) {
            Require(sceKernelFtruncate(end, 0) == static_cast<int>(0x80020016u) && sceKernelFtruncate(end, 8) == static_cast<int>(0x80020016u));
        }
        char kept[4]{};
        Require(read_nid_postfix(ends[0], kept, sizeof(kept)) == 3 && std::memcmp(kept, "abc", 3) == 0);
        Require(close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0);
        for (const char* name : {".", "/dev/urandom"}) {
            const int opened = open_nid_postfix(name, 0, 0);
            Require(opened >= 0 && sceKernelFtruncate(opened, 0) == static_cast<int>(0x80020016u) && close_nid_postfix(opened) == 0);
        }
    }
    Require(close_nid_postfix(descriptors[0]) == 0);
    auto* hostCapture = TemporaryFile::Open();
    Require(hostCapture != nullptr && pipe_nid_postfix(descriptors) == 0);
#ifdef _WIN32
    const int hostError = ::_dup(2);
    Require(hostError >= 0 && ::_dup2(::_fileno(hostCapture), 2) == 0);
#else
    const int hostError = ::dup(2);
    Require(hostError >= 0 && ::dup2(::fileno(hostCapture), 2) == 2);
#endif
    Require(dup2_nid_postfix(descriptors[1], 2) == 2);
    Require(sceKernelDebugOutText(1, "kept\n") == 0);
    Require(write_nid_postfix(2, "P", 1) == 1);
#ifdef _WIN32
    Require(::_dup2(hostError, 2) == 0 && ::_close(hostError) == 0);
#else
    Require(::dup2(hostError, 2) == 2 && ::close(hostError) == 0);
#endif
    Require(close_nid_postfix(descriptors[1]) == 0);
    Require(read_nid_postfix(descriptors[0], received, sizeof(received)) == 1 && received[0] == 'P');
    Require(close_nid_postfix(descriptors[0]) == 0);
    std::rewind(hostCapture);
    Require(std::fread(debugText, 1, sizeof(debugText), hostCapture) == 15 && std::memcmp(debugText, "[debug:1] kept\n", 15) == 0);
    Require(std::fclose(hostCapture) == 0);
#ifdef _WIN32
    for (const bool reopen : {false, true}) {
        auto* hostCapture = TemporaryFile::Open();
        const int hostError = ::_dup(2);
        Require(hostCapture != nullptr && hostError >= 0);
        int redirect[2] = {-1, -1};
        Require(reopen || pipe_nid_postfix(redirect) == 0);
        const bool captured = ::_dup2(::_fileno(hostCapture), 2) == 0 && SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(::_get_osfhandle(2)));
        const bool redirected = reopen ? freopen_nid_postfix("stderr_probe.txt", "w", &_Stderr_nid_postfix) == &_Stderr_nid_postfix : dup2_nid_postfix(redirect[1], 2) == 2;
        const HANDLE kept = GetStdHandle(STD_ERROR_HANDLE);
        DWORD count = 0;
        const bool separate = kept != reinterpret_cast<HANDLE>(::_get_osfhandle(2)) && WriteFile(kept, "kept", 4, &count, nullptr) && count == 4;
        const bool written = write_nid_postfix(2, "G", 1) == 1;
        const bool restored = ::_dup2(hostError, 2) == 0 && ::_close(hostError) == 0 && SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(::_get_osfhandle(2)));
        Require(captured && redirected && separate && written && restored && CloseHandle(kept));
        std::rewind(hostCapture);
        char keptText[8]{};
        Require(std::fread(keptText, 1, sizeof(keptText), hostCapture) == 4 && std::memcmp(keptText, "kept", 4) == 0);
        Require(std::fclose(hostCapture) == 0);
        char guestText = 0;
        if (reopen) {
            Require(std::filesystem::file_size("stderr_probe.txt") == 1 && std::filesystem::remove("stderr_probe.txt"));
        } else {
            Require(close_nid_postfix(redirect[1]) == 0 && read_nid_postfix(redirect[0], &guestText, 1) == 1 && guestText == 'G');
            Require(close_nid_postfix(redirect[0]) == 0);
        }
    }
#endif
    const auto root = std::filesystem::path("anyps5-filesystem-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(mkdir_nid_postfix(root.string().c_str(), 0700) == 0);
    Require(mkdir_nid_postfix(root.string().c_str(), 0700) == -1 && *__error_nid_postfix() == 17);
    for (const char* openMode : {"w", "wb", "r+", "a"}) {
        Require(fopen_nid_postfix(root.string().c_str(), openMode) == nullptr && *__error_nid_postfix() == 21);
    }
    for (const char* openMode : {"r", "rb", "w", "r+", "a"}) {
        *__error_nid_postfix() = 0;
        Require(fopen_nid_postfix("", openMode) == nullptr && *__error_nid_postfix() == 2);
    }
    {
        FileStream* emptyNameStream = nullptr;
        Require(fopen_s_nid_postfix(&emptyNameStream, "", "r") == 2 && emptyNameStream == nullptr);
    }
    {
        const auto listed = root / "listed.txt";
        std::ofstream(listed, std::ios::binary) << "listed";
        Require(fopen_nid_postfix(listed.string().c_str(), "wx") == nullptr && *__error_nid_postfix() == 17);
        for (const char* invalidMode : {"z", "", "q"}) {
            *__error_nid_postfix() = 0;
            Require(fopen_nid_postfix(listed.string().c_str(), invalidMode) == nullptr && *__error_nid_postfix() == 22);
        }
        auto* readWrite = fopen_nid_postfix(listed.string().c_str(), "rw");
        char word[8] = {};
        Require(readWrite != nullptr && fread_nid_postfix(word, 1, 6, readWrite) == 6 && std::string(word) == "listed");
        Require(fclose_nid_postfix(readWrite) == 0);
        for (const char* openMode : {"r", "rb", "re"}) {
            auto* directoryStream = fopen_nid_postfix(root.string().c_str(), openMode);
            Require(directoryStream != nullptr);
            const int directoryDescriptor = fileno_nid_postfix(directoryStream);
            FileStat directoryStatus{};
            Require(directoryDescriptor >= 0 && sceKernelFstat(directoryDescriptor, &directoryStatus) == 0 && (directoryStatus.st_mode & 0170000) == 0040000);
            Require(feof_nid_postfix(directoryStream) == 0 && ferror_nid_postfix(directoryStream) == 0 && fflush_nid_postfix(directoryStream) == 0);
            char unread[8] = {};
            int scanned = 0;
            *__error_nid_postfix() = 0;
            Require(fread_nid_postfix(unread, 1, sizeof(unread), directoryStream) == 0 && *__error_nid_postfix() == 21);
            Require(ferror_nid_postfix(directoryStream) != 0 && feof_nid_postfix(directoryStream) == 0);
            clearerr_nid_postfix(directoryStream);

            Require(ferror_nid_postfix(directoryStream) == 0);
            *__error_nid_postfix() = 0;
            Require(fgetc_nid_postfix(directoryStream) == -1 && *__error_nid_postfix() == 21 && ferror_nid_postfix(directoryStream) != 0);
            clearerr_nid_postfix(directoryStream);

            *__error_nid_postfix() = 0;
            Require(fgets_nid_postfix(unread, sizeof(unread), directoryStream) == nullptr && *__error_nid_postfix() == 21 && ferror_nid_postfix(directoryStream) != 0);
            clearerr_nid_postfix(directoryStream);

            *__error_nid_postfix() = 0;
            Require(fscanf_nid_postfix(directoryStream, "%d", &scanned) == -1 && *__error_nid_postfix() == 21 && ferror_nid_postfix(directoryStream) != 0);
            clearerr_nid_postfix(directoryStream);

            *__error_nid_postfix() = 0;
            Require(fscanf_s_nid_postfix(directoryStream, "%d", &scanned) == -1 && *__error_nid_postfix() == 21 && ferror_nid_postfix(directoryStream) != 0);
            clearerr_nid_postfix(directoryStream);

            Require(fseek_nid_postfix(directoryStream, 0, 0) == 0 && ftell_nid_postfix(directoryStream) == 0);
            *__error_nid_postfix() = 0;
            Require(fputc_nid_postfix('x', directoryStream) == -1 && *__error_nid_postfix() == 0 && ferror_nid_postfix(directoryStream) != 0);
            Require(fclose_nid_postfix(directoryStream) == 0);
#ifdef _WIN32
            const int reused = open_nid_postfix(listed.string().c_str(), 0, 0);
            char text[6]{};
            Require(reused == directoryDescriptor && read_nid_postfix(reused, text, sizeof(text)) == 6 && std::memcmp(text, "listed", 6) == 0);
            Require(close_nid_postfix(reused) == 0);
#endif
        }
        auto* reopened = fopen_nid_postfix(listed.string().c_str(), "r");
        Require(reopened != nullptr && freopen_nid_postfix(root.string().c_str(), "r", reopened) == reopened);
        FileStat reopenedStatus{};
        Require(sceKernelFstat(fileno_nid_postfix(reopened), &reopenedStatus) == 0 && (reopenedStatus.st_mode & 0170000) == 0040000);
        char reopenedText[8] = {};
        *__error_nid_postfix() = 0;
        Require(fread_nid_postfix(reopenedText, 1, sizeof(reopenedText), reopened) == 0 && *__error_nid_postfix() == 21 && ferror_nid_postfix(reopened) != 0);
        Require(freopen_nid_postfix(listed.string().c_str(), "rb", reopened) == reopened && ferror_nid_postfix(reopened) == 0);
        Require(sceKernelFstat(fileno_nid_postfix(reopened), &reopenedStatus) == 0 && (reopenedStatus.st_mode & 0170000) == 0100000);
        Require(fread_nid_postfix(reopenedText, 1, sizeof(reopenedText), reopened) == 6 && std::memcmp(reopenedText, "listed", 6) == 0);
        Require(freopen_nid_postfix(root.string().c_str(), "re", reopened) == reopened);
        const int reopenedDescriptor = fileno_nid_postfix(reopened);
        Require(reopenedDescriptor >= 0 && fclose_nid_postfix(reopened) == 0);
#ifdef _WIN32
        {
            const int reused = open_nid_postfix(listed.string().c_str(), 0, 0);
            char text[6]{};
            Require(reused == reopenedDescriptor && read_nid_postfix(reused, text, sizeof(text)) == 6 && std::memcmp(text, "listed", 6) == 0);
            Require(close_nid_postfix(reused) == 0);
        }
#endif
        auto* updated = fopen_nid_postfix(listed.string().c_str(), "r");
        Require(updated != nullptr && freopen_nid_postfix(root.string().c_str(), "r+", updated) == nullptr && *__error_nid_postfix() == 21);
        Require(std::filesystem::remove(listed));
    }
    Require(mkdir_nid_postfix((root / "missing" / "child").string().c_str(), 0700) == -1 && *__error_nid_postfix() == 2);
    Require(mkdir_nid_postfix(nullptr, 0700) == -1 && *__error_nid_postfix() == 14);
    const auto file = root / "file.txt";
    { std::ofstream stream(file); stream << "retained until removal"; }
    Require(chflags_nid_postfix(nullptr, 0) == -1 && *__error_nid_postfix() == 14);
    Require(chflags_nid_postfix("", 0) == -1 && *__error_nid_postfix() == 2);
    Require(chflags_nid_postfix((root / "missing").string().c_str(), 0) == -1 && *__error_nid_postfix() == 2);
    Require(chflags_nid_postfix((root / "missing").string().c_str(), ~0ULL) == -1 && *__error_nid_postfix() == 2);
    Require(chflags_nid_postfix((file / "child").string().c_str(), 0) == -1 && *__error_nid_postfix() == 20);
    Require(chflags_nid_postfix((file.string() + "/").c_str(), 0) == -1 && *__error_nid_postfix() == 20);
    Require(chflags_nid_postfix(file.string().c_str(), 0) == 0);
    Require(chflags_nid_postfix(root.string().c_str(), 0) == 0);
    Require(chflags_nid_postfix(file.string().c_str(), 0x20) == -1 && *__error_nid_postfix() == 45);
    Require(chflags_nid_postfix(file.string().c_str(), 1ULL << 32) == -1 && *__error_nid_postfix() == 45);
    Require(chflags_nid_postfix(file.string().c_str(), ~0ULL) == -1 && *__error_nid_postfix() == 45);
    Require(chflags_nid_postfix(file.string().c_str(), 0x200000) == -1 && *__error_nid_postfix() == 1);
    Require(chflags_nid_postfix(file.string().c_str(), 0x1) == -1 && *__error_nid_postfix() == 45);
    Require(chflags_nid_postfix(file.string().c_str(), 0x8) == -1 && *__error_nid_postfix() == 45);
    Require(ChflagsThrows(file, 0x9, "UF_NODUMP|UF_OPAQUE"));
    Require(ChflagsThrows(file, 0x2, "UF_IMMUTABLE"));
    for (const std::uint64_t system : {0x10000ULL, 0x20000ULL, 0x40000ULL, 0x100000ULL, 0x200000ULL, 0x370000ULL, 0x1000ULL | 0x40000ULL, 0x2ULL | 0x20000ULL})
        Require(chflags_nid_postfix(file.string().c_str(), system) == -1 && *__error_nid_postfix() == 1);
    Require(chflags_nid_postfix(file.string().c_str(), 0x40000 | 0x20) == -1 && *__error_nid_postfix() == 45);
    Require(chflags_nid_postfix(root.string().c_str(), 0x20000) == -1 && *__error_nid_postfix() == 1);
    Require(chflags_nid_postfix((root / "missing").string().c_str(), 0x20000) == -1 && *__error_nid_postfix() == 2);
    const auto chflagsDangling = root / "dangling.link";
    const auto chflagsPointing = root / "file.link";
#ifdef _WIN32
    const bool chflagsLinked = CreateSymbolicLinkW(chflagsDangling.wstring().c_str(), L"missing.bin", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0 &&
        CreateSymbolicLinkW(chflagsPointing.wstring().c_str(), L"file.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
#else
    std::error_code chflagsLinkError;
    std::filesystem::create_symlink("missing.bin", chflagsDangling, chflagsLinkError);
    if (!chflagsLinkError) std::filesystem::create_symlink("file.txt", chflagsPointing, chflagsLinkError);
    const bool chflagsLinked = !chflagsLinkError;
#endif
    if (chflagsLinked) {
        Require(chflags_nid_postfix(chflagsDangling.string().c_str(), 0) == -1 && *__error_nid_postfix() == 2);
        Require(chflags_nid_postfix(chflagsPointing.string().c_str(), 0) == 0);
        Require(chflags_nid_postfix((chflagsPointing.string() + "/").c_str(), 0) == -1 && *__error_nid_postfix() == 20);
        Require(chflags_nid_postfix(chflagsPointing.string().c_str(), 0x20) == -1 && *__error_nid_postfix() == 45);
        Require(unlink_nid_postfix(chflagsDangling.string().c_str()) == 0 && unlink_nid_postfix(chflagsPointing.string().c_str()) == 0);
    } else {
        unlink_nid_postfix(chflagsDangling.string().c_str());
        std::fprintf(stderr, "symbolic links unavailable: the chflags link cases not tested\n");
    }
    const int flagged = open_nid_postfix(file.string().c_str(), 0, 0);
    Require(flagged >= 0 && fchflags_nid_postfix(flagged, 0) == 0);
    Require(fchflags_nid_postfix(flagged, 0x20) == -1 && *__error_nid_postfix() == 45);
    Require(fchflags_nid_postfix(flagged, 1ULL << 32) == -1 && *__error_nid_postfix() == 45);
    Require(fchflags_nid_postfix(flagged, ~0ULL) == -1 && *__error_nid_postfix() == 45);
    Require(fchflags_nid_postfix(flagged, 0x200000) == -1 && *__error_nid_postfix() == 1);
    Require(fchflags_nid_postfix(flagged, 0x1) == -1 && *__error_nid_postfix() == 45);
    Require(fchflags_nid_postfix(flagged, 0x8) == -1 && *__error_nid_postfix() == 45);
    Require(FchflagsThrows(flagged, 0x2, "UF_IMMUTABLE"));
    for (const std::uint64_t system : {0x10000ULL, 0x20000ULL, 0x40000ULL, 0x100000ULL, 0x200000ULL, 0x1000ULL | 0x40000ULL, 0x2ULL | 0x20000ULL})
        Require(fchflags_nid_postfix(flagged, system) == -1 && *__error_nid_postfix() == 1);
    Require(fchflags_nid_postfix(flagged, 0x370000) == -1 && *__error_nid_postfix() == 1);
    Require(fchflags_nid_postfix(flagged, 0x40000 | 0x20) == -1 && *__error_nid_postfix() == 45);
    Require(close_nid_postfix(flagged) == 0);
    Require(fchflags_nid_postfix(flagged, 0) == -1 && *__error_nid_postfix() == 9);
    Require(fchflags_nid_postfix(flagged, ~0ULL) == -1 && *__error_nid_postfix() == 9);
    Require(fchflags_nid_postfix(-1, 0) == -1 && *__error_nid_postfix() == 9);
    const int flaggedKqueue = kqueue_nid_postfix();
    Require(flaggedKqueue >= 0);
    Require(fchflags_nid_postfix(flaggedKqueue, 0) == -1 && *__error_nid_postfix() == 22);
    Require(close_nid_postfix(flaggedKqueue) == 0);
    const int flaggedRoot = sceKernelOpen(root.string().c_str(), 0x20000, 0);
    Require(flaggedRoot >= 0 && fchflags_nid_postfix(flaggedRoot, 0) == 0 && sceKernelClose(flaggedRoot) == 0);
    const auto exclusiveLink = root / "exclusive.link";
    const auto exclusiveTarget = root / "exclusive-target.txt";
#ifdef _WIN32
    const bool exclusiveLinked = CreateSymbolicLinkW(exclusiveLink.wstring().c_str(), L"exclusive-target.txt",
        SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
#else
    std::error_code exclusiveLinkError;
    std::filesystem::create_symlink("exclusive-target.txt", exclusiveLink, exclusiveLinkError);
    const bool exclusiveLinked = !exclusiveLinkError;
#endif
    if (exclusiveLinked) {
        Require(open_nid_postfix(exclusiveLink.string().c_str(), 0xa01, 0644) == -1 && *__error_nid_postfix() == 17);
        Require(sceKernelOpen(exclusiveLink.string().c_str(), 0xa01, 0644) == static_cast<int>(0x80020011u));
        Require(!std::filesystem::exists(exclusiveTarget));
        const int exclusiveCreated = open_nid_postfix(exclusiveLink.string().c_str(), 0x201, 0644);
        Require(exclusiveCreated >= 0 && close_nid_postfix(exclusiveCreated) == 0 && std::filesystem::is_regular_file(exclusiveTarget));
        Require(open_nid_postfix(exclusiveLink.string().c_str(), 0xa01, 0644) == -1 && *__error_nid_postfix() == 17);
        Require(unlink_nid_postfix(exclusiveLink.string().c_str()) == 0 && unlink_nid_postfix(exclusiveTarget.string().c_str()) == 0);
    } else {
        std::fprintf(stderr, "symbolic links unavailable: the O_EXCL link cases not tested\n");
    }
    int flaggedPipe[2];
    Require(pipe_nid_postfix(flaggedPipe) == 0);
    Require(fchflags_nid_postfix(flaggedPipe[0], 0) == -1 && *__error_nid_postfix() == 22);
    Require(fchflags_nid_postfix(flaggedPipe[1], ~0ULL) == -1 && *__error_nid_postfix() == 22);
    Require(close_nid_postfix(flaggedPipe[0]) == 0 && close_nid_postfix(flaggedPipe[1]) == 0);
    const int flaggedSocket = socket_nid_postfix(2, 2, 0);
    Require(flaggedSocket >= 0 && fchflags_nid_postfix(flaggedSocket, 0) == -1 && *__error_nid_postfix() == 22);
    Require(close_nid_postfix(flaggedSocket) == 0);
    CheckNmount();
    const auto held = root / "held.txt";
    const auto heldName = held.string();
    { std::ofstream stream(held); stream << "held"; }
    const int heldDescriptor = sceKernelOpen(heldName.c_str(), 2, 0);
    Require(heldDescriptor >= 0 && sceKernelUnlink(heldName.c_str()) == 0 && !std::filesystem::exists(held));
    char heldBytes[4]{};
    Require(read_nid_postfix(heldDescriptor, heldBytes, sizeof(heldBytes)) == sizeof(heldBytes) && std::memcmp(heldBytes, "held", 4) == 0);
    const int recreated = sceKernelOpen(heldName.c_str(), 0x0a01, 0644);
    Require(recreated >= 0 && sceKernelClose(heldDescriptor) == 0 && std::filesystem::file_size(held) == 0);
    const auto moved = root / "moved.txt";
    Require(rename_nid_postfix(heldName.c_str(), moved.string().c_str()) == 0 && !std::filesystem::exists(held));
    Require(write_nid_postfix(recreated, "moved", 5) == 5 && sceKernelClose(recreated) == 0 && std::filesystem::file_size(moved) == 5);
    const int removing = open_nid_postfix(moved.string().c_str(), 0, 0);
    Require(removing >= 0 && remove_nid_postfix(moved.string().c_str()) == 0 && !std::filesystem::exists(moved));
    Require(close_nid_postfix(removing) == 0);
    Require(remove_nid_postfix(root.string().c_str()) == -1);
    Require(*__error_nid_postfix() == 66);
    Require(std::filesystem::is_regular_file(file));
    Require(remove_nid_postfix((file / "invalid").string().c_str()) == -1);
    Require(remove_nid_postfix("") == -1 && *__error_nid_postfix() == 2);
    Require(remove_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 14);
    const auto readOnly = root / "read-only.txt";
    { std::ofstream stream(readOnly); stream << "removable"; }
    Require(sceKernelChmod_nid_postfix(readOnly.string().c_str(), 0400) == 0);
    Require(remove_nid_postfix(readOnly.string().c_str()) == 0 && !std::filesystem::exists(readOnly));
    const auto renamed = root / "renamed.txt";
    { std::ofstream stream(renamed); stream << "old contents"; }
    Require(rename_nid_postfix(file.string().c_str(), renamed.string().c_str()) == 0);
    Require(!std::filesystem::exists(file));
    { std::ifstream stream(renamed); std::string contents; std::getline(stream, contents);
      Require(contents == "retained until removal"); }
    Require(rename_nid_postfix(renamed.string().c_str(), renamed.string().c_str()) == 0);
    Require(rename_nid_postfix(file.string().c_str(), renamed.string().c_str()) == -1);
    Require(*__error_nid_postfix() == 2);
    Require(rename_nid_postfix(renamed.string().c_str(), file.string().c_str()) == 0);
    {
        const auto linkedDirectory = root / "rename-linked-directory";
        const auto emptyDirectory = root / "rename-empty-directory";
        const auto directoryLink = root / "rename-directory.link";
        const auto movingLink = root / "rename-moving.link";
        const auto movingFile = root / "rename-moving.txt";
        const auto occupiedFile = root / "rename-occupied.txt";
        Require(std::filesystem::create_directory(linkedDirectory) && std::filesystem::create_directory(emptyDirectory));
        { std::ofstream stream(linkedDirectory / "kept.txt"); stream << "kept"; }
        { std::ofstream stream(movingFile); stream << "moved"; }
        { std::ofstream stream(occupiedFile); stream << "occupied"; }
#ifdef _WIN32
        const DWORD directoryLinkFlags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE | SYMBOLIC_LINK_FLAG_DIRECTORY;
        const bool renameLinked = CreateSymbolicLinkW(directoryLink.wstring().c_str(), L"rename-linked-directory", directoryLinkFlags) &&
            CreateSymbolicLinkW(movingLink.wstring().c_str(), L"rename-linked-directory", directoryLinkFlags);
#else
        std::error_code renameLinkError;
        std::filesystem::create_directory_symlink("rename-linked-directory", directoryLink, renameLinkError);
        if (!renameLinkError) std::filesystem::create_directory_symlink("rename-linked-directory", movingLink, renameLinkError);
        const bool renameLinked = !renameLinkError;
#endif
        if (renameLinked) {
            Require(rename_nid_postfix(movingLink.string().c_str(), emptyDirectory.string().c_str()) == -1 && *__error_nid_postfix() == 21);
            Require(std::filesystem::is_directory(emptyDirectory) && std::filesystem::is_empty(emptyDirectory));
            Require(rename_nid_postfix(movingLink.string().c_str(), occupiedFile.string().c_str()) == 0);
            Require(!std::filesystem::exists(movingLink) && std::filesystem::is_regular_file(occupiedFile / "kept.txt"));
            Require(rename_nid_postfix(movingFile.string().c_str(), directoryLink.string().c_str()) == 0);
            Require(!std::filesystem::exists(movingFile) && std::filesystem::is_regular_file(directoryLink));
            { std::ifstream stream(directoryLink); std::string contents; std::getline(stream, contents); Require(contents == "moved"); }
            Require(std::filesystem::is_regular_file(linkedDirectory / "kept.txt"));
            Require(unlink_nid_postfix(directoryLink.string().c_str()) == 0);
#ifdef _WIN32
            Require(RemoveDirectoryW(occupiedFile.wstring().c_str()) != 0);
#else
            Require(unlink_nid_postfix(occupiedFile.string().c_str()) == 0);
#endif
        } else {
#ifdef _WIN32
            RemoveDirectoryW(movingLink.wstring().c_str());
            RemoveDirectoryW(directoryLink.wstring().c_str());
#else
            unlink_nid_postfix(movingLink.string().c_str());
            unlink_nid_postfix(directoryLink.string().c_str());
#endif
            unlink_nid_postfix(occupiedFile.string().c_str());
            unlink_nid_postfix(movingFile.string().c_str());
            std::fprintf(stderr, "symbolic links unavailable: the rename link cases not tested\n");
        }
#ifdef _WIN32
        const auto directoryJunction = root / "rename-directory.junction";
        const auto movingJunction = root / "rename-moving.junction";
        const auto junctionFile = root / "rename-junction-moving.txt";
        const auto junctionOccupied = root / "rename-junction-occupied.txt";
        { std::ofstream stream(junctionFile); stream << "moved"; }
        { std::ofstream stream(junctionOccupied); stream << "occupied"; }
        const auto junctionTargetPath = std::filesystem::absolute(linkedDirectory).wstring();
        for (const auto& made : {directoryJunction, movingJunction})
            Require(_wsystem((L"cmd /c mklink /J \"" + made.wstring() + L"\" \"" + junctionTargetPath + L"\" >nul").c_str()) == 0);
        Require(rename_nid_postfix(movingJunction.string().c_str(), emptyDirectory.string().c_str()) == -1 && *__error_nid_postfix() == 21);
        Require(std::filesystem::is_directory(emptyDirectory) && std::filesystem::is_empty(emptyDirectory));
        Require(rename_nid_postfix(movingJunction.string().c_str(), junctionOccupied.string().c_str()) == 0);
        Require(!std::filesystem::exists(movingJunction) && std::filesystem::is_regular_file(junctionOccupied / "kept.txt"));
        Require(rename_nid_postfix(junctionFile.string().c_str(), directoryJunction.string().c_str()) == 0);
        Require(!std::filesystem::exists(junctionFile) && std::filesystem::is_regular_file(directoryJunction));
        Require(std::filesystem::is_regular_file(linkedDirectory / "kept.txt"));
        Require(RemoveDirectoryW(junctionOccupied.wstring().c_str()) && unlink_nid_postfix(directoryJunction.string().c_str()) == 0);
#endif
        std::filesystem::remove_all(linkedDirectory);
        std::filesystem::remove(emptyDirectory);
    }
    {
        const auto area = root / "libc_rename";
        const auto sourceFile = area / "source.txt";
        const auto targetFile = area / "target.txt";
        const auto sourceDirectory = area / "source_directory";
        const auto emptyDirectory = area / "empty_directory";
        const auto fullDirectory = area / "full_directory";
        Require(std::filesystem::create_directories(area));
        { std::ofstream stream(sourceFile); stream << "source"; }
        { std::ofstream stream(targetFile); stream << "target"; }
        Require(std::filesystem::create_directories(sourceDirectory / "child"));
        Require(std::filesystem::create_directories(emptyDirectory));
        Require(std::filesystem::create_directories(fullDirectory));
        { std::ofstream stream(fullDirectory / "entry"); stream << "entry"; }
        const auto name = [](const std::filesystem::path& path) { return path.string(); };
        const auto missing = name(area / "missing");
        const auto absentParent = name(area / "absent" / "target");
        const auto fileParent = name(sourceFile / "target");
        Require(rename_nid_postfix(missing.c_str(), name(targetFile).c_str()) == -1 && *__error_nid_postfix() == 2);
        Require(rename_nid_postfix(name(sourceFile).c_str(), absentParent.c_str()) == -1 && *__error_nid_postfix() == 2);
        Require(rename_nid_postfix(name(sourceFile).c_str(), fileParent.c_str()) == -1 && *__error_nid_postfix() == 20);
        Require(rename_nid_postfix(name(sourceFile).c_str(), name(fullDirectory).c_str()) == -1 && *__error_nid_postfix() == 21);
        Require(rename_nid_postfix(name(sourceDirectory).c_str(), name(targetFile).c_str()) == -1 && *__error_nid_postfix() == 20);
        Require(rename_nid_postfix(name(sourceDirectory).c_str(), name(fullDirectory).c_str()) == -1 && *__error_nid_postfix() == 66);
        const auto childDestination = name(sourceDirectory / "child" / "moved");
        Require(rename_nid_postfix(name(sourceDirectory).c_str(), childDestination.c_str()) == -1 && *__error_nid_postfix() == 22);
        const auto childDirectory = name(sourceDirectory / "child");
        Require(rename_nid_postfix(name(sourceDirectory).c_str(), childDirectory.c_str()) == -1 && *__error_nid_postfix() == 22);
        Require(std::filesystem::is_regular_file(sourceFile) && std::filesystem::is_regular_file(fullDirectory / "entry"));
        Require(rename_nid_postfix(name(sourceFile).c_str(), name(targetFile).c_str()) == 0);
        { std::ifstream stream(targetFile); std::string contents; std::getline(stream, contents); Require(contents == "source"); }
        Require(!std::filesystem::exists(sourceFile));
        Require(rename_nid_postfix(name(targetFile).c_str(), name(targetFile).c_str()) == 0);
        Require(rename_nid_postfix(name(sourceDirectory).c_str(), name(emptyDirectory).c_str()) == 0);
        Require(!std::filesystem::exists(sourceDirectory) && std::filesystem::is_directory(emptyDirectory / "child"));
        const auto kernelSource = area / "kernel_source";
        const auto kernelTarget = area / "kernel_target";
        Require(std::filesystem::create_directories(kernelSource / "child"));
        Require(std::filesystem::create_directory(kernelTarget));
        { std::ofstream stream(kernelSource / "marker"); stream << "kernel directory contents"; }
        const int directoryResult = sceKernelRename(name(kernelSource).c_str(), name(kernelTarget).c_str());
        if (directoryResult != 0)
            std::fprintf(stderr, "kernel empty-directory replacement result=0x%08x, expected=0\n", static_cast<unsigned>(directoryResult));
        Require(directoryResult == 0);
        Require(!std::filesystem::exists(kernelSource) && std::filesystem::is_directory(kernelTarget / "child"));
        { std::ifstream stream(kernelTarget / "marker"); std::string contents; std::getline(stream, contents);
          Require(contents == "kernel directory contents"); }
        const int parentResult = sceKernelRename(name(targetFile).c_str(), absentParent.c_str());
        Require(parentResult == static_cast<int>(0x80020002u));
        Require(std::filesystem::is_regular_file(targetFile) && !std::filesystem::exists(area / "absent"));
        const int prefixResult = sceKernelRename(name(targetFile).c_str(), name(targetFile / "target").c_str());
        Require(prefixResult == static_cast<int>(0x80020014u));
        Require(std::filesystem::is_regular_file(targetFile));
        const int fileDirectoryResult = sceKernelRename(name(targetFile).c_str(), name(fullDirectory).c_str());
        Require(fileDirectoryResult == static_cast<int>(0x80020015u));
        Require(std::filesystem::is_regular_file(targetFile) && std::filesystem::is_regular_file(fullDirectory / "entry"));
        const int directoryFileResult = sceKernelRename(name(kernelTarget).c_str(), name(targetFile).c_str());
        Require(directoryFileResult == static_cast<int>(0x80020014u));
        Require(std::filesystem::is_regular_file(kernelTarget / "marker") && std::filesystem::is_regular_file(targetFile));
        const int nonemptyResult = sceKernelRename(name(kernelTarget).c_str(), name(fullDirectory).c_str());
        Require(nonemptyResult == static_cast<int>(0x80020042u));
        Require(std::filesystem::is_regular_file(kernelTarget / "marker") && std::filesystem::is_regular_file(fullDirectory / "entry"));
        const auto descendant = kernelTarget / "child" / "moved";
        const int descendantResult = sceKernelRename(name(kernelTarget).c_str(), name(descendant).c_str());
        Require(descendantResult == static_cast<int>(0x80020016u));
        Require(std::filesystem::is_directory(kernelTarget / "child") && !std::filesystem::exists(descendant));
        { std::ifstream stream(targetFile); std::string contents; std::getline(stream, contents); Require(contents == "source"); }
        { std::ifstream stream(fullDirectory / "entry"); std::string contents; std::getline(stream, contents); Require(contents == "entry"); }
        { std::ifstream stream(kernelTarget / "marker"); std::string contents; std::getline(stream, contents);
          Require(contents == "kernel directory contents"); }
#ifdef _WIN32
        for (const bool kernel : {true, false}) {
            const auto lockedSource = area / (kernel ? "locked_kernel_source" : "locked_libc_source");
            const auto preservedTarget = area / (kernel ? "preserved_kernel_target" : "preserved_libc_target");
            Require(std::filesystem::create_directory(lockedSource));
            Require(std::filesystem::create_directory(preservedTarget));
            const auto marker = lockedSource / "marker";
            { std::ofstream stream(marker); stream << "preserved source contents"; }
            const HANDLE held = CreateFileW(marker.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            Require(held != INVALID_HANDLE_VALUE);
            const int result = kernel ? sceKernelRename(name(lockedSource).c_str(), name(preservedTarget).c_str()) :
                rename_nid_postfix(name(lockedSource).c_str(), name(preservedTarget).c_str());

            Require(CloseHandle(held) != 0);
            Require(result != 0 && std::filesystem::is_regular_file(marker));
            if (!std::filesystem::is_directory(preservedTarget))
                std::fprintf(stderr, "failed %s directory rename removed its destination\n", kernel ? "kernel" : "libc");
            Require(std::filesystem::is_directory(preservedTarget) && std::filesystem::is_empty(preservedTarget));
            { std::ifstream stream(marker); std::string contents; std::getline(stream, contents);
              Require(contents == "preserved source contents"); }
        }
#endif
        for (const bool kernel : {false, true}) {
            const auto incoming = name(area / "incoming.txt");
            const auto occupied = name(area / "occupied.txt");
            const auto replace = [&] { return kernel ? sceKernelRename(incoming.c_str(), occupied.c_str()) : rename_nid_postfix(incoming.c_str(), occupied.c_str()); };
            const auto contents = [&] { std::ifstream stream(occupied); std::string text; std::getline(stream, text); return text; };
            { std::ofstream stream(incoming); stream << "incoming"; }
            { std::ofstream stream(occupied); stream << "occupied"; }
            const int occupiedDescriptor = sceKernelOpen(occupied.c_str(), 2, 0);
            Require(occupiedDescriptor >= 0 && replace() == 0 && !std::filesystem::exists(incoming) && contents() == "incoming");
            char occupiedBytes[8]{};
            Require(read_nid_postfix(occupiedDescriptor, occupiedBytes, sizeof(occupiedBytes)) == sizeof(occupiedBytes) && std::memcmp(occupiedBytes, "occupied", 8) == 0);
            Require(sceKernelClose(occupiedDescriptor) == 0 && contents() == "incoming");
            { std::ofstream stream(incoming); stream << "replaced"; }
            Require(sceKernelChmod_nid_postfix(occupied.c_str(), 0400) == 0);
            Require(replace() == 0 && !std::filesystem::exists(incoming) && contents() == "replaced");
            Require(remove_nid_postfix(occupied.c_str()) == 0);
        }
        const auto dangling = area / "dangling";
        const auto replacement = area / "replacement";
#ifdef _WIN32
        if (CreateSymbolicLinkW(dangling.c_str(), (area / "nonexistent").c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) == 0) {
            Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
            std::fprintf(stderr, "Windows dangling link rename skipped: creating symbolic links needs Developer Mode or administrator rights\n");
        } else {
            Require((GetFileAttributesW(dangling.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
            { std::ofstream stream(replacement); stream << "replacement"; }
            Require(rename_nid_postfix(name(replacement).c_str(), name(dangling).c_str()) == 0);
            const DWORD replaced = GetFileAttributesW(dangling.c_str());
            Require(replaced != INVALID_FILE_ATTRIBUTES && (replaced & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) == 0);
        }
#else
        std::filesystem::create_symlink(area / "nonexistent", dangling);
        Require(std::filesystem::is_symlink(dangling));
        { std::ofstream stream(replacement); stream << "replacement"; }
        Require(rename_nid_postfix(name(replacement).c_str(), name(dangling).c_str()) == 0);
        Require(!std::filesystem::is_symlink(dangling) && std::filesystem::is_regular_file(dangling));
#endif
        std::error_code cleanupError;
        for (int attempt = 0; attempt < 10; ++attempt) {
            std::filesystem::remove_all(area, cleanupError);
            if (!cleanupError) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        Require(!cleanupError);
    }
    Require(remove_nid_postfix(file.string().c_str()) == 0);
    Require(!std::filesystem::exists(file));
    Require(remove_nid_postfix(file.string().c_str()) == -1 && *__error_nid_postfix() == 2);
    const auto sized = root / "sized.txt";
    { std::ofstream stream(sized); stream << "0123456789abcdef"; }
    Require(sceKernelChmod_nid_postfix(sized.string().c_str(), 0600) == 0);
    Require(sceKernelTruncate_nid_postfix(sized.string().c_str(), 6) == 0);
    Require(std::filesystem::file_size(sized) == 6);
    { std::ifstream stream(sized); std::string contents; std::getline(stream, contents);
      Require(contents == "012345"); }
    Require(sceKernelTruncate_nid_postfix((sized / "missing").string().c_str(), 6) == static_cast<int>(0x80020014u));
    Require(sceKernelUtimes_nid_postfix(sized.string().c_str(), nullptr) == 0);
    std::FILE* native = std::fopen(sized.string().c_str(), "r+b");
    Require(native != nullptr);
#ifdef _WIN32
    const int descriptor = _fileno(native);
#else
    const int descriptor = ::fileno(native);
#endif
    Require(descriptor >= 0 && sceKernelFsync(descriptor) == 0);
    Require(fdatasync_nid_postfix(descriptor) == 0);
    Require(sceKernelFdatasync(descriptor) == 0);
    const auto ownerWrite = [&] {
        return (std::filesystem::status(sized).permissions() & std::filesystem::perms::owner_write) != std::filesystem::perms::none;
    };
    Require(sceKernelFchmod(descriptor, 0400) == 0 && !ownerWrite());
    Require(fchmod_nid_postfix(descriptor, 0600) == 0 && ownerWrite());
    const auto sizedLink = sized.parent_path() / "sized.link";
    const auto missingLink = sized.parent_path() / "missing.link";
    const auto loopLink = sized.parent_path() / "loop.link";
#ifdef _WIN32
    const DWORD linkFlags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    const bool chmodLinked = CreateSymbolicLinkW(sizedLink.wstring().c_str(), sized.filename().wstring().c_str(), linkFlags) &&
        CreateSymbolicLinkW(missingLink.wstring().c_str(), L"missing.bin", linkFlags) &&
        CreateSymbolicLinkW(loopLink.wstring().c_str(), L"loop.link", linkFlags);
#else
    std::error_code chmodLinkError;
    std::filesystem::create_symlink(sized.filename(), sizedLink, chmodLinkError);
    if (!chmodLinkError) std::filesystem::create_symlink("missing.bin", missingLink, chmodLinkError);
    if (!chmodLinkError) std::filesystem::create_symlink("loop.link", loopLink, chmodLinkError);
    const bool chmodLinked = !chmodLinkError;
#endif
    if (chmodLinked) {
        Require(chmod_nid_postfix(sizedLink.string().c_str(), 0400) == 0 && !ownerWrite());
#ifdef _WIN32
        Require((GetFileAttributesW(sizedLink.wstring().c_str()) & FILE_ATTRIBUTE_READONLY) == 0);
#endif
        Require(chmod_nid_postfix(sizedLink.string().c_str(), 0600) == 0 && ownerWrite());
        Require(chmod_nid_postfix(missingLink.string().c_str(), 0600) == -1 && *__error_nid_postfix() == 2);
#ifdef _WIN32
        Require(chmod_nid_postfix(loopLink.string().c_str(), 0600) == -1 && *__error_nid_postfix() == 62);
#endif
    } else {
        std::fprintf(stderr, "symbolic links unavailable: the chmod link cases not tested\n");
    }
    unlink_nid_postfix(sizedLink.string().c_str());
    unlink_nid_postfix(missingLink.string().c_str());
    unlink_nid_postfix(loopLink.string().c_str());
    Require(sceKernelFtruncate(descriptor, 3) == 0);
    FileStat times{};
    const KernelTimeval past[2]{{1000000000, 0}, {1000000000, 500000}};
    Require(sceKernelFutimes(descriptor, past) == 0);
    Require(stat_nid_postfix(sized.string().c_str(), &times) == 0 && times.st_mtim.tv_sec == 1000000000);
    Require(futimes_nid_postfix(descriptor, nullptr) == 0);
    Require(stat_nid_postfix(sized.string().c_str(), &times) == 0 && times.st_mtim.tv_sec > 1000000000);
    const KernelTimeval overflow[2]{{0, 0}, {0, 1000000}};
    Require(sceKernelFutimes(descriptor, overflow) == static_cast<int>(0x80020016u));
    Require(futimes_nid_postfix(descriptor, overflow) == -1 && *__error_nid_postfix() == 22);
    const KernelTimeval negative[2]{{0, -1}, {0, 0}};
    Require(futimes_nid_postfix(descriptor, negative) == -1 && *__error_nid_postfix() == 22);
    Require(std::fclose(native) == 0);
    Require(std::filesystem::file_size(sized) == 3);
#ifdef _WIN32
    const auto fileParameterHandler = _set_invalid_parameter_handler(RecordInvalidParameter);
#endif
    Require(sceKernelFchmod(descriptor, 0600) == static_cast<int>(0x80020009u));
    Require(fchmod_nid_postfix(descriptor, 0600) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFutimes(descriptor, nullptr) == static_cast<int>(0x80020009u));
    Require(futimes_nid_postfix(descriptor, nullptr) == -1 && *__error_nid_postfix() == 9);
    Require(fdatasync_nid_postfix(descriptor) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFdatasync(descriptor) == static_cast<int>(0x80020009u));
    Require(fsync_nid_postfix(descriptor) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFsync(descriptor) == static_cast<int>(0x80020009u));
    Require(sceKernelFchmod(0x7fffffff, 0600) == static_cast<int>(0x80020009u));
    Require(sceKernelFutimes(0x7fffffff, nullptr) == static_cast<int>(0x80020009u));
#ifdef _WIN32
    _set_invalid_parameter_handler(fileParameterHandler);
    Require(!g_invalidParameter);
#endif
    const int socket = socket_nid_postfix(2, 2, 0);
    Require(socket >= 0);
    Require(sceKernelFchmod(socket, 0600) == static_cast<int>(0x80020016u));
    Require(fchmod_nid_postfix(socket, 0600) == -1 && *__error_nid_postfix() == 22);
    Require(futimes_nid_postfix(socket, nullptr) == -1 && *__error_nid_postfix() == 22);
    Require(fdatasync_nid_postfix(socket) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelFdatasync(socket) == static_cast<int>(0x80020016u));
    Require(fsync_nid_postfix(socket) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelFsync(socket) == static_cast<int>(0x80020016u));
    int syncPipe[2] = {-1, -1};
    Require(pipe_nid_postfix(syncPipe) == 0);
    for (const int end : syncPipe) {
        Require(fsync_nid_postfix(end) == -1 && *__error_nid_postfix() == 22);
        Require(fdatasync_nid_postfix(end) == -1 && *__error_nid_postfix() == 22);
        Require(sceKernelFsync(end) == static_cast<int>(0x80020016u) && sceKernelFdatasync(end) == static_cast<int>(0x80020016u));
        Require(fchmod_nid_postfix(end, 0600) == -1 && *__error_nid_postfix() == 22);
        Require(sceKernelFchmod(end, 0600) == static_cast<int>(0x80020016u));
    }
    Require(close_nid_postfix(syncPipe[0]) == 0 && close_nid_postfix(syncPipe[1]) == 0);
    Require(close_nid_postfix(socket) == 0);
#ifdef _WIN32
    const auto previousParameterHandler = _set_invalid_parameter_handler(RecordInvalidParameter);
#endif
    Require(fchmod_nid_postfix(socket, 0600) == -1 && *__error_nid_postfix() == 9);
    Require(futimes_nid_postfix(socket, nullptr) == -1 && *__error_nid_postfix() == 9);
    Require(fdatasync_nid_postfix(socket) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFdatasync(socket) == static_cast<int>(0x80020009u));
    Require(fsync_nid_postfix(socket) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFsync(socket) == static_cast<int>(0x80020009u));
    Require(sceKernelFdatasync(0x7fffffff) == static_cast<int>(0x80020009u));
    Require(sceKernelFsync(0x7fffffff) == static_cast<int>(0x80020009u));
    FileStat closedStatus{};
    Require(sceKernelFstat(descriptor, &closedStatus) == static_cast<int>(0x80020009u));
    Require(sceKernelFstat(socket, &closedStatus) == static_cast<int>(0x80020009u));
    Require(sceKernelFstat(0x7fffffff, &closedStatus) == static_cast<int>(0x80020009u));
#ifdef _WIN32
    _set_invalid_parameter_handler(previousParameterHandler);
    Require(!g_invalidParameter);
#endif
    Require(remove_nid_postfix(sized.string().c_str()) == 0);
    const auto present = root / "present.txt";
    const auto presentName = present.string();
    const auto missing = root / "missing.txt";
    const auto missingName = missing.string();
    const auto rootName = root.string();
    { std::ofstream stream(present); stream << "posix"; }
    FileStat status{};
    Require(sceKernelStat("", &status) == static_cast<int>(0x80020002u));
    Require(sceKernelCheckReachability("") == static_cast<int>(0x80020002u));
    Require(sceKernelRename("", presentName.c_str()) == static_cast<int>(0x80020002u));
    Require(sceKernelRename(presentName.c_str(), "") == static_cast<int>(0x80020002u));
    Require(sceKernelRename(missingName.c_str(), nullptr) == static_cast<int>(0x80020002u));
    Require(sceKernelRename("", nullptr) == static_cast<int>(0x80020002u));
    Require(sceKernelRename(".", nullptr) == static_cast<int>(0x80020016u));
    Require(sceKernelRename(missingName.c_str(), ".") == static_cast<int>(0x80020002u));
    Require(sceKernelRename(presentName.c_str(), nullptr) == static_cast<int>(0x8002000Eu));
    Require(sceKernelRename(nullptr, presentName.c_str()) == static_cast<int>(0x8002000Eu));
    Require(rename_nid_postfix(missingName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 2);
    Require(rename_nid_postfix(presentName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(sceKernelRmdir("") == static_cast<int>(0x80020002u));
    Require(sceKernelMkdir("", 0700) == static_cast<int>(0x80020002u));
    const auto cwdPermissions = std::filesystem::status(".").permissions();
    Require(sceKernelChmod_nid_postfix("", static_cast<unsigned short>(cwdPermissions) & 07777) == static_cast<int>(0x80020002u));
    Require(sceKernelTruncate_nid_postfix("", 0) == static_cast<int>(0x80020002u));
    Require(sceKernelTruncate_nid_postfix(nullptr, -1) == static_cast<int>(0x80020016u));
    Require(sceKernelTruncate_nid_postfix("", -1) == static_cast<int>(0x80020016u));
    Require(truncate_nid_postfix(nullptr, -1) == -1 && *__error_nid_postfix() == 22);
    Require(truncate_nid_postfix("", -1) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelTruncate_nid_postfix(nullptr, 0) == static_cast<int>(0x8002000Eu));
    const auto cwdWriteTime = std::filesystem::last_write_time(".");
    const int emptyUtimes = sceKernelUtimes_nid_postfix("", nullptr);
    std::error_code restoreTimeError;
    std::filesystem::last_write_time(".", cwdWriteTime, restoreTimeError);
    Require(emptyUtimes == static_cast<int>(0x80020002u));
    Require(stat_nid_postfix(presentName.c_str(), &status) == 0 && status.st_size == 5);
    Require(stat_nid_postfix(missingName.c_str(), &status) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelStat(missingName.c_str(), &status) == static_cast<int>(0x80020002u));
    Require(stat_nid_postfix("", &status) == -1 && *__error_nid_postfix() == 2);
    Require(stat_nid_postfix((presentName + "/").c_str(), &status) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelStat((presentName + "/").c_str(), &status) == static_cast<int>(0x80020014u));
    Require(sceKernelStat("\xff\xfe", &status) == static_cast<int>(0x80020002u));
    Require(stat_nid_postfix("\xff\xfe", &status) == -1 && *__error_nid_postfix() == 2);
    FileStat dirStatus{};
    Require(stat_nid_postfix((rootName + "/").c_str(), &dirStatus) == 0 && (dirStatus.st_mode & 0170000) == 0040000);
    const auto viaParent = rootName + "/../" + root.filename().string() + "/present.txt";
    Require(stat_nid_postfix(viaParent.c_str(), &status) == 0 && status.st_size == 5);
    Require(stat_nid_postfix(nullptr, &status) == -1 && *__error_nid_postfix() == 14);
    Require(stat_nid_postfix(presentName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(stat_nid_postfix(missingName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 2);
    FileStat linkStatus{};
    Require(lstat_nid_postfix(presentName.c_str(), &linkStatus) == 0 && linkStatus.st_size == 5);
    Require((linkStatus.st_mode & 0170000) == 0100000 && linkStatus.st_ino == status.st_ino);
    Require(lstat_nid_postfix(rootName.c_str(), &linkStatus) == 0 && (linkStatus.st_mode & 0170000) == 0040000);
    Require(lstat_nid_postfix(missingName.c_str(), &linkStatus) == -1 && *__error_nid_postfix() == 2);
    Require(lstat_nid_postfix("", &linkStatus) == -1 && *__error_nid_postfix() == 2);
    Require(lstat_nid_postfix(nullptr, &linkStatus) == -1 && *__error_nid_postfix() == 14);
    Require(lstat_nid_postfix(presentName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(lstat_nid_postfix(missingName.c_str(), nullptr) == -1 && *__error_nid_postfix() == 2);
#ifndef _WIN32
    const auto link = root / "link";
    std::filesystem::create_symlink("present.txt", link);
    Require(lstat_nid_postfix(link.string().c_str(), &linkStatus) == 0);
    Require((linkStatus.st_mode & 0170000) == 0120000 && linkStatus.st_size == 11);
    Require(stat_nid_postfix(link.string().c_str(), &status) == 0 && (status.st_mode & 0170000) == 0100000 && status.st_size == 5);
    const auto dangling = root / "dangling";
    std::filesystem::create_symlink("missing.txt", dangling);
    const auto statLoop = root / "stat-loop";
    std::filesystem::create_symlink("stat-loop", statLoop);
    for (const auto* linkPath : {&dangling, &statLoop}) {
        Require(sceKernelRmdir(linkPath->string().c_str()) == static_cast<int>(0x80020014u));
        Require(rmdir_nid_postfix(linkPath->string().c_str()) == -1 && *__error_nid_postfix() == 20);
        Require(lstat_nid_postfix(linkPath->string().c_str(), &linkStatus) == 0 && (linkStatus.st_mode & 0170000) == 0120000);
    }
    errno = 0;
    Require(!File::TryFillFileStat(statLoop, &status) && errno == ELOOP);
    Require(sceKernelStat(statLoop.generic_string().c_str(), &status) == SCE_KERNEL_ERROR_ELOOP);
    Require(lstat_nid_postfix(dangling.string().c_str(), &linkStatus) == 0 && (linkStatus.st_mode & 0170000) == 0120000);
    constexpr int noFollow = 0x100;
    Require(sceKernelOpen(link.string().c_str(), noFollow, 0) == static_cast<int>(0x8002001Fu));
    Require(open_nid_postfix(link.string().c_str(), noFollow, 0) == -1 && *__error_nid_postfix() == 31);
    Require(open_nid_postfix(dangling.string().c_str(), noFollow | 0x201, 0600) == -1 && *__error_nid_postfix() == 31);
    Require(!std::filesystem::exists(root / "missing.txt"));
    Require(open_nid_postfix(dangling.string().c_str(), noFollow | 0xA01, 0600) == -1 && *__error_nid_postfix() == 17);
    const int followed = open_nid_postfix(link.string().c_str(), 0, 0);
    Require(followed >= 0 && close_nid_postfix(followed) == 0);
    const int plain = open_nid_postfix(presentName.c_str(), noFollow, 0);
    Require(plain >= 0 && close_nid_postfix(plain) == 0);
    Require(stat_nid_postfix(dangling.string().c_str(), &status) == -1 && *__error_nid_postfix() == 2);
    Require(lstat_nid_postfix((root / "present.txt" / "child").string().c_str(), &linkStatus) == -1 && *__error_nid_postfix() == 20);
    const auto viaMissing = rootName + "/missing/../present.txt";
    Require(stat_nid_postfix(viaMissing.c_str(), &status) == -1 && *__error_nid_postfix() == 2);
    Require(open_nid_postfix(viaMissing.c_str(), 0, 0) == -1 && *__error_nid_postfix() == 2);
    Require(unlink_nid_postfix(viaMissing.c_str()) == -1 && *__error_nid_postfix() == 2 && std::filesystem::exists(present));
    Require(stat_nid_postfix((presentName + "/..").c_str(), &status) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelStat((presentName + "/../present.txt").c_str(), &status) == static_cast<int>(0x80020014u));
    Require(unlink_nid_postfix(link.string().c_str()) == 0 && unlink_nid_postfix(dangling.string().c_str()) == 0 &&
        unlink_nid_postfix(statLoop.string().c_str()) == 0);
#else
    const auto fileLink = root / "file-link";
    if (CreateSymbolicLinkW(fileLink.c_str(), L"present.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) == 0) {
        Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
        std::fprintf(stderr, "Windows lstat link checks skipped: creating symbolic links needs Developer Mode or administrator rights\n");
    } else {
        const auto targetDirectory = root / "target-directory";
        Require(std::filesystem::create_directory(targetDirectory));
        const auto directoryLink = root / "directory-link";
        const auto danglingLink = root / "dangling-link";
        const auto absoluteLink = root / "absolute-link";
        Require(CreateSymbolicLinkW(directoryLink.c_str(), L"target-directory",
            SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        Require(CreateSymbolicLinkW(danglingLink.c_str(), L"missing.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        Require(CreateSymbolicLinkW(absoluteLink.c_str(), std::filesystem::absolute(present).c_str(),
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        const auto statLoop = root / "stat-loop";
        Require(CreateSymbolicLinkW(statLoop.c_str(), L"stat-loop", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        Require(sceKernelStat(statLoop.generic_string().c_str(), &status) == static_cast<int>(0x8002003eu));
        Require(sceKernelOpen(statLoop.generic_string().c_str(), 0, 0) == static_cast<int>(0x8002003eu));
        Require(open_nid_postfix(statLoop.string().c_str(), 0, 0) == -1 && *__error_nid_postfix() == 62);
        Require(fopen_nid_postfix(statLoop.string().c_str(), "r") == nullptr && *__error_nid_postfix() == 62);
        const auto checkRelativeLink = [](const std::filesystem::path& link, std::int64_t targetLength) {
            FileStat own{};
            return lstat_nid_postfix(link.string().c_str(), &own) == 0 && (own.st_mode & 0170000) == 0120000 &&
                own.st_size == targetLength && own.st_nlink == 1;
        };
        Require(checkRelativeLink(fileLink, 11));
        Require(checkRelativeLink(directoryLink, 16));
        Require(checkRelativeLink(danglingLink, 11));
        const auto movedLink = root / "moved-dangling-link";
        Require(rename_nid_postfix(danglingLink.string().c_str(), movedLink.string().c_str()) == 0 && checkRelativeLink(movedLink, 11));
        Require(!std::filesystem::exists(root / "missing.txt"));
        Require(rename_nid_postfix(movedLink.string().c_str(), danglingLink.string().c_str()) == 0 && checkRelativeLink(danglingLink, 11));
        const auto belowStatLoop = statLoop.string() + "\\inside";
        Require(sceKernelUnlink(belowStatLoop.c_str()) == static_cast<int>(0x8002003eu));
        Require(unlink_nid_postfix(belowStatLoop.c_str()) == -1 && *__error_nid_postfix() == 62);
        Require(sceKernelMkdir(belowStatLoop.c_str(), 0700) == static_cast<int>(0x8002003eu));
        Require(mkdir_nid_postfix(belowStatLoop.c_str(), 0700) == -1 && *__error_nid_postfix() == 62);
        Require(sceKernelRmdir(belowStatLoop.c_str()) == static_cast<int>(0x8002003eu));
        Require(rmdir_nid_postfix(belowStatLoop.c_str()) == -1 && *__error_nid_postfix() == 62);
        Require(sceKernelRmdir(statLoop.string().c_str()) == static_cast<int>(0x80020014u));
        Require(rmdir_nid_postfix(statLoop.string().c_str()) == -1 && *__error_nid_postfix() == 20);
        const auto danglingDirectoryLink = root / "dangling-directory-link";
        Require(CreateSymbolicLinkW(danglingDirectoryLink.c_str(), L"missing-directory",
            SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        for (const auto* linkPath : {&danglingLink, &danglingDirectoryLink, &directoryLink}) {
            Require(sceKernelRmdir(linkPath->string().c_str()) == static_cast<int>(0x80020014u));
            Require(rmdir_nid_postfix(linkPath->string().c_str()) == -1 && *__error_nid_postfix() == 20);
            const DWORD linkAttributes = GetFileAttributesW(linkPath->c_str());
            Require(linkAttributes != INVALID_FILE_ATTRIBUTES && (linkAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        }
        const DWORD targetAttributes = GetFileAttributesW(targetDirectory.c_str());
        Require(targetAttributes != INVALID_FILE_ATTRIBUTES && (targetAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
        Require(RemoveDirectoryW(danglingDirectoryLink.c_str()) != 0);
        Require(sceKernelTruncate_nid_postfix(statLoop.string().c_str(), 0) == static_cast<int>(0x8002003eu));
        Require(truncate_nid_postfix(statLoop.string().c_str(), 0) == -1 && *__error_nid_postfix() == 62);
        FileStat followed{};
        Require(lstat_nid_postfix(fileLink.string().c_str(), &linkStatus) == 0);
        Require(stat_nid_postfix(fileLink.string().c_str(), &followed) == 0 && (followed.st_mode & 0170000) == 0100000);
        Require(followed.st_ino == status.st_ino && linkStatus.st_ino != status.st_ino && linkStatus.st_dev == status.st_dev);
        Require(stat_nid_postfix(directoryLink.string().c_str(), &followed) == 0 && (followed.st_mode & 0170000) == 0040000);
        const auto renameThroughLoop = statLoop.string() + "\\inside";
        const auto renameTarget = (root / "rename-target").string();
        Require(sceKernelRename(renameThroughLoop.c_str(), renameTarget.c_str()) == static_cast<int>(0x8002003eu));
        Require(rename_nid_postfix(renameThroughLoop.c_str(), renameTarget.c_str()) == -1 && *__error_nid_postfix() == 62);
        Require(sceKernelRename(present.string().c_str(), renameThroughLoop.c_str()) == static_cast<int>(0x8002003eu));
        Require(rename_nid_postfix(present.string().c_str(), renameThroughLoop.c_str()) == -1 && *__error_nid_postfix() == 62);
        const auto missingSource = (root / "missing-source").string();
        const auto underFile = present.string() + "\\child";
        Require(sceKernelRename(missingSource.c_str(), renameThroughLoop.c_str()) == static_cast<int>(0x80020002u));
        Require(rename_nid_postfix(missingSource.c_str(), renameThroughLoop.c_str()) == -1 && *__error_nid_postfix() == 2);
        Require(sceKernelRename(underFile.c_str(), renameThroughLoop.c_str()) == static_cast<int>(0x80020014u));
        Require(rename_nid_postfix(underFile.c_str(), renameThroughLoop.c_str()) == -1 && *__error_nid_postfix() == 20);
        Require(stat_nid_postfix(fileLink.string().c_str(), &status) == 0 && status.st_size == 5);
        FileStat absoluteStatus{};
        Require(lstat_nid_postfix(absoluteLink.string().c_str(), &absoluteStatus) == 0);
        Require((absoluteStatus.st_mode & 0170000) == 0120000 && absoluteStatus.st_size > 0 && absoluteStatus.st_nlink == 1);
        Require(stat_nid_postfix(absoluteLink.string().c_str(), &followed) == 0 && followed.st_ino == status.st_ino);
        Require(sceKernelOpen((statLoop.generic_string() + "/inside").c_str(), 0, 0) == static_cast<int>(0x8002003eu));
        Require(open_nid_postfix((statLoop.string() + "\\inside").c_str(), 0, 0) == -1 && *__error_nid_postfix() == 62);
        Require(std::filesystem::remove(fileLink) && std::filesystem::remove(directoryLink) && DeleteFileW(danglingLink.c_str()) != 0 &&
            DeleteFileW(statLoop.c_str()) != 0 &&
            std::filesystem::remove(absoluteLink) && std::filesystem::remove(targetDirectory));
    }
    const auto junctionTarget = root / "junction-target";
    const auto junction = root / "junction";
    Require(std::filesystem::create_directory(junctionTarget));
    const auto junctionCommand = L"cmd /c mklink /J \"" + junction.wstring() + L"\" \"" + junctionTarget.wstring() + L"\"";
    Require(_wsystem(junctionCommand.c_str()) == 0);
    FileStat junctionStatus{};
    Require(lstat_nid_postfix(junction.string().c_str(), &junctionStatus) == 0);
    Require((junctionStatus.st_mode & 0170000) == 0120000 && junctionStatus.st_size > 0);
    FileStat junctionFollowed{};
    Require(stat_nid_postfix(junction.string().c_str(), &junctionFollowed) == 0 && (junctionFollowed.st_mode & 0170000) == 0040000);
    constexpr int noFollow = 0x100;
    Require(sceKernelOpen(junction.string().c_str(), noFollow, 0) == static_cast<int>(0x8002001Fu));
    Require(open_nid_postfix(junction.string().c_str(), noFollow, 0) == -1 && *__error_nid_postfix() == 31);
    const int followedJunction = sceKernelOpen(junction.string().c_str(), 0, 0);
    Require(followedJunction >= 0 && sceKernelClose(followedJunction) == 0);
    Require(std::filesystem::remove(junction) && std::filesystem::remove(junctionTarget));
    const auto danglingJunctionTarget = root / "dangling-junction-target";
    const auto danglingJunction = root / "dangling-junction";
    Require(std::filesystem::create_directory(danglingJunctionTarget));
    const auto danglingJunctionCommand = L"cmd /c mklink /J \"" + danglingJunction.wstring() + L"\" \"" + danglingJunctionTarget.wstring() + L"\"";
    Require(_wsystem(danglingJunctionCommand.c_str()) == 0 && std::filesystem::remove(danglingJunctionTarget));
    Require(unlink_nid_postfix(danglingJunction.string().c_str()) == 0 && GetFileAttributesW(danglingJunction.c_str()) == INVALID_FILE_ATTRIBUTES);
    const auto tagged = root / "tagged.bin";
    { std::ofstream stream(tagged, std::ios::binary); stream << std::string(1u << 18, 'a'); }
    const HANDLE taggedHandle = CreateFileW(tagged.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(taggedHandle != INVALID_HANDLE_VALUE);
    std::array<std::byte, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE + 4> reparseData{};
    REPARSE_GUID_DATA_BUFFER reparseHeader{};
    reparseHeader.ReparseTag = 0x00000ABC;
    reparseHeader.ReparseDataLength = 4;
    reparseHeader.ReparseGuid = {0x6a1e3d0b, 0x1f6c, 0x4c1e, {0x9b, 0x52, 0x3d, 0x8e, 0x41, 0x07, 0x5c, 0x2a}};
    std::memcpy(reparseData.data(), &reparseHeader, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE);
    DWORD returned = 0;
    const bool taggedSet = DeviceIoControl(taggedHandle, FSCTL_SET_REPARSE_POINT, reparseData.data(),
        static_cast<DWORD>(reparseData.size()), nullptr, 0, &returned, nullptr) != 0;
    if (!taggedSet) Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD || GetLastError() == ERROR_ACCESS_DENIED);
    Require(CloseHandle(taggedHandle) != 0);
    if (!taggedSet) {
        Require(std::filesystem::remove(tagged));
        std::fprintf(stderr, "Windows reparse point checks skipped: setting a reparse point on a file needs rights this user lacks\n");
    } else {
        Require((GetFileAttributesW(tagged.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        FileStat taggedStatus{};
        FileStat taggedFollowed{};
        const int taggedResult = lstat_nid_postfix(tagged.string().c_str(), &taggedStatus);
        const int taggedError = *__error_nid_postfix();
        Require(stat_nid_postfix(tagged.string().c_str(), &taggedFollowed) == taggedResult);
        Require(taggedResult == 0 ? (taggedStatus.st_ino == taggedFollowed.st_ino && taggedStatus.st_mode == taggedFollowed.st_mode)
                                  : *__error_nid_postfix() == taggedError);
        const HANDLE taggedCleanup = CreateFileW(tagged.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Require(taggedCleanup != INVALID_HANDLE_VALUE);
        reparseHeader.ReparseDataLength = 0;
        Require(DeviceIoControl(taggedCleanup, FSCTL_DELETE_REPARSE_POINT, &reparseHeader, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE,
            nullptr, 0, &returned, nullptr) != 0);
        Require(CloseHandle(taggedCleanup) != 0 && std::filesystem::remove(tagged));
    }

    const auto fullTarget = root / "junction-full-target";
    const auto fullJunction = root / "junction-full";
    Require(std::filesystem::create_directory(fullTarget));
    FILE* const inside = std::fopen((fullTarget / "inside.txt").string().c_str(), "wb");
    Require(inside != nullptr);
    std::fclose(inside);
    const auto fullCommand = L"cmd /c mklink /J \"" + fullJunction.wstring() + L"\" \"" + fullTarget.wstring() + L"\"";
    Require(_wsystem(fullCommand.c_str()) == 0);
    Require(rmdir_nid_postfix(fullJunction.string().c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelRmdir(fullJunction.string().c_str()) == static_cast<int>(0x80020014u));
    Require(std::filesystem::is_regular_file(fullTarget / "inside.txt"));
    Require(sceKernelUnlink(fullJunction.string().c_str()) == 0);
    Require(!std::filesystem::exists(std::filesystem::symlink_status(fullJunction)));
    Require(std::filesystem::is_regular_file(fullTarget / "inside.txt"));
    Require(std::filesystem::remove(fullTarget / "inside.txt") && std::filesystem::remove(fullTarget));
#endif
    FileStat identity{};
    FileStat byDescriptor{};
    const int identityDescriptor = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(identityDescriptor >= 0 && stat_nid_postfix(presentName.c_str(), &identity) == 0);
    Require(sceKernelFstat(identityDescriptor, &byDescriptor) == 0 && close_nid_postfix(identityDescriptor) == 0);
    Require(identity.st_ino != 0 && byDescriptor.st_dev == identity.st_dev && byDescriptor.st_ino == identity.st_ino);
    const auto sibling = root / "sibling.txt";
    { std::ofstream stream(sibling); stream << "other"; }
    FileStat siblingStatus{};
    Require(stat_nid_postfix(sibling.string().c_str(), &siblingStatus) == 0);
    Require(siblingStatus.st_dev == identity.st_dev && siblingStatus.st_ino != identity.st_ino);
    Require(unlink_nid_postfix(sibling.string().c_str()) == 0);
    const auto hardLink = root / "hardlink.txt";
    std::error_code linkError;
    std::filesystem::create_hard_link(present, hardLink, linkError);
    if (!linkError) {
        FileStat linked{};
        Require(stat_nid_postfix(hardLink.string().c_str(), &linked) == 0);
        Require(linked.st_dev == identity.st_dev && linked.st_ino == identity.st_ino && linked.st_nlink == 2);
        Require(unlink_nid_postfix(hardLink.string().c_str()) == 0);
    }
    const int opened = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(opened >= 0 && close_nid_postfix(opened) == 0);
    const int reopened = _open_nid_postfix(presentName.c_str(), 0);
    Require(reopened >= 0 && close_nid_postfix(reopened) == 0);
    const int locked = open_nid_postfix(presentName.c_str(), 0, 0);
    const int other = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(locked >= 0 && other >= 0);
    Require(flock_nid_postfix(locked, 8) == 0);
    Require(flock_nid_postfix(locked, 2 | 4) == 0);
    Require(flock_nid_postfix(locked, 2 | 4) == 0);
    Require(flock_nid_postfix(locked, 1 | 4) == 0);
    Require(flock_nid_postfix(other, 1 | 4) == 0);
    Require(flock_nid_postfix(other, 8) == 0);
    Require(flock_nid_postfix(locked, 1 | 4) == 0);
    Require(flock_nid_postfix(locked, 2 | 4) == 0);
    Require(flock_nid_postfix(locked, 8) == 0);
    Require(flock_nid_postfix(locked, 8) == 0);
    Require(flock_nid_postfix(other, 2 | 4) == 0);
    Require(flock_nid_postfix(other, 8) == 0);
#ifndef _WIN32
    {
        const int third = open_nid_postfix(presentName.c_str(), 0, 0);
        Require(third >= 0);
        Require(flock_nid_postfix(locked, 1 | 4) == 0);
        Require(flock_nid_postfix(other, 1 | 4) == 0);
        Require(flock_nid_postfix(locked, 2 | 4) == -1 && *__error_nid_postfix() == 35);
        Require(flock_nid_postfix(other, 8) == 0);
        Require(flock_nid_postfix(third, 2 | 4) == -1 && *__error_nid_postfix() == 35);
        Require(flock_nid_postfix(third, 1 | 4) == 0 && flock_nid_postfix(third, 8) == 0);
        Require(flock_nid_postfix(locked, 2 | 4) == 0);
        Require(flock_nid_postfix(third, 1 | 4) == -1 && *__error_nid_postfix() == 35);
        Require(flock_nid_postfix(locked, 8) == 0);
        Require(close_nid_postfix(third) == 0);
    }
#endif
    Require(flock_nid_postfix(locked, 2 | 4) == 0);
    Require(lseek_nid_postfix(-1, 0, 7) == -1 && *__error_nid_postfix() == 9);
    Require(lseek_nid_postfix(0x7fffffff, 0, -1) == -1 && *__error_nid_postfix() == 9);
    Require(lseek_nid_postfix(locked, 0, 7) == -1 && *__error_nid_postfix() == 22);
    Require(lseek_nid_postfix(-1, 0, 3) == -1 && *__error_nid_postfix() == 9);
    Require(lseek_nid_postfix(-1, 0, 4) == -1 && *__error_nid_postfix() == 9);
    Require(lseek_nid_postfix(locked, 0, 3) == -1 && *__error_nid_postfix() == 22);
    Require(lseek_nid_postfix(locked, 0, 4) == -1 && *__error_nid_postfix() == 22);
    {
        char transfer[4]{};
        int transferPipe[2] = {-1, -1};
        Require(pipe_nid_postfix(transferPipe) == 0);
        Require(read_nid_postfix(-1, nullptr, 1) == -1 && *__error_nid_postfix() == 9);
        Require(write_nid_postfix(-1, nullptr, 1) == -1 && *__error_nid_postfix() == 9);
        Require(sceKernelRead(-1, nullptr, 1) == static_cast<int>(0x80020009u));
        Require(sceKernelWrite(-1, nullptr, 1) == static_cast<int>(0x80020009u));
        Require(read_nid_postfix(locked, nullptr, 1) == -1 && *__error_nid_postfix() == 14);
        Require(pread_nid_postfix(-1, transfer, 1, -1) == -1 && *__error_nid_postfix() == 9);
        Require(pread_nid_postfix(-1, nullptr, 1, 0) == -1 && *__error_nid_postfix() == 9);
        Require(sceKernelPread(-1, transfer, 1, -1) == static_cast<int>(0x80020009u));
        Require(pread_nid_postfix(transferPipe[0], transfer, 1, -1) == -1 && *__error_nid_postfix() == 29);
        Require(pread_nid_postfix(locked, transfer, 1, -1) == -1 && *__error_nid_postfix() == 22);
        Require(pread_nid_postfix(locked, nullptr, 1, -1) == -1 && *__error_nid_postfix() == 22);
        Require(pread_nid_postfix(locked, nullptr, 1, 0) == -1 && *__error_nid_postfix() == 14);
        Require(close_nid_postfix(transferPipe[0]) == 0 && close_nid_postfix(transferPipe[1]) == 0);
    }
    Require(lseek_nid_postfix(locked, 4, 0) == 4);
    Require(lseek_nid_postfix(locked, INT64_MAX, 1) == -1 && *__error_nid_postfix() == 84);
    Require(lseek_nid_postfix(locked, 0, 1) == 4);
    Require(lseek_nid_postfix(locked, -1, 0) == -1 && *__error_nid_postfix() == 22);
    const std::int64_t lockedSize = lseek_nid_postfix(locked, 0, 2);
    Require(lockedSize >= 0);
    Require(lseek_nid_postfix(locked, INT64_MAX - lockedSize + 1, 2) == -1 && *__error_nid_postfix() == 84);
    Require(lseek_nid_postfix(locked, 0, 1) == lockedSize);
    Require(flock_nid_postfix(-1, 2 | 4) == -1 && *__error_nid_postfix() == 9);
    Require(flock_nid_postfix(0x7fffffff, 1) == -1 && *__error_nid_postfix() == 9);
    int flockPipe[2] = {-1, -1};
    Require(pipe_nid_postfix(flockPipe) == 0);
    Require(flock_nid_postfix(flockPipe[0], 2 | 4) == -1 && *__error_nid_postfix() == 45);
    Require(flock_nid_postfix(flockPipe[1], 8) == -1 && *__error_nid_postfix() == 45);
    Require(close_nid_postfix(flockPipe[0]) == 0 && close_nid_postfix(flockPipe[1]) == 0);
    Require(close_nid_postfix(locked) == 0);
    const int recycled = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(recycled >= 0 && flock_nid_postfix(recycled, 8) == 0);
    Require(flock_nid_postfix(recycled, 2 | 4) == 0 && sceKernelClose(recycled) == 0);
    const int kernelRecycled = sceKernelOpen(presentName.c_str(), 0, 0);
    Require(kernelRecycled >= 0 && flock_nid_postfix(kernelRecycled, 8) == 0);
    Require(flock_nid_postfix(other, 0) == -1 && *__error_nid_postfix() == 9);
    Require(flock_nid_postfix(other, 4 | 0x10) == -1 && *__error_nid_postfix() == 9);
    Require(flock_nid_postfix(kernelRecycled, 2 | 4 | 0x10) == 0);
    Require(flock_nid_postfix(kernelRecycled, 8 | 2) == 0);
    Require(flock_nid_postfix(other, 2 | 4) == 0 && flock_nid_postfix(other, 8) == 0);
    Require(sceKernelClose(kernelRecycled) == 0 && close_nid_postfix(other) == 0);
    const int holder = open_nid_postfix(presentName.c_str(), 0, 0);
    const int contender = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(holder >= 0 && contender >= 0 && flock_nid_postfix(holder, 2 | 4) == 0);
    Require(flock_nid_postfix(contender, 2 | 4) == -1 && *__error_nid_postfix() == 35);
    Require(flock_nid_postfix(contender, 1 | 4) == -1 && *__error_nid_postfix() == 35);
    Require(flock_nid_postfix(holder, 1 | 4) == 0 && flock_nid_postfix(contender, 1 | 4) == 0);
    Require(flock_nid_postfix(contender, 2 | 4) == -1 && *__error_nid_postfix() == 35);
    Require(flock_nid_postfix(holder, 8) == 0 && flock_nid_postfix(contender, 2 | 4) == 0);
    Require(flock_nid_postfix(contender, 8) == 0);
    Require(flock_nid_postfix(holder, 1 | 2 | 4 | 0x10) == 0);
    Require(flock_nid_postfix(contender, 1 | 4) == -1 && *__error_nid_postfix() == 35);
    Require(flock_nid_postfix(holder, 8) == 0);
    Require(close_nid_postfix(contender) == 0 && close_nid_postfix(holder) == 0);
    {
        const auto lockedFile = root / "open-lock.txt";
        const auto lockedName = lockedFile.string();
        constexpr int sharedNonblocking = SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_NONBLOCK;
        constexpr int exclusiveNonblocking = SCE_KERNEL_O_EXLOCK | SCE_KERNEL_O_NONBLOCK;
        const int writer = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXLOCK, 0644);
        Require(writer >= 0 && write_nid_postfix(writer, "lock", 4) == 4);
        const int spare = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY, 0);
        Require(spare >= 0 && flock_nid_postfix(spare, 1 | 4) == -1 && *__error_nid_postfix() == 35);
        Require(close_nid_postfix(spare) == 0);
        Require(open_nid_postfix(lockedName.c_str(), sharedNonblocking, 0) == -1 && *__error_nid_postfix() == 35);
        Require(_open_nid_postfix(lockedName.c_str(), sharedNonblocking) == -1 && *__error_nid_postfix() == 35);
        Require(sceKernelOpen(lockedName.c_str(), sharedNonblocking | SCE_KERNEL_O_EXLOCK, 0) == static_cast<int>(0x80020023u));
        Require(sceKernelOpen(lockedName.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_TRUNC | exclusiveNonblocking, 0) == static_cast<int>(0x80020023u));
        Require(open_nid_postfix(lockedName.c_str(), sharedNonblocking | SCE_KERNEL_O_TRUNC, 0) == -1 && *__error_nid_postfix() == 35);
        Require(sceKernelOpen(lockedName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC | exclusiveNonblocking, 0) == static_cast<int>(0x80020023u));
        Require(std::filesystem::file_size(lockedFile) == 4);
        const int reused = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY, 0);
        Require(reused == spare && close_nid_postfix(reused) == 0);
        Require(close_nid_postfix(writer) == 0);
        const int first = open_nid_postfix(lockedName.c_str(), sharedNonblocking, 0);
        const int second = sceKernelOpen(lockedName.c_str(), sharedNonblocking, 0);
        Require(first >= 0 && second >= 0);
        Require(open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDWR | exclusiveNonblocking, 0) == -1 && *__error_nid_postfix() == 35);
        Require(open_nid_postfix(lockedName.c_str(), sharedNonblocking | SCE_KERNEL_O_EXLOCK, 0) == -1 && *__error_nid_postfix() == 35);
        Require(close_nid_postfix(first) == 0 && sceKernelClose(second) == 0);
        const int truncating = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_TRUNC | exclusiveNonblocking, 0);
        Require(truncating >= 0 && std::filesystem::file_size(lockedFile) == 0);
        Require(open_nid_postfix(lockedName.c_str(), sharedNonblocking, 0) == -1 && *__error_nid_postfix() == 35);
        Require(close_nid_postfix(truncating) == 0);
        const int directoryShared = open_nid_postfix(rootName.c_str(), sharedNonblocking, 0);
        const int directoryOther = open_nid_postfix(rootName.c_str(), sharedNonblocking, 0);
        Require(directoryShared >= 0 && directoryOther >= 0);
        Require(open_nid_postfix(rootName.c_str(), SCE_KERNEL_O_RDONLY | exclusiveNonblocking, 0) == -1 && *__error_nid_postfix() == 35);
        Require(close_nid_postfix(directoryShared) == 0 && close_nid_postfix(directoryOther) == 0);
        const int directoryExclusive = open_nid_postfix(rootName.c_str(), SCE_KERNEL_O_RDONLY | exclusiveNonblocking, 0);
        Require(directoryExclusive >= 0 && close_nid_postfix(directoryExclusive) == 0);
        for (const int lock : {SCE_KERNEL_O_SHLOCK, SCE_KERNEL_O_EXLOCK}) {
            const int seed = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_WRONLY, 0);
            Require(seed >= 0 && write_nid_postfix(seed, "sample", 6) == 6 && close_nid_postfix(seed) == 0);
            const int fd = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC | lock, 0);
            Require(fd >= 0 && std::filesystem::file_size(lockedFile) == 0);
            Require(write_nid_postfix(fd, "x", 1) == -1 && *__error_nid_postfix() == 9);
            Require(close_nid_postfix(fd) == 0);
        }
        for (const int create : {0, SCE_KERNEL_O_CREAT}) {
            const int seed = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_WRONLY, 0);
            Require(seed >= 0 && write_nid_postfix(seed, "sample", 6) == 6 && close_nid_postfix(seed) == 0);
            const int fd = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC | create, 0644);
            Require(fd >= 0 && std::filesystem::file_size(lockedFile) == 0);
            Require(write_nid_postfix(fd, "x", 1) == -1 && *__error_nid_postfix() == 9);
            Require(close_nid_postfix(fd) == 0);
        }
        Require(open_nid_postfix(missingName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC, 0) == -1 && *__error_nid_postfix() == 2);
        {
            const int seed = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_WRONLY, 0);
            Require(seed >= 0 && write_nid_postfix(seed, "sample", 6) == 6 && close_nid_postfix(seed) == 0);
#ifdef _WIN32
            Require(chmod_nid_postfix(lockedName.c_str(), 0444) == 0);
            Require(open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC, 0) == -1 && *__error_nid_postfix() == 13);
            Require(std::filesystem::file_size(lockedFile) == 6 && chmod_nid_postfix(lockedName.c_str(), 0644) == 0);
#endif
        }
        constexpr int readTruncateShared = SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_TRUNC | SCE_KERNEL_O_SHLOCK;
        const int probe = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDONLY, 0);
        Require(probe >= 0 && close_nid_postfix(probe) == 0);
        Require(open_nid_postfix(missingName.c_str(), readTruncateShared, 0) == -1 && *__error_nid_postfix() == 2);
        Require(open_nid_postfix(rootName.c_str(), readTruncateShared, 0) == -1 && *__error_nid_postfix() == 21);
        const int afterRefusals = open_nid_postfix(lockedName.c_str(), SCE_KERNEL_O_RDWR | exclusiveNonblocking, 0);
        Require(afterRefusals == probe && close_nid_postfix(afterRefusals) == 0);
        Require(unlink_nid_postfix(lockedName.c_str()) == 0);
    }
    {
        const int holder = sceKernelOpen("/dev/random", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_EXLOCK, 0);
        Require(holder >= 0);
        Require(sceKernelOpen("/dev/urandom", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_NONBLOCK, 0) == static_cast<int>(0x80020023u));
        Require(open_nid_postfix("/dev/random", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_EXLOCK | SCE_KERNEL_O_NONBLOCK, 0) == -1 && *__error_nid_postfix() == 35);
        const int copy = dup_nid_postfix(holder);
        Require(copy >= 0 && close_nid_postfix(holder) == 0);
        Require(open_nid_postfix("/dev/urandom", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_NONBLOCK, 0) == -1 && *__error_nid_postfix() == 35);
        Require(flock_nid_postfix(copy, 8) == 0);
        const int shared = open_nid_postfix("/dev/urandom", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_SHLOCK, 0);
        unsigned char bytes[8]{};
        Require(shared >= 0 && read_nid_postfix(shared, bytes, sizeof(bytes)) == sizeof(bytes));
        Require(close_nid_postfix(shared) == 0 && close_nid_postfix(copy) == 0);
    }
    Require(open_nid_postfix(missingName.c_str(), 0, 0) == -1 && *__error_nid_postfix() == 2);
    Require(_open_nid_postfix(missingName.c_str(), 0) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelOpen(missingName.c_str(), 0, 0) == static_cast<int>(0x80020002u));
    Require(open_nid_postfix(presentName.c_str(), 0x0a02, 0644) == -1 && *__error_nid_postfix() == 17);
    Require(_open_nid_postfix(presentName.c_str(), 0x0a02, 0644) == -1 && *__error_nid_postfix() == 17);
    Require(open_nid_postfix(rootName.c_str(), 0x0a02, 0644) == -1 && *__error_nid_postfix() == 17);
    Require(open_nid_postfix(rootName.c_str(), 0x0a00, 0644) == -1 && *__error_nid_postfix() == 17);
    Require(open_nid_postfix(rootName.c_str(), 0x0200, 0644) == -1 && *__error_nid_postfix() == 21);
    Require(open_nid_postfix(rootName.c_str(), 0x0002, 0) == -1 && *__error_nid_postfix() == 21);
    Require(open_nid_postfix(rootName.c_str(), 0x0001, 0) == -1 && *__error_nid_postfix() == 21);
    const int syncedDirectory = open_nid_postfix(rootName.c_str(), 0, 0);
    Require(syncedDirectory >= 0 && sceKernelFsync(syncedDirectory) == 0 && fdatasync_nid_postfix(syncedDirectory) == 0);
    Require(sceKernelFdatasync(syncedDirectory) == 0 && close_nid_postfix(syncedDirectory) == 0);
    const int syncedReader = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(syncedReader >= 0 && sceKernelFsync(syncedReader) == 0 && fdatasync_nid_postfix(syncedReader) == 0);
    Require(sceKernelFdatasync(syncedReader) == 0 && close_nid_postfix(syncedReader) == 0);
    Require(sceKernelChmod_nid_postfix(presentName.c_str(), 0400) == 0);
    const int syncedLocked = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(syncedLocked >= 0 && sceKernelFsync(syncedLocked) == 0 && close_nid_postfix(syncedLocked) == 0);
    Require(sceKernelChmod_nid_postfix(presentName.c_str(), 0600) == 0);
    const int directoryDescriptor = open_nid_postfix(rootName.c_str(), 0, 0);
    Require(directoryDescriptor >= 0);
    char directoryBytes[8]{};
    KernelIovec directoryVector[2] = {{directoryBytes, 3}, {directoryBytes + 3, 5}};
    Require(read_nid_postfix(directoryDescriptor, directoryBytes, sizeof(directoryBytes)) == -1 && *__error_nid_postfix() == 21);
    Require(sceKernelRead(directoryDescriptor, directoryBytes, sizeof(directoryBytes)) == static_cast<int>(0x80020015u));
    Require(sceKernelReadv(directoryDescriptor, directoryVector, 2) == static_cast<int>(0x80020015u));
    Require(sceKernelPread(directoryDescriptor, directoryBytes, sizeof(directoryBytes), 0) == static_cast<int>(0x80020015u));
    Require(sceKernelPreadv(directoryDescriptor, directoryVector, 2, 0) == static_cast<int>(0x80020015u));
    Require(sceKernelPwrite(directoryDescriptor, "x", 1, 0) == static_cast<int>(0x80020009u));
    Require(sceKernelWrite(directoryDescriptor, "x", 1) == static_cast<int>(0x80020009u));
    Require(write_nid_postfix(directoryDescriptor, "x", 1) == -1 && *__error_nid_postfix() == 9);
    Require(pwrite_nid_disambig1_nid_postfix(directoryDescriptor, "x", 1, 0) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelWritev(directoryDescriptor, directoryVector, 2) == static_cast<int>(0x80020009u));
    Require(sceKernelPwritev(directoryDescriptor, directoryVector, 2, 0) == static_cast<int>(0x80020009u));
    std::vector<char> listing(4096);
    Require(sceKernelGetdents(directoryDescriptor, listing.data(), static_cast<int>(listing.size())) > 0);
    const int plainFile = open_nid_postfix(presentName.c_str(), 0, 0);
    Require(plainFile >= 0);
    Require(sceKernelGetdents(plainFile, listing.data(), static_cast<int>(listing.size())) == static_cast<int>(0x80020016u));
    Require(getdents_nid_postfix(plainFile, listing.data(), static_cast<int>(listing.size())) == -1 && *__error_nid_postfix() == 22);
    int64_t plainBase = 0;
    Require(getdirentries_nid_postfix(plainFile, listing.data(), static_cast<int>(listing.size()), &plainBase) == -1 && *__error_nid_postfix() == 22);
    Require(close_nid_postfix(plainFile) == 0);
    Require(close_nid_postfix(directoryDescriptor) == 0);
    const int flaggedDirectory = sceKernelOpen(rootName.c_str(), 0x20000, 0);
    FileStat directoryStatus{};
    Require(flaggedDirectory >= 0 && sceKernelFstat(flaggedDirectory, &directoryStatus) == 0 && directoryStatus.st_blksize == 0x10000);
    Require(sceKernelStat(rootName.c_str(), &directoryStatus) == 0 && directoryStatus.st_blksize == 0x10000);
    FileStat fileStatus{};
    Require(sceKernelStat(presentName.c_str(), &fileStatus) == 0 && fileStatus.st_blksize == 0x10000);
    fileStatus = {};
    Require(lstat_nid_postfix(presentName.c_str(), &fileStatus) == 0 && fileStatus.st_blksize == 0x10000);
    const int sizedFile = sceKernelOpen(presentName.c_str(), 0, 0);
    fileStatus = {};
    Require(sizedFile >= 0 && sceKernelFstat(sizedFile, &fileStatus) == 0 && fileStatus.st_blksize == 0x10000 && sceKernelClose(sizedFile) == 0);
    Require(sceKernelClose(flaggedDirectory) == 0);
    std::vector<char> entries(4096);
    for (const auto& directoryName : {std::string("/"), std::string("."), rootName + "/", rootName + "/.."}) {
        const int listed = sceKernelOpen(directoryName.c_str(), 0x20000, 0);
        Require(listed >= 0);
        int read = sceKernelGetdents(listed, entries.data(), static_cast<int>(entries.size()));
        Require(read > 0);
        while (read > 0) read = sceKernelGetdents(listed, entries.data(), static_cast<int>(entries.size()));
        Require(read == 0 && sceKernelClose(listed) == 0);
    }
    Require(open_nid_postfix(presentName.c_str(), 0x20000, 0) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelOpen(presentName.c_str(), 0x20000, 0) == static_cast<int>(0x80020014u));
    Require(sceKernelOpen(presentName.c_str(), 0x20402, 0) == static_cast<int>(0x80020014u));
    Require(std::filesystem::file_size(present) == 5);
    Require(sceKernelOpen(missingName.c_str(), 0x20000, 0) == static_cast<int>(0x80020002u));
    const auto invalidFlagsName = (root / "invalid-flags.txt").string();
    Require(sceKernelOpen(presentName.c_str(), 3, 0) == static_cast<int>(0x80020016u));
    Require(sceKernelOpen(missingName.c_str(), 0x203, 0600) == static_cast<int>(0x80020016u));
    Require(open_nid_postfix(presentName.c_str(), 3, 0) == -1 && *__error_nid_postfix() == 22);
    Require(_open_nid_postfix(presentName.c_str(), 0x403) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelOpen(invalidFlagsName.c_str(), 0x20a02, 0600) == static_cast<int>(0x80020016u));
    Require(open_nid_postfix(invalidFlagsName.c_str(), 0x20a00, 0600) == -1 && *__error_nid_postfix() == 22);
    Require(!std::filesystem::exists(invalidFlagsName));
    Require(sceKernelOpen(missingName.c_str(), 0x20200, 0600) == static_cast<int>(0x80020002u));
    Require(!std::filesystem::exists(missing));
    Require(sceKernelOpen(presentName.c_str(), 0x20200, 0600) == static_cast<int>(0x80020014u));
    Require(open_nid_postfix(presentName.c_str(), 0x20200, 0600) == -1 && *__error_nid_postfix() == 20);
    const int lookedUpDirectory = sceKernelOpen(rootName.c_str(), 0x20200, 0);
    Require(lookedUpDirectory >= 0 && sceKernelClose(lookedUpDirectory) == 0);
    Require(sceKernelOpen(rootName.c_str(), 0x20202, 0) == static_cast<int>(0x80020015u));
    Require(open_nid_postfix(nullptr, 3, 0) == -1 && *__error_nid_postfix() == 22);
    Require(open_nid_postfix("", 0x20a00, 0600) == -1 && *__error_nid_postfix() == 22);
    Require(_open_nid_postfix(nullptr, 0x403) == -1 && *__error_nid_postfix() == 22);
    Require(_open_nid_postfix("", 3) == -1 && *__error_nid_postfix() == 22);
    Require(std::filesystem::file_size(present) == 5);
    Require(open_nid_postfix("", 0, 0) == -1 && *__error_nid_postfix() == 2);
    Require(_open_nid_postfix("", 0) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelOpen("", 0, 0) == static_cast<int>(0x80020002u));
    Require(open_nid_postfix(nullptr, 0, 0) == -1 && *__error_nid_postfix() == 14);
    Require(_open_nid_postfix(nullptr, 0) == -1 && *__error_nid_postfix() == 14);
    const auto created = root / "created.txt";
    const int createdDescriptor = creat_nid_postfix(created.string().c_str(), 0644);
    Require(createdDescriptor >= 0);
    Require(write_nid_postfix(createdDescriptor, "created", 7) == 7 && close_nid_postfix(createdDescriptor) == 0);
    Require(std::filesystem::file_size(created) == 7);
    const int truncatedDescriptor = creat_nid_postfix(created.string().c_str(), 0600);
    Require(truncatedDescriptor >= 0 && close_nid_postfix(truncatedDescriptor) == 0);
    Require(std::filesystem::file_size(created) == 0);
    Require(unlink_nid_postfix(created.string().c_str()) == 0);
    Require(creat_nid_postfix((root / "absent" / "child.txt").string().c_str(), 0644) == -1 &&
        *__error_nid_postfix() == 2);
    Require(creat_nid_postfix(rootName.c_str(), 0644) == -1 && *__error_nid_postfix() == 21);
    Require(creat_nid_postfix("", 0644) == -1 && *__error_nid_postfix() == 2);
    Require(creat_nid_postfix(nullptr, 0644) == -1 && *__error_nid_postfix() == 14);
    Require(rmdir_nid_postfix(rootName.c_str()) == -1 && *__error_nid_postfix() == 66);
    Require(sceKernelRmdir(rootName.c_str()) == static_cast<int>(0x80020042u));
    Require(rmdir_nid_postfix(presentName.c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(rmdir_nid_postfix(missingName.c_str()) == -1 && *__error_nid_postfix() == 2);
    const auto lockedFile = [&](const char* name) {
        const auto locked = root / name;
        { std::ofstream stream(locked); stream << "removable"; }
        Require(sceKernelChmod_nid_postfix(locked.string().c_str(), 0400) == 0);
        return locked;
    };
    const auto lockedPosix = lockedFile("locked-posix");
    Require(unlink_nid_postfix(lockedPosix.string().c_str()) == 0 && !std::filesystem::exists(lockedPosix));
    const auto lockedKernel = lockedFile("locked-kernel");
    Require(sceKernelUnlink(lockedKernel.string().c_str()) == 0 && !std::filesystem::exists(lockedKernel));
    const auto lockedDirectory = [&](const char* name) {
        const auto locked = root / name;
        Require(mkdir_nid_postfix(locked.string().c_str(), 0700) == 0);
        Require(sceKernelChmod_nid_postfix(locked.string().c_str(), 0555) == 0);
        return locked;
    };
    const auto lockedDirectoryPosix = lockedDirectory("locked-directory-posix");
    Require(rmdir_nid_postfix(lockedDirectoryPosix.string().c_str()) == 0 && !std::filesystem::exists(lockedDirectoryPosix));
    const auto lockedDirectoryKernel = lockedDirectory("locked-directory-kernel");
    Require(sceKernelRmdir(lockedDirectoryKernel.string().c_str()) == 0 && !std::filesystem::exists(lockedDirectoryKernel));
    const auto underFile = presentName + "/child";
    const auto deepUnderFile = presentName + "/child/leaf";
    Require(mkdir_nid_postfix(underFile.c_str(), 0700) == -1 && *__error_nid_postfix() == 20);
    Require(mkdir_nid_postfix(deepUnderFile.c_str(), 0700) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelMkdir(underFile.c_str(), 0700) == static_cast<int>(0x80020014u));
    Require(sceKernelMkdir(deepUnderFile.c_str(), 0700) == static_cast<int>(0x80020014u));
    for (int round = 0; round < 500; ++round) {
        const auto contested = (std::filesystem::path(presentName).parent_path() / ("contested-" + std::to_string(round))).string();
        std::array<int, 4> results{};
        std::latch start(results.size());
        std::vector<std::thread> creators;
        for (auto& result : results) {
            creators.emplace_back([&start, &contested, &result] {
                start.arrive_and_wait();
                result = sceKernelMkdir(contested.c_str(), 0700);
            });
        }
        for (auto& creator : creators) creator.join();
        Require(std::ranges::count(results, 0) == 1);
        Require(std::ranges::count(results, static_cast<int>(0x80020011u)) == static_cast<std::ptrdiff_t>(results.size()) - 1);
        Require(rmdir_nid_postfix(contested.c_str()) == 0);
    }
    Require(rmdir_nid_postfix(underFile.c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelRmdir(deepUnderFile.c_str()) == static_cast<int>(0x80020014u));
    Require(rmdir_nid_postfix((presentName + "/").c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(rmdir_nid_postfix((missingName + "/").c_str()) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelRmdir((presentName + "/").c_str()) == static_cast<int>(0x80020014u));
    Require(sceKernelRmdir((missingName + "/").c_str()) == static_cast<int>(0x80020002u));
    const auto missingChild = missingName + "/child";
    for (const auto* blocked : {&underFile, &deepUnderFile, &missingChild}) {
        const int expected = blocked == &missingChild ? 2 : 20;
        FileStat blockedStatus{};
        Require(open_nid_postfix(blocked->c_str(), 0, 0) == -1 && *__error_nid_postfix() == expected);
        Require(open_nid_postfix(blocked->c_str(), 0x202, 0644) == -1 && *__error_nid_postfix() == expected);
        Require(stat_nid_postfix(blocked->c_str(), &blockedStatus) == -1 && *__error_nid_postfix() == expected);
        Require(lstat_nid_postfix(blocked->c_str(), &blockedStatus) == -1 && *__error_nid_postfix() == expected);
        Require(access_nid_postfix(blocked->c_str(), 0) == -1 && *__error_nid_postfix() == expected);
        Require(unlink_nid_postfix(blocked->c_str()) == -1 && *__error_nid_postfix() == expected);
        Require(chmod_nid_postfix(blocked->c_str(), 0644) == -1 && *__error_nid_postfix() == expected);
        Require(sceKernelTruncate_nid_postfix(blocked->c_str(), 0) == static_cast<int>(0x80020000u | static_cast<unsigned>(expected)));
        Require(sceKernelUtimes_nid_postfix(blocked->c_str(), nullptr) == static_cast<int>(0x80020000u | static_cast<unsigned>(expected)));
        Require(rename_nid_postfix(blocked->c_str(), (root / "renamed-target").string().c_str()) == -1 && *__error_nid_postfix() == expected);
        if (blocked != &missingChild) Require(rename_nid_postfix(presentName.c_str(), blocked->c_str()) == -1 && *__error_nid_postfix() == expected);
        Require(remove_nid_postfix(blocked->c_str()) == -1 && *__error_nid_postfix() == expected);
        Require(opendir_nid_postfix(blocked->c_str()) == nullptr && *__error_nid_postfix() == expected);
        Require(chdir_nid_postfix(blocked->c_str()) == -1 && *__error_nid_postfix() == expected);
        for (const char* openMode : {"r", "w"}) {
            Require(fopen_nid_postfix(blocked->c_str(), openMode) == nullptr && *__error_nid_postfix() == expected);
        }
    }
    const auto linkedDirectory = root / "linked-directory";
    const auto directoryLink = root / "directory-link";
    const auto danglingDirectoryLink = root / "dangling-directory-link";
    Require(std::filesystem::create_directory(linkedDirectory));
#ifdef _WIN32
    constexpr DWORD DirectoryLinkFlags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (CreateSymbolicLinkW(directoryLink.c_str(), L"linked-directory", DirectoryLinkFlags) == 0) {
        Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
        std::fprintf(stderr, "Windows directory link checks skipped: creating symbolic links needs Developer Mode or administrator rights\n");
    } else {
        Require(CreateSymbolicLinkW(danglingDirectoryLink.c_str(), L"missing-directory", DirectoryLinkFlags) != 0);
        Require(rmdir_nid_postfix(directoryLink.string().c_str()) == -1 && *__error_nid_postfix() == 20);
        Require(sceKernelRmdir(directoryLink.string().c_str()) == static_cast<int>(0x80020014u));
        Require(rmdir_nid_postfix(danglingDirectoryLink.string().c_str()) == -1 && *__error_nid_postfix() == 20);
        Require((GetFileAttributesW(directoryLink.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && std::filesystem::is_directory(linkedDirectory));
        Require(unlink_nid_postfix((root / "directory-li*").string().c_str()) == -1 && *__error_nid_postfix() != 5 && (GetFileAttributesW(directoryLink.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        Require(unlink_nid_postfix(directoryLink.string().c_str()) == 0 && unlink_nid_postfix(danglingDirectoryLink.string().c_str()) == 0);
    }
#else
    std::filesystem::create_directory_symlink("linked-directory", directoryLink);
    std::filesystem::create_directory_symlink("missing-directory", danglingDirectoryLink);
    Require(rmdir_nid_postfix(directoryLink.string().c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelRmdir(directoryLink.string().c_str()) == static_cast<int>(0x80020014u));
    Require(rmdir_nid_postfix(danglingDirectoryLink.string().c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(std::filesystem::is_symlink(directoryLink) && std::filesystem::is_directory(linkedDirectory));
    Require(unlink_nid_postfix(directoryLink.string().c_str()) == 0 && unlink_nid_postfix(danglingDirectoryLink.string().c_str()) == 0);
#endif
    Require(rmdir_nid_postfix(linkedDirectory.string().c_str()) == 0 && !std::filesystem::exists(linkedDirectory));
    const auto dotDirectory = root / "dot-directory";
    Require(std::filesystem::create_directory(dotDirectory));
    const auto dotDirectoryName = dotDirectory.string() + "/.";
    const auto dotDirectoryTrailingName = dotDirectoryName + "/";
    Require(rmdir_nid_postfix(dotDirectoryName.c_str()) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelRmdir(dotDirectoryName.c_str()) == static_cast<int>(0x80020016u));
    Require(remove_nid_postfix(dotDirectoryName.c_str()) == -1 && *__error_nid_postfix() == 22);
    Require(rmdir_nid_postfix(dotDirectoryTrailingName.c_str()) == -1 && *__error_nid_postfix() == 22);
    Require(sceKernelRmdir(dotDirectoryTrailingName.c_str()) == static_cast<int>(0x80020016u));
    Require(remove_nid_postfix(dotDirectoryTrailingName.c_str()) == -1 && *__error_nid_postfix() == 22);
    Require(std::filesystem::is_directory(dotDirectory));
    const auto dotFileName = presentName + "/.";
    Require(rmdir_nid_postfix(dotFileName.c_str()) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelRmdir(dotFileName.c_str()) == static_cast<int>(0x80020014u));
    Require(remove_nid_postfix(dotFileName.c_str()) == -1 && *__error_nid_postfix() == 20);
    const auto dotMissingName = missingName + "/.";
    Require(rmdir_nid_postfix(dotMissingName.c_str()) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelRmdir(dotMissingName.c_str()) == static_cast<int>(0x80020002u));
    Require(remove_nid_postfix(dotMissingName.c_str()) == -1 && *__error_nid_postfix() == 2);
    const auto missingParentLeaf = rootName + "/missing/leaf";
    Require(sceKernelMkdir(missingParentLeaf.c_str(), 0700) == static_cast<int>(0x80020002u));
#ifndef _WIN32
    const auto longLeaf = rootName + "/" + std::string(300, 'n');
    Require(sceKernelMkdir(longLeaf.c_str(), 0700) == static_cast<int>(0x8002003fu));
    Require(mkdir_nid_postfix(longLeaf.c_str(), 0700) == -1 && *__error_nid_postfix() == 63);
    FileStat unreachable{};
    Require(sceKernelOpen(longLeaf.c_str(), 0, 0) == static_cast<int>(0x8002003fu));
    Require(sceKernelOpen(longLeaf.c_str(), 0x201, 0600) == static_cast<int>(0x8002003fu));
    Require(open_nid_postfix(longLeaf.c_str(), 0, 0) == -1 && *__error_nid_postfix() == 63);
    Require(sceKernelUnlink(longLeaf.c_str()) == static_cast<int>(0x8002003fu));
    Require(unlink_nid_postfix(longLeaf.c_str()) == -1 && *__error_nid_postfix() == 63);
    Require(sceKernelStat(longLeaf.c_str(), &unreachable) == static_cast<int>(0x8002003fu));
    Require(stat_nid_postfix(longLeaf.c_str(), &unreachable) == -1 && *__error_nid_postfix() == 63);
    const auto loop = root / "loop";
    std::filesystem::create_symlink("loop", loop);
    const auto loopName = loop.string();
    const auto underLoop = loopName + "/leaf";
    Require(sceKernelOpen(loopName.c_str(), 0, 0) == static_cast<int>(0x8002003eu));
    Require(open_nid_postfix(loopName.c_str(), 0, 0) == -1 && *__error_nid_postfix() == 62);
    Require(sceKernelStat(loopName.c_str(), &unreachable) == static_cast<int>(0x8002003eu));
    Require(stat_nid_postfix(loopName.c_str(), &unreachable) == -1 && *__error_nid_postfix() == 62);
    Require(sceKernelUnlink(underLoop.c_str()) == static_cast<int>(0x8002003eu));
    Require(unlink_nid_postfix(underLoop.c_str()) == -1 && *__error_nid_postfix() == 62);
    Require(unlink_nid_postfix(loopName.c_str()) == 0 && !std::filesystem::is_symlink(loop));
#endif
    const auto invalidNameUnderFile = presentName + "/a:b/x";
    Require(mkdir_nid_postfix(invalidNameUnderFile.c_str(), 0700) == -1 && *__error_nid_postfix() == 20);
    Require(sceKernelMkdir(invalidNameUnderFile.c_str(), 0700) == static_cast<int>(0x80020014u));
    const auto trailingPosix = root / "trailing_posix";
    const auto trailingKernel = root / "trailing_kernel";
    const auto trailingPosixName = trailingPosix.string() + "/";
    const auto trailingKernelName = trailingKernel.string() + "/";
    Require(mkdir_nid_postfix(trailingPosixName.c_str(), 0700) == 0 && std::filesystem::is_directory(trailingPosix));
    Require(sceKernelMkdir(trailingKernelName.c_str(), 0700) == 0 && std::filesystem::is_directory(trailingKernel));
    Require(rmdir_nid_postfix(trailingPosix.string().c_str()) == 0 && sceKernelRmdir(trailingKernel.string().c_str()) == 0);
    Require(!std::filesystem::exists(trailingPosix) && !std::filesystem::exists(trailingKernel));
    Require(std::filesystem::is_regular_file(present));
    Require(rmdir_nid_postfix("") == -1 && *__error_nid_postfix() == 2);
    Require(rmdir_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(unlink_nid_postfix(missingName.c_str()) == -1 && *__error_nid_postfix() == 2);
    Require(sceKernelUnlink(missingName.c_str()) == static_cast<int>(0x80020002u));
    Require(sceKernelUnlink("") == static_cast<int>(0x80020002u));
    Require(unlink_nid_postfix("") == -1 && *__error_nid_postfix() == 2);
    Require(unlink_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(unlink_nid_postfix(rootName.c_str()) == -1 && *__error_nid_postfix() == 1 && std::filesystem::is_directory(root));
    Require(sceKernelUnlink(rootName.c_str()) == static_cast<int>(0x80020001u));
    const int closable = sceKernelOpen(presentName.c_str(), 0, 0);
    Require(closable >= 0 && sceKernelClose(closable) == 0);
    Require(sceKernelClose(closable) == static_cast<int>(0x80020009u));
    Require(sceKernelClose(-1) == static_cast<int>(0x80020009u));
    for (const char* device : {"/dev/urandom", "/dev/random"}) {
        const int random = open_nid_postfix(device, 0, 0);
        Require(random >= 0);
        unsigned char first[64]{};
        unsigned char second[64]{};
        Require(read_nid_postfix(random, first, sizeof(first)) == sizeof(first));
        Require(read_nid_postfix(random, second, 3) == 3);
        Require(std::memcmp(first, second, sizeof(first)) != 0 && second[3] == 0);
        Require(close_nid_postfix(random) == 0);
        auto* stream = fopen_nid_postfix(device, "rb");
        Require(stream != nullptr);
        Require(setvbuf_nid_postfix(stream, nullptr, 2, 0) == 0);
        std::memset(first, 0, sizeof(first));
        std::memset(second, 0, sizeof(second));
        Require(fread_nid_postfix(first, 1, sizeof(first), stream) == sizeof(first));
        Require(fread_nid_postfix(second, 8, 8, stream) == 8);
        Require(std::memcmp(first, second, sizeof(first)) != 0);
        Require(feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0);
        flockfile_nid_postfix(stream);

        Require(fread_nid_postfix(first, 1, 4, stream) == 4);
        funlockfile_nid_postfix(stream);

        Require(ftrylockfile_nid_postfix(stream) == 0);
        funlockfile_nid_postfix(stream);

        Require(fflush_nid_postfix(stream) == 0);
        {
            std::array<int, 256> characters{};
            *__error_nid_postfix() = 1234;
            for (std::size_t index = 0; index < characters.size(); ++index) {
                switch (index % 4) {
                case 0: characters[index] = fgetc_nid_postfix(stream); break;
                case 1: characters[index] = getc_nid_postfix(stream); break;
                case 2: characters[index] = getc_unlocked_nid_postfix(stream); break;
                default: characters[index] = __srget_nid_postfix(stream); break;
                }
                Require(characters[index] >= 0 && characters[index] <= 255);
            }
            Require(*__error_nid_postfix() == 1234);
            Require(std::any_of(characters.begin(), characters.end(), [&](int value) { return value != characters[0]; }));
            Require(feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0);
            Require(fwide_nid_postfix(stream, 0) < 0);
        }
        {
            char* line = nullptr;
            std::size_t capacity = 0;
            bool wideRejected = false;
            bool lineRejected = false;
            try {
                fgetwc_nid_postfix(stream);
            } catch (const std::runtime_error&) {
                wideRejected = true;
            }
            try {
                getdelim_nid_postfix(&line, &capacity, '\n', stream);
            } catch (const std::runtime_error&) {
                lineRejected = true;
            }
            Require(wideRejected && lineRejected && line == nullptr && capacity == 0);
            Require(feof_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0);
        }
        {
            const std::array<std::function<bool()>, 8> writes{
                [&] { return fputc_nid_postfix('a', stream) == -1; },
                [&] { return putc_nid_postfix('a', stream) == -1; },
                [&] { return putc_unlocked_nid_postfix('a', stream) == -1; },
                [&] { return __swbuf_nid_postfix('a', stream) == -1; },
                [&] { return fwrite_nid_postfix("abcd", 1, 4, stream) == 0; },
                [&] { return fwrite_nid_postfix("abcd", 2, 2, stream) == 0; },
                [&] { return fputs_nid_postfix("ab", stream) == -1; },
                [&] { return fprintf_nid_postfix(stream, "%d", 7) == -1; },
            };
            for (const auto& write : writes) {
                *__error_nid_postfix() = 1234;
                Require(write());
                Require(*__error_nid_postfix() == 1234);
                Require(ferror_nid_postfix(stream) != 0 && feof_nid_postfix(stream) == 0);
                clearerr_nid_postfix(stream);
                Require(ferror_nid_postfix(stream) == 0);
            }
            Require(fread_nid_postfix(first, 1, 4, stream) == 4);
            Require(ferror_nid_postfix(stream) == 0);
            const int character = fgetc_nid_postfix(stream);
            Require(character >= 0 && character <= 255);
        }
        Require(fclose_nid_postfix(stream) == 0);
        {
            auto* wide = fopen_nid_postfix(device, "r");
            Require(wide != nullptr);
            *__error_nid_postfix() = 1234;
            Require(fputwc_nid_postfix(u'x', wide) == -1);
            Require(*__error_nid_postfix() == 1234 && ferror_nid_postfix(wide) != 0);
            clearerr_nid_postfix(wide);
            Require(fputws_nid_postfix(u"xy", wide) == -1);
            Require(*__error_nid_postfix() == 1234 && ferror_nid_postfix(wide) != 0);
            Require(fclose_nid_postfix(wide) == 0);
        }
        for (const char* mode : {"wb", "ab", "r+b"}) {
            bool rejected = false;
            try {
                fopen_nid_postfix(device, mode);

            } catch (const std::runtime_error&) {
                rejected = true;
            }
            Require(rejected);
        }
        auto* reopened = fopen_nid_postfix(presentName.c_str(), "rb");
        Require(reopened != nullptr && freopen_nid_postfix(device, "r", reopened) == reopened);
        std::memset(first, 0, sizeof(first));
        std::memset(second, 0, sizeof(second));
        Require(fread_nid_postfix(first, 1, sizeof(first), reopened) == sizeof(first));
        Require(fread_nid_postfix(second, 1, sizeof(second), reopened) == sizeof(second));
        Require(std::memcmp(first, second, sizeof(first)) != 0);
        {
            const int character = fgetc_nid_postfix(reopened);
            Require(character >= 0 && character <= 255);
        }
        Require(feof_nid_postfix(reopened) == 0 && ferror_nid_postfix(reopened) == 0);
        Require(freopen_nid_postfix(presentName.c_str(), "rb", reopened) == reopened);
        Require(fread_nid_postfix(first, 1, sizeof(first), reopened) == std::filesystem::file_size(present) && fgetc_nid_postfix(reopened) == -1);
        Require(freopen_nid_postfix(device, "rb", reopened) == reopened && fclose_nid_postfix(reopened) == 0);
    }
    Require(unlink_nid_postfix(presentName.c_str()) == 0 && !std::filesystem::exists(present));
    const auto empty = root / "empty";
    Require(std::filesystem::create_directory(empty));
    Require(rmdir_nid_postfix(empty.string().c_str()) == 0 && !std::filesystem::exists(empty));
    Require(rmdir_nid_postfix(dotDirectory.string().c_str()) == 0 && !std::filesystem::exists(dotDirectory));
    Require(remove_nid_postfix(root.string().c_str()) == 0);
    Require(!std::filesystem::exists(root));
}
