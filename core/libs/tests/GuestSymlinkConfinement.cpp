#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel_sys/libkernel_sys.hpp"
#include "SceTypes.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#include <iterator>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static int Error() {
    return *__error_nid_postfix();
}

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Symlink confinement check failed at line %d (guest errno %d)\n", line, Error());
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

static void RemoveSymlink(const std::filesystem::path& path) {
    std::error_code error;
#ifdef _WIN32
    if (!DeleteFileW(path.c_str())) RemoveDirectoryW(path.c_str());
#else
    std::filesystem::remove(path, error);
#endif
}

static bool IsHostSymlink(const std::filesystem::path& path) {
#ifdef _WIN32
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileW(path.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return false;
    FindClose(find);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && data.dwReserved0 == IO_REPARSE_TAG_SYMLINK;
#else
    std::error_code error;
    return std::filesystem::is_symlink(path, error);
#endif
}

static bool HostEntryExists(const std::filesystem::path& path) {
#ifdef _WIN32
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    std::error_code error;
    return std::filesystem::exists(std::filesystem::symlink_status(path, error));
#endif
}

static bool CreateHostFileSymlink(const std::filesystem::path& target, const std::filesystem::path& link) {
#ifdef _WIN32
    const DWORD flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    auto nativeTarget = target;
    nativeTarget.make_preferred();
    auto nativeLink = link;
    nativeLink.make_preferred();
    return CreateSymbolicLinkW(nativeLink.c_str(), nativeTarget.c_str(), flags) != FALSE;
#else
    std::error_code error;
    std::filesystem::create_symlink(target, link, error);
    return !error;
#endif
}

static bool CreateHostDirectorySymlink(const std::filesystem::path& target, const std::filesystem::path& link) {
#ifdef _WIN32
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    auto nativeTarget = target;
    nativeTarget.make_preferred();
    auto nativeLink = link;
    nativeLink.make_preferred();
    return CreateSymbolicLinkW(nativeLink.c_str(), nativeTarget.c_str(), flags) != FALSE;
#else
    std::error_code error;
    std::filesystem::create_directory_symlink(target, link, error);
    return !error;
#endif
}

#ifdef _WIN32
static bool CreateHostJunction(const std::filesystem::path& target, const std::filesystem::path& link) {
    struct {
        ULONG tag;
        USHORT dataLength;
        USHORT reserved;
        USHORT substituteOffset;
        USHORT substituteLength;
        USHORT printOffset;
        USHORT printLength;
        WCHAR names[1024];
    } data{};
    const auto printName = std::filesystem::path(target).make_preferred().wstring();
    const auto substituteName = LR"(\??\)" + printName;
    if (substituteName.size() + printName.size() + 2 > std::size(data.names) || !CreateDirectoryW(link.c_str(), nullptr)) return false;
    data.tag = IO_REPARSE_TAG_MOUNT_POINT;
    data.substituteLength = static_cast<USHORT>(substituteName.size() * sizeof(wchar_t));
    data.printOffset = static_cast<USHORT>(data.substituteLength + sizeof(wchar_t));
    data.printLength = static_cast<USHORT>(printName.size() * sizeof(wchar_t));
    data.dataLength = static_cast<USHORT>(8 + data.printOffset + data.printLength + sizeof(wchar_t));
    std::memcpy(data.names, substituteName.c_str(), data.substituteLength + sizeof(wchar_t));
    std::memcpy(reinterpret_cast<char*>(data.names) + data.printOffset, printName.c_str(), data.printLength + sizeof(wchar_t));
    const HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD returned = 0;
    const BOOL set = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data, 8 + data.dataLength, nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    return set != FALSE;
}

static void CheckJunctions(const std::filesystem::path& work, const std::filesystem::path& sandbox) {
    const auto outside = work / "junction_outside";
    std::filesystem::create_directories(outside);
    {
        std::ofstream file(outside / "secret.txt");
        file << "secret";
    }
    Require(CreateHostJunction(outside, sandbox / "junction"));
    Require(CreateHostJunction(sandbox / "ok", sandbox / "junction_inside"));
    Require(open_nid_postfix("/junction/secret.txt", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(open_nid_postfix("/junction/created.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(outside / "created.txt"));
    const int inside = open_nid_postfix("/junction_inside/dir/file.txt", SCE_KERNEL_O_RDONLY, 0);
    Require(inside >= 0 && sceKernelClose(inside) == 0);
    for (const auto& path : {outside / "secret.txt", sandbox / "junction" / "secret.txt"}) {
        const int drive = open_nid_postfix(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
        Require(drive >= 0 && sceKernelClose(drive) == 0);
    }
    FileStat status{};
    Require(lstat_nid_postfix("/junction", &status) == 0);
    Require(open_nid_postfix("/junction", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW, 0) == -1 && Error() == 31);
    Require(unlink_nid_postfix("/junction") == 0);
    Require(!HostEntryExists(sandbox / "junction") && std::filesystem::exists(outside / "secret.txt"));
    Require(RemoveDirectoryW((sandbox / "junction_inside").c_str()));

    const auto outsideApp0 = work / "junction_app0_outside";
    std::filesystem::create_directories(outsideApp0 / "sce_sys");
    {
        std::ofstream file(outsideApp0 / "sce_sys" / "param.json");
        file << "{}";
    }
    Require(CreateHostJunction(outsideApp0, sandbox / "app0"));
    const int app0JunctionFd = open_nid_postfix("/app0/sce_sys/param.json", SCE_KERNEL_O_RDONLY, 0);
    Require(app0JunctionFd >= 0 && sceKernelClose(app0JunctionFd) == 0);
    Require(RemoveDirectoryW((sandbox / "app0").c_str()));

    std::filesystem::create_directories(sandbox / "app0");
    Require(CreateHostJunction(outsideApp0 / "sce_sys", sandbox / "app0" / "sce_sys"));
    const int app0SubJunctionFd = open_nid_postfix("/app0/sce_sys/param.json", SCE_KERNEL_O_RDONLY, 0);
    Require(app0SubJunctionFd >= 0 && sceKernelClose(app0SubJunctionFd) == 0);
    Require(RemoveDirectoryW((sandbox / "app0" / "sce_sys").c_str()));
    std::filesystem::remove(sandbox / "app0");
}
#endif

int main() {
    const auto originalCwd = std::filesystem::current_path();
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto work = std::filesystem::temp_directory_path() / ("anyps5-symlink-confinement-" + stamp);
    const auto sandbox = work / "level1" / "sandbox";
    const auto aliasRoot = work / "alias_root";
    std::filesystem::create_directories(sandbox / "a" / "b");
    std::filesystem::create_directories(sandbox / "d" / "e" / "sub");
    std::filesystem::create_directories(sandbox / "ok" / "dir" / "sub");
    std::filesystem::create_directories(aliasRoot / "sub");
    {
        std::ofstream file(sandbox / "ok" / "dir" / "file.txt");
        file << "ok";
    }
    {
        std::ofstream file(aliasRoot / "inside.txt");
        file << "alias";
    }

    std::filesystem::current_path(sandbox);
#ifdef _WIN32
    CheckJunctions(std::filesystem::canonical(work), std::filesystem::canonical(sandbox));
#endif

    const int created = symlink_nid_postfix("../..", "/a/b/escape");
    if (created == -1 && Error() == 1) {
        std::filesystem::current_path(originalCwd);
        std::filesystem::remove_all(work);
        std::fputs("SKIP: Windows symbolic-link privileges unavailable\n", stderr);
        return 77;
    }
    Require(created == 0);

    Require(rename_nid_postfix("/a/b/escape", "/escape") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "a" / "b" / "escape"));
    Require(!HostEntryExists(sandbox / "escape"));

    std::filesystem::path resolved;
    Require(sceKernelOpen("/escape/canary_symlink_rename.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) < 0);
    Require(!std::filesystem::exists(work / "canary_symlink_rename.txt"));

    Require(symlink_nid_postfix("../../..", "/d/e/sub/dir_escape") == 0);
    Require(rename_nid_postfix("/d/e/sub", "/sub") == -1 && Error() == 13);
    Require(std::filesystem::is_directory(sandbox / "d" / "e" / "sub"));
    Require(!std::filesystem::exists(sandbox / "sub"));
    Require(sceKernelOpen("/sub/dir_escape/canary_dir_rename.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) < 0);
    Require(!std::filesystem::exists(work / "canary_dir_rename.txt"));

    const int rootFd = sceKernelOpen("/", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    const int dirAFd = sceKernelOpen("/a", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    const int dirDFd = sceKernelOpen("/d", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(rootFd >= 0 && dirAFd >= 0 && dirDFd >= 0);

    Require(renameat_nid_postfix(dirAFd, "b/escape", rootFd, "escape") == -1 && Error() == 13);
    Require(renameat_nid_postfix(dirDFd, "e/sub", rootFd, "sub") == -1 && Error() == 13);
    Require(CreateHostDirectorySymlink("../..", sandbox / "host_escape"));
    Require(symlink_nid_postfix("host_escape/x", "/through_escape") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "through_escape"));
    Require(ResolvePathError_nid_no_patch("/host_escape/canary_resolve.txt", resolved, false, true) == 13);
    Require(ResolvePathError_nid_no_patch("/host_escape", resolved, false, true) == 13);
    Require(sceKernelOpen("/host_escape/canary_open.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == static_cast<int>(0x8002000du));
    Require(openat_nid_postfix(rootFd, "host_escape/canary_openat.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(work / "canary_open.txt"));
    Require(!std::filesystem::exists(work / "canary_openat.txt"));
    constexpr int GuestAtSymlinkNofollow = 0x0200;
    FileStat linkStat{};
    Require(fstatat_nid_postfix(rootFd, "host_escape", &linkStat, GuestAtSymlinkNofollow) == 0);
    Require((linkStat.st_mode & 0170000) == 0120000);
    Require(lstat_nid_postfix("/host_escape", &linkStat) == 0);
    Require((linkStat.st_mode & 0170000) == 0120000);
    char escapeLinkBuf[64];
    std::memset(escapeLinkBuf, '#', sizeof(escapeLinkBuf));
    Require(readlink_nid_postfix("/host_escape", escapeLinkBuf, sizeof(escapeLinkBuf)) == -1 && Error() == 13);
    Require(escapeLinkBuf[0] == '#');
    Require(readlinkat_nid_postfix(rootFd, "host_escape", escapeLinkBuf, sizeof(escapeLinkBuf)) == -1 && Error() == 13);
    Require(escapeLinkBuf[0] == '#');
    Require(fstatat_nid_postfix(rootFd, "host_escape", &linkStat, 0) == -1 && Error() == 13);
    Require(fstatat_nid_postfix(rootFd, "host_escape/child", &linkStat, GuestAtSymlinkNofollow) == -1 && Error() == 13);
    Require(openat_nid_postfix(rootFd, "host_escape", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW) == -1 && Error() == 31);
    Require(openat_nid_postfix(rootFd, "host_escape", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW | SCE_KERNEL_O_DIRECTORY) == -1 && (Error() == 31 || Error() == 20));
    const auto outsideFile = work / "outside_file.txt";
    {
        std::ofstream file(outsideFile);
        file << "outside";
    }
    const auto outsideTime = std::filesystem::last_write_time(outsideFile);
    Require(CreateHostFileSymlink(std::filesystem::canonical(outsideFile), sandbox / "host_file_escape"));
    const KernelTimeval linkTimes[2]{{1000000000, 0}, {1000000001, 0}};
    Require(utimes_nid_postfix("/host_file_escape", linkTimes) == -1 && Error() == 13);
    Require(chmod_nid_postfix("/host_file_escape", 0600) == -1 && Error() == 13);
    Require(lutimes_nid_postfix("/host_file_escape", linkTimes) == 0);
    Require(std::filesystem::last_write_time(outsideFile) == outsideTime);
    Require(unlink_nid_postfix("/host_file_escape") == 0);
    Require(!HostEntryExists(sandbox / "host_file_escape") && std::filesystem::exists(outsideFile));
    Require(CreateHostFileSymlink(std::filesystem::canonical(outsideFile), sandbox / "host_file_escape"));
    Require(unlinkat_nid_postfix(rootFd, "host_file_escape", 0) == 0);
    Require(!HostEntryExists(sandbox / "host_file_escape") && std::filesystem::exists(outsideFile));
    Require(CreateHostFileSymlink(std::filesystem::canonical(outsideFile), sandbox / "host_file_escape"));
    {
        std::ofstream file(sandbox / "replacement.txt");
        file << "replacement";
    }
    Require(rename_nid_postfix("/replacement.txt", "/host_file_escape") == 0);
    Require(!IsHostSymlink(sandbox / "host_file_escape") && std::filesystem::file_size(sandbox / "host_file_escape") == 11);
    Require(std::filesystem::file_size(outsideFile) == 7);
    std::filesystem::remove(sandbox / "host_file_escape");
    std::filesystem::remove(outsideFile);
    Require(unlink_nid_postfix("/host_escape/anything") == -1 && Error() == 13);
    RemoveSymlink(sandbox / "host_escape");

    std::filesystem::create_directories(work / "runtime");
    std::filesystem::create_directories(sandbox / "libs");
    {
        std::ofstream file(work / "runtime" / "library.prx");
        file << "library";
    }
    Require(CreateHostFileSymlink(std::filesystem::canonical(work / "runtime" / "library.prx"), sandbox / "libs" / "library.prx"));
    Require(ResolveModuleSourcePath_nid_no_patch("libs/library.prx") == std::filesystem::current_path() / "libs" / "library.prx");
    Require(open_nid_postfix("/libs/library.prx", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    RemoveSymlink(sandbox / "libs" / "library.prx");

    const auto outsideSecret = work / "outside_secret.txt";
    {
        std::ofstream file(outsideSecret);
        file << "secret";
    }
    Require(CreateHostFileSymlink(std::filesystem::canonical(outsideSecret), sandbox / "host_abs_escape"));
    char absEscapeBuf[256];
    std::memset(absEscapeBuf, '#', sizeof(absEscapeBuf));
    Require(readlink_nid_postfix("/host_abs_escape", absEscapeBuf, sizeof(absEscapeBuf)) == -1 && Error() == 13);
    Require(absEscapeBuf[0] == '#');
    Require(readlinkat_nid_postfix(rootFd, "host_abs_escape", absEscapeBuf, sizeof(absEscapeBuf)) == -1 && Error() == 13);
    Require(absEscapeBuf[0] == '#');
    RemoveSymlink(sandbox / "host_abs_escape");
    std::filesystem::remove(outsideSecret);

    std::filesystem::create_directories(sandbox / "eq" / "sub");
    {
        std::ofstream file(sandbox / "eq" / "target.txt");
        file << "eq";
    }
    Require(symlink_nid_postfix("../../eq/target.txt", "/eq/sub/src_link") == 0);
    Require(symlink_nid_postfix("eq/target.txt", "/dst_link") == 0);
    Require(std::filesystem::equivalent(sandbox / "eq" / "sub" / "src_link", sandbox / "dst_link"));
    Require(rename_nid_postfix("/eq/sub/src_link", "/dst_link") == -1 && Error() == 13);
    Require(renameat_nid_postfix(rootFd, "eq/sub/src_link", rootFd, "dst_link") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "eq" / "sub" / "src_link"));
    RemoveSymlink(sandbox / "eq" / "sub" / "src_link");
    RemoveSymlink(sandbox / "dst_link");

#ifndef _WIN32
    if (::geteuid() != 0) {
        std::filesystem::create_directories(sandbox / "locked" / "deep" / "hidden");
        Require(symlink_nid_postfix("../../..", "/locked/deep/hidden/esc") == 0);
        Require(::chmod((sandbox / "locked" / "deep" / "hidden").c_str(), 0) == 0);
        Require(rename_nid_postfix("/locked/deep", "/deep_moved") == -1 && Error() == 13);
        Require(renameat_nid_postfix(rootFd, "locked/deep", rootFd, "deep_moved") == -1 && Error() == 13);
        Require(!std::filesystem::exists(sandbox / "deep_moved"));
        Require(::chmod((sandbox / "locked" / "deep" / "hidden").c_str(), 0700) == 0);
        RemoveSymlink(sandbox / "locked" / "deep" / "hidden" / "esc");
    }
#endif

    AddPathAlias_nid_no_patch("/savedata0", aliasRoot.string().c_str());
    Require(symlink_nid_postfix("../inside.txt", "/savedata0/sub/ok") == 0);
    Require(ResolvePathError_nid_no_patch("/savedata0/sub/ok", resolved, false, true) == 0);
    const int aliasFd = sceKernelOpen("/savedata0/sub/ok", SCE_KERNEL_O_RDONLY, 0);
    Require(aliasFd >= 0);
    char aliasByte = 0;
    Require(sceKernelRead(aliasFd, &aliasByte, 1) == 1 && aliasByte == 'a');
    Require(sceKernelClose(aliasFd) == 0);
    Require(rename_nid_postfix("/savedata0/sub/ok", "/savedata0/ok") == -1 && Error() == 13);
    Require(CreateHostDirectorySymlink("../..", aliasRoot / "sub" / "bad"));
    Require(ResolvePathError_nid_no_patch("/savedata0/sub/bad/canary_alias.txt", resolved, false, true) == 13);
    Require(sceKernelOpen("/savedata0/sub/bad/canary_alias.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == static_cast<int>(0x8002000du));
    Require(!std::filesystem::exists(work / "canary_alias.txt"));
    const auto aliasRoot2 = work / "alias_root2";
    std::filesystem::create_directories(aliasRoot2);
    AddPathAlias_nid_no_patch("/savedata1", aliasRoot2.string().c_str());
    const auto canonicalAliasRoot = std::filesystem::canonical(aliasRoot);
    Require(CreateHostDirectorySymlink(canonicalAliasRoot, aliasRoot2 / "to_savedata0"));
    Require(ResolvePathError_nid_no_patch("/savedata1/to_savedata0/inside.txt", resolved, false, true) == 13);

    const int alias2Fd = sceKernelOpen("/savedata1", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(alias2Fd >= 0);
    const auto canonicalSandbox = std::filesystem::canonical(sandbox);
    Require(CreateHostFileSymlink(canonicalSandbox / "ok" / "dir" / "file.txt", aliasRoot2 / "to_sandbox_file"));
    Require(CreateHostDirectorySymlink(canonicalSandbox / "ok" / "dir", aliasRoot2 / "to_sandbox_dir"));
    Require(ResolvePathError_nid_no_patch("/savedata1/to_sandbox_file", resolved, false, true) == 0);
    Require(ResolvePathInDirectory_nid_no_patch(std::filesystem::canonical(aliasRoot2), "to_sandbox_file", resolved) == 0);
    const int sandboxFromAliasFd = openat_nid_postfix(alias2Fd, "to_sandbox_file", SCE_KERNEL_O_RDONLY);
    Require(sandboxFromAliasFd >= 0);
    char sandboxFromAliasByte = 0;
    Require(sceKernelRead(sandboxFromAliasFd, &sandboxFromAliasByte, 1) == 1 && sandboxFromAliasByte == 'o');
    Require(sceKernelClose(sandboxFromAliasFd) == 0);
    const int sandboxDirFromAliasFd = openat_nid_postfix(alias2Fd, "to_sandbox_dir/file.txt", SCE_KERNEL_O_RDONLY);
    Require(sandboxDirFromAliasFd >= 0);
    char sandboxDirFromAliasByte = 0;
    Require(sceKernelRead(sandboxDirFromAliasFd, &sandboxDirFromAliasByte, 1) == 1 && sandboxDirFromAliasByte == 'o');
    Require(sceKernelClose(sandboxDirFromAliasFd) == 0);
    Require(openat_nid_postfix(alias2Fd, "to_sandbox_file", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW) == -1 && Error() == 31);
    Require(openat_nid_postfix(alias2Fd, "../level1/sandbox/ok/dir/file.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 2);
    RemoveSymlink(aliasRoot2 / "to_sandbox_dir");
    RemoveSymlink(aliasRoot2 / "to_sandbox_file");

    const int alias0Fd = sceKernelOpen("/savedata0", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(alias0Fd >= 0);
    const auto linkBackTarget = (canonicalAliasRoot / "inside.txt").generic_string();
    Require(CreateHostDirectorySymlink(canonicalSandbox / "ok", aliasRoot / "to_sandbox_ok"));
    Require(CreateHostDirectorySymlink(canonicalSandbox / "ok", aliasRoot2 / "to_sandbox_ok"));
    Require(CreateHostFileSymlink(canonicalAliasRoot / "inside.txt", sandbox / "ok" / "link_back"));
    Require(ResolvePathError_nid_no_patch("/savedata0/to_sandbox_ok/link_back", resolved, false, true) == 0);
    char linkBackBuf[512]{};
    const auto linkBackLen = readlink_nid_postfix("/savedata0/to_sandbox_ok/link_back", linkBackBuf, sizeof(linkBackBuf));
    Require(linkBackLen == static_cast<std::int64_t>(linkBackTarget.size()));
    Require(std::string_view(linkBackBuf, static_cast<std::size_t>(linkBackLen)) == linkBackTarget);
    std::memset(linkBackBuf, 0, sizeof(linkBackBuf));
    const auto linkBackAtLen = readlinkat_nid_postfix(alias0Fd, "to_sandbox_ok/link_back", linkBackBuf, sizeof(linkBackBuf));
    Require(linkBackAtLen == static_cast<std::int64_t>(linkBackTarget.size()));
    Require(std::string_view(linkBackBuf, static_cast<std::size_t>(linkBackAtLen)) == linkBackTarget);
    std::memset(linkBackBuf, '#', sizeof(linkBackBuf));
    Require(readlink_nid_postfix("/ok/link_back", linkBackBuf, sizeof(linkBackBuf)) == -1 && Error() == 13);
    Require(linkBackBuf[0] == '#');
    Require(readlinkat_nid_postfix(rootFd, "ok/link_back", linkBackBuf, sizeof(linkBackBuf)) == -1 && Error() == 13);
    Require(linkBackBuf[0] == '#');
    Require(readlink_nid_postfix("/savedata1/to_sandbox_ok/link_back", linkBackBuf, sizeof(linkBackBuf)) == -1 && Error() == 13);
    Require(linkBackBuf[0] == '#');
    Require(readlinkat_nid_postfix(alias2Fd, "to_sandbox_ok/link_back", linkBackBuf, sizeof(linkBackBuf)) == -1 && Error() == 13);
    Require(linkBackBuf[0] == '#');
    Require(symlink_nid_postfix("link_back", "/savedata0/to_sandbox_ok/created_via_alias") == 0);
    Require(ResolvePathError_nid_no_patch("/savedata0/to_sandbox_ok/created_via_alias", resolved, false, true) == 0);
    Require(rename_nid_postfix("/savedata0/to_sandbox_ok/created_via_alias", "/savedata0/to_sandbox_ok/moved_via_alias") == 0);
    Require(ResolvePathError_nid_no_patch("/savedata0/to_sandbox_ok/moved_via_alias", resolved, false, true) == 0);
    RemoveSymlink(sandbox / "ok" / "moved_via_alias");
    Require(symlink_nid_postfix("link_back", "/savedata1/to_sandbox_ok/bad_via_other_alias") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "ok" / "bad_via_other_alias"));
    Require(symlink_nid_postfix("link_back", "/ok/bad_via_sandbox") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "ok" / "bad_via_sandbox"));
    RemoveSymlink(sandbox / "ok" / "link_back");
    RemoveSymlink(aliasRoot2 / "to_sandbox_ok");
    RemoveSymlink(aliasRoot / "to_sandbox_ok");
    Require(sceKernelClose(alias0Fd) == 0);

    Require(CreateHostFileSymlink("../level1/sandbox/ok/dir/file.txt", aliasRoot / "rel_to_sandbox"));
    Require(ResolvePathError_nid_no_patch("/savedata0/rel_to_sandbox", resolved, false, true) == 0);
    const int relSandboxFd = open_nid_postfix("/savedata0/rel_to_sandbox", SCE_KERNEL_O_RDONLY, 0);
    Require(relSandboxFd >= 0);
    char relSandboxByte = 0;
    Require(sceKernelRead(relSandboxFd, &relSandboxByte, 1) == 1 && relSandboxByte == 'o');
    Require(sceKernelClose(relSandboxFd) == 0);
    Require(rename_nid_postfix("/savedata0/rel_to_sandbox", "/savedata0/rel_to_sandbox_moved") == 0);
    RemoveSymlink(aliasRoot / "rel_to_sandbox_moved");

    Require(CreateHostFileSymlink("../alias_root/inside.txt", aliasRoot2 / "rel_to_savedata0"));
    Require(ResolvePathError_nid_no_patch("/savedata1/rel_to_savedata0", resolved, false, true) == 13);
    const bool previousWalk = SetTreeWalk_nid_no_patch(true);
    Require(ResolvePathError_nid_no_patch("/savedata1/rel_to_savedata0", resolved, false, true) == 0);
    SetTreeWalk_nid_no_patch(previousWalk);
    RemoveSymlink(aliasRoot2 / "rel_to_savedata0");

    Require(open_nid_postfix("/savedata1/to_savedata0/inside.txt", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(open_nid_postfix("/savedata1/to_savedata0/canary_ordinary_cross_alias.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(aliasRoot / "canary_ordinary_cross_alias.txt"));
    Require(openat_nid_postfix(alias2Fd, "to_savedata0/inside.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 13);
    Require(openat_nid_postfix(alias2Fd, "to_savedata0/canary_cross_alias.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(aliasRoot / "canary_cross_alias.txt"));
    Require(ResolvePathInDirectory_nid_no_patch(std::filesystem::canonical(aliasRoot2), "to_savedata0/inside.txt", resolved) == 13);

    Require(rename_nid_postfix("/savedata1/to_savedata0", "/savedata1/to_savedata0_moved") == -1 && Error() == 13);
    Require(renameat_nid_postfix(alias2Fd, "to_savedata0", alias2Fd, "to_savedata0_moved") == -1 && Error() == 13);
    Require(IsHostSymlink(aliasRoot2 / "to_savedata0"));
    Require(!HostEntryExists(aliasRoot2 / "to_savedata0_moved"));

    std::filesystem::create_directories(aliasRoot2 / "tree");
    Require(CreateHostDirectorySymlink(canonicalAliasRoot, aliasRoot2 / "tree" / "to_savedata0"));
    Require(rename_nid_postfix("/savedata1/tree", "/savedata1/tree_moved") == -1 && Error() == 13);
    Require(renameat_nid_postfix(alias2Fd, "tree", alias2Fd, "tree_moved") == -1 && Error() == 13);
    Require(std::filesystem::is_directory(aliasRoot2 / "tree"));
    Require(!std::filesystem::exists(aliasRoot2 / "tree_moved"));
    RemoveSymlink(aliasRoot2 / "tree" / "to_savedata0");
    std::filesystem::remove(aliasRoot2 / "tree");
    Require(sceKernelClose(alias2Fd) == 0);

    Require(CreateHostDirectorySymlink(canonicalAliasRoot, sandbox / "to_savedata0"));
    Require(openat_nid_postfix(rootFd, "to_savedata0/canary_sandbox_to_alias.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(aliasRoot / "canary_sandbox_to_alias.txt"));
    Require(ResolvePathInDirectory_nid_no_patch(std::filesystem::canonical(sandbox), "to_savedata0/inside.txt", resolved) == 13);
    Require(rename_nid_postfix("/to_savedata0", "/to_savedata0_moved") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "to_savedata0_moved"));
    RemoveSymlink(sandbox / "to_savedata0");

    Require(CreateHostDirectorySymlink(work, aliasRoot2 / "to_outside"));
    Require(ResolvePathError_nid_no_patch("/savedata1/to_outside", resolved, false, true) == 13);
    RemoveSymlink(aliasRoot2 / "to_outside");
    RemoveSymlink(aliasRoot2 / "to_savedata0");
    RemovePathAlias_nid_no_patch("/savedata1");
    RemoveSymlink(aliasRoot / "sub" / "bad");
    RemoveSymlink(aliasRoot / "sub" / "ok");
    RemovePathAlias_nid_no_patch("/savedata0");

    Require(symlink_nid_postfix("../file.txt", "/ok/dir/sub/link") == 0);
    Require(rename_nid_postfix("/ok/dir/sub/link", "/ok/dir/sub/link_moved") == 0);
    Require(rename_nid_postfix("/ok/dir/sub", "/ok/dir/sub_moved") == 0);
    const int okFd = sceKernelOpen("/ok/dir/sub_moved/link_moved", SCE_KERNEL_O_RDONLY, 0);
    Require(okFd >= 0);
    char okByte = 0;
    Require(sceKernelRead(okFd, &okByte, 1) == 1 && okByte == 'o');
    Require(sceKernelClose(okFd) == 0);
    Require(openat_nid_postfix(rootFd, "ok/dir/sub_moved/link_moved", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW) == -1 && Error() == 31);

    Require(symlink_nid_postfix("../missing.txt", "/ok/dir/dangling") == 0);
    Require(ResolvePathError_nid_no_patch("/ok/dir/dangling", resolved, false, true) == 0);

    std::filesystem::create_directories(sandbox / "provided");
    AddPathProvider_nid_no_patch("/provided/entry.txt", [](const std::filesystem::path& root) {
        return root / "ok" / "dir" / "file.txt";
    });
    Require(ResolvePathError_nid_no_patch("/provided/entry.txt", resolved, false, true) == 0);
    Require(resolved == (std::filesystem::canonical(sandbox) / "ok" / "dir" / "file.txt").make_preferred());
    Require(ResolvePathError_nid_no_patch("/provided/entry.txt", resolved, false, true, false) == 0);
    Require(resolved == (std::filesystem::canonical(sandbox) / "ok" / "dir" / "file.txt").make_preferred());

    Require(CreateHostFileSymlink("missing.txt", sandbox / "provided" / "entry.txt"));
    Require(ResolvePathError_nid_no_patch("/provided/entry.txt", resolved, false, true, false) == 0);
    Require(resolved == (std::filesystem::canonical(sandbox) / "provided" / "entry.txt").make_preferred());
    FileStat providedStat{};
    Require(lstat_nid_postfix("/provided/entry.txt", &providedStat) == 0);
    Require((providedStat.st_mode & 0170000) == 0120000);
    char providedTarget[64]{};
    const auto providedLength = readlink_nid_postfix("/provided/entry.txt", providedTarget, sizeof(providedTarget));
    Require(providedLength == 11 && std::string_view(providedTarget, static_cast<std::size_t>(providedLength)) == "missing.txt");
    RemoveSymlink(sandbox / "provided" / "entry.txt");

    Require(CreateHostDirectorySymlink("../../..", sandbox / "provided" / "entry.txt"));
    Require(ResolvePathError_nid_no_patch("/provided/entry.txt", resolved, false, true) == 13);
    Require(ResolvePathError_nid_no_patch("/provided/entry.txt", resolved, false, true, false) == 0);
    Require(resolved == (std::filesystem::canonical(sandbox) / "provided" / "entry.txt").make_preferred());
    providedStat = {};
    Require(lstat_nid_postfix("/provided/entry.txt", &providedStat) == 0);
    Require((providedStat.st_mode & 0170000) == 0120000);
    char providedEscapeTarget[64];
    std::memset(providedEscapeTarget, '#', sizeof(providedEscapeTarget));
    Require(readlink_nid_postfix("/provided/entry.txt", providedEscapeTarget, sizeof(providedEscapeTarget)) == -1 && Error() == 13);
    Require(providedEscapeTarget[0] == '#');
    RemoveSymlink(sandbox / "provided" / "entry.txt");

    std::filesystem::create_directories(sandbox / "chain");
    constexpr int ChainLinks = 70;
    for (int index = 0; index < ChainLinks; ++index) {
        const auto next = index + 1 == ChainLinks ? std::filesystem::path("../ok/dir") : std::filesystem::path("link" + std::to_string(index + 1));
        Require(CreateHostDirectorySymlink(next, sandbox / "chain" / ("link" + std::to_string(index))));
    }
    Require(ResolvePathError_nid_no_patch("/chain/link0/file.txt", resolved, false, true) == 62);
    for (int index = 0; index < ChainLinks; ++index) RemoveSymlink(sandbox / "chain" / ("link" + std::to_string(index)));

    const auto outsideApp0Dir = work / "outside_app0";
    std::filesystem::create_directories(outsideApp0Dir / "sce_sys");
    {
        std::ofstream file(outsideApp0Dir / "eboot.bin");
        file << "elf";
    }
    {
        std::ofstream file(outsideApp0Dir / "sce_sys" / "param.json");
        file << "{}";
    }
    Require(CreateHostDirectorySymlink(std::filesystem::canonical(outsideApp0Dir), sandbox / "app0"));
    Require(ResolvePathError_nid_no_patch("/app0/eboot.bin", resolved, false, true) == 0);
    Require(ResolveDiskPath_nid_no_patch("/app0") == (std::filesystem::canonical(sandbox) / "app0").make_preferred());
    const int linkedApp0Fd = sceKernelOpen("/app0/eboot.bin", SCE_KERNEL_O_RDONLY, 0);
    Require(linkedApp0Fd >= 0);
    char app0Byte = 0;
    Require(sceKernelRead(linkedApp0Fd, &app0Byte, 1) == 1 && app0Byte == 'e');
    Require(sceKernelClose(linkedApp0Fd) == 0);
    FileStat app0Stat{};
    Require(stat_nid_postfix("/app0/sce_sys/param.json", &app0Stat) == 0);
    AddPathAlias_nid_no_patch("/mnt/sandbox/PPSA00001_000/app0", (sandbox / "app0").string().c_str());
    const int linkedApp0AliasFd = sceKernelOpen("/mnt/sandbox/PPSA00001_000/app0/eboot.bin", SCE_KERNEL_O_RDONLY, 0);
    Require(linkedApp0AliasFd >= 0);
    char app0AliasByte = 0;
    Require(sceKernelRead(linkedApp0AliasFd, &app0AliasByte, 1) == 1 && app0AliasByte == 'e');
    Require(sceKernelClose(linkedApp0AliasFd) == 0);
    RemovePathAlias_nid_no_patch("/mnt/sandbox/PPSA00001_000/app0");
    AddPathAlias_nid_no_patch("/savedata0", aliasRoot.string().c_str());
    const int savedataWithLinkedApp0 = sceKernelOpen("/savedata0/inside.txt", SCE_KERNEL_O_RDONLY, 0);
    Require(savedataWithLinkedApp0 >= 0 && sceKernelClose(savedataWithLinkedApp0) == 0);
    RemovePathAlias_nid_no_patch("/savedata0");
    Require(symlink_nid_postfix("eboot.bin", "/app0/guest_escape") == -1 && Error() == 13);
    Require(!HostEntryExists(outsideApp0Dir / "guest_escape"));
    Require(rename_nid_postfix("/a/b/escape", "/app0/escape") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "a" / "b" / "escape") && !HostEntryExists(outsideApp0Dir / "escape"));
    RemoveSymlink(sandbox / "app0");

    std::filesystem::create_directories(sandbox / "app0");
    Require(CreateHostDirectorySymlink(std::filesystem::canonical(outsideApp0Dir / "sce_sys"), sandbox / "app0" / "sce_sys"));
    Require(ResolvePathError_nid_no_patch("/app0/sce_sys/param.json", resolved, false, true) == 0);
    const int linkedApp0SubFd = sceKernelOpen("/app0/sce_sys/param.json", SCE_KERNEL_O_RDONLY, 0);
    Require(linkedApp0SubFd >= 0);
    char paramByte = 0;
    Require(sceKernelRead(linkedApp0SubFd, &paramByte, 1) == 1 && paramByte == '{');
    Require(sceKernelClose(linkedApp0SubFd) == 0);
    AddPathAlias_nid_no_patch("/mnt/sandbox/PPSA00001_000/app0", (sandbox / "app0").string().c_str());
    const int linkedApp0SubAliasFd = sceKernelOpen("/mnt/sandbox/PPSA00001_000/app0/sce_sys/param.json", SCE_KERNEL_O_RDONLY, 0);
    Require(linkedApp0SubAliasFd >= 0);
    char paramAliasByte = 0;
    Require(sceKernelRead(linkedApp0SubAliasFd, &paramAliasByte, 1) == 1 && paramAliasByte == '{');
    Require(sceKernelClose(linkedApp0SubAliasFd) == 0);
    Require(stat_nid_postfix("/app0/sce_sys/param.json", &app0Stat) == 0);
    char app0SubLinkBuf[512]{};
    Require(readlink_nid_postfix("/app0/sce_sys", app0SubLinkBuf, sizeof(app0SubLinkBuf)) > 0);
    Require(symlink_nid_postfix("sce_sys/param.json", "/app0/guest_escape") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "guest_escape"));
    Require(symlink_nid_postfix("param.json", "/app0/sce_sys/guest_escape") == -1 && Error() == 13);
    Require(!HostEntryExists(outsideApp0Dir / "sce_sys" / "guest_escape"));
    Require(rename_nid_postfix("/a/b/escape", "/app0/escape") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "a" / "b" / "escape") && !HostEntryExists(sandbox / "app0" / "escape"));
    std::filesystem::create_directories(sandbox / "app0" / "a" / "b");
    Require(symlink_nid_postfix("a/b/../../../secret", "/app0/l") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "l"));
    Require(symlink_nid_postfix("a/../../x", "/app0/m_link") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "m_link"));
    std::filesystem::create_directories(sandbox / "ok" / "dir" / "sub_tmp");
    Require(symlink_nid_postfix("sub_tmp/../../dir/file.txt", "/ok/dir/parent_after_name") == 0);
    Require(rename_nid_postfix("/ok/dir/parent_after_name", "/app0/parent_after_name") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "ok" / "dir" / "parent_after_name") && !HostEntryExists(sandbox / "app0" / "parent_after_name"));
    Require(linkat_nid_postfix(rootFd, "ok/dir/parent_after_name", rootFd, "app0/parent_after_name", 0) == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "parent_after_name"));
    RemoveSymlink(sandbox / "ok" / "dir" / "parent_after_name");
    std::filesystem::remove(sandbox / "ok" / "dir" / "sub_tmp");

    std::filesystem::create_directories(sandbox / "stage" / "a" / "b");
    {
        std::ofstream stageFile(sandbox / "stage" / "plain.txt");
        stageFile << "s";
    }
    {
        std::ofstream secretFile(work / "secret");
        secretFile << "x";
    }
    Require(symlink_nid_postfix("app0", "/to_app0") == 0);
    Require(symlink_nid_postfix("a/b/../../../secret", "/stage/l") == 0);
    Require(symlink_nid_postfix("a/b/../../a", "/to_app0/l_sym") == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "l_sym"));
    Require(rename_nid_postfix("/stage/l", "/to_app0/l") == -1 && Error() == 13);
    Require(IsHostSymlink(sandbox / "stage" / "l") && !HostEntryExists(sandbox / "app0" / "l"));
    Require(linkat_nid_postfix(rootFd, "stage/l", rootFd, "to_app0/l", 0) == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "app0" / "l"));
    Require(symlink_nid_postfix("../stage", "/app0/d") == 0);
    const int stageViaApp0Fd = open_nid_postfix("/app0/d/plain.txt", SCE_KERNEL_O_RDONLY, 0);
    Require(stageViaApp0Fd >= 0);
    char stageByte = 0;
    Require(sceKernelRead(stageViaApp0Fd, &stageByte, 1) == 1 && stageByte == 's');
    Require(sceKernelClose(stageViaApp0Fd) == 0);
    std::filesystem::remove(sandbox / "stage" / "a" / "b");
    Require(symlink_nid_postfix(".", "/stage/a/b") == 0);
    Require(open_nid_postfix("/stage/l", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(open_nid_postfix("/app0/d/l", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(open_nid_postfix("/mnt/sandbox/PPSA00001_000/app0/d/l", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(readlink_nid_postfix("/app0/d/l", app0SubLinkBuf, sizeof(app0SubLinkBuf)) == -1 && Error() == 13);
    RemovePathAlias_nid_no_patch("/mnt/sandbox/PPSA00001_000/app0");
    RemoveSymlink(sandbox / "app0" / "d");
    RemoveSymlink(sandbox / "to_app0");
    RemoveSymlink(sandbox / "stage" / "l");
    RemoveSymlink(sandbox / "stage" / "a" / "b");
    std::filesystem::remove_all(sandbox / "stage");
    std::filesystem::remove(work / "secret");

    std::filesystem::remove_all(sandbox / "app0" / "a");
    RemoveSymlink(sandbox / "app0" / "sce_sys");
    std::filesystem::remove(sandbox / "app0");

    Require(CreateHostDirectorySymlink(canonicalSandbox / "ok", work / "outside_bounce"));
    Require(CreateHostFileSymlink(std::filesystem::canonical(work) / "outside_bounce" / "dir" / "file.txt", sandbox / "via_outside_bounce"));
    Require(ResolvePathError_nid_no_patch("/via_outside_bounce", resolved, false, true) == 13);
    Require(open_nid_postfix("/via_outside_bounce", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    RemoveSymlink(sandbox / "via_outside_bounce");
    RemoveSymlink(work / "outside_bounce");

    Require(CreateHostFileSymlink("../../sandbox/ok/dir/file.txt", sandbox / "a" / "reenter_same_root"));
    Require(ResolvePathError_nid_no_patch("/a/reenter_same_root", resolved, false, true) == 13);
    RemoveSymlink(sandbox / "a" / "reenter_same_root");

    Require(CreateHostFileSymlink("../ok/dir/file.txt", sandbox / "rel_escape_at_root"));
    Require(open_nid_postfix("/rel_escape_at_root", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(linkat_nid_postfix(rootFd, "rel_escape_at_root", rootFd, "a/rel_safe_in_a", 0) == 0);
    const int linkedSafeFd = open_nid_postfix("/a/rel_safe_in_a", SCE_KERNEL_O_RDONLY, 0);
    Require(linkedSafeFd >= 0);
    char linkedSafeByte = 0;
    Require(sceKernelRead(linkedSafeFd, &linkedSafeByte, 1) == 1 && linkedSafeByte == 'o');
    Require(sceKernelClose(linkedSafeFd) == 0);
    Require(linkat_nid_postfix(rootFd, "a/b/escape", rootFd, "linkat_escape", 0) == -1 && Error() == 13);
    Require(!HostEntryExists(sandbox / "linkat_escape"));
    RemoveSymlink(sandbox / "a" / "rel_safe_in_a");
    RemoveSymlink(sandbox / "rel_escape_at_root");

    Require(sceKernelMkdir("/cached_dir", 0755) == 0);
    const int cachedFile = open_nid_postfix("/cached_dir/file.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600);
    Require(cachedFile >= 0 && sceKernelClose(cachedFile) == 0);
    Require(stat_nid_postfix("/cached_dir/file.txt", &app0Stat) == 0);
    Require(unlink_nid_postfix("/cached_dir/file.txt") == 0);
    Require(stat_nid_postfix("/cached_dir", &app0Stat) == 0);
    Require(rmdir_nid_postfix("/cached_dir") == 0);
    Require(CreateHostDirectorySymlink("../..", sandbox / "cached_dir"));
    Require(open_nid_postfix("/cached_dir/canary_cached.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(work / "canary_cached.txt"));
    RemoveSymlink(sandbox / "cached_dir");

    const auto removeKeepTarget = work / "remove_keep.txt";
    {
        std::ofstream keepFile(removeKeepTarget);
        keepFile << "k";
    }
    Require(CreateHostFileSymlink("../remove_keep.txt", sandbox / "remove_escape"));
    Require(open_nid_postfix("/remove_escape", SCE_KERNEL_O_RDONLY, 0) == -1 && Error() == 13);
    Require(remove_nid_postfix("/remove_escape") == 0);
    Require(!HostEntryExists(sandbox / "remove_escape"));
    Require(std::filesystem::exists(removeKeepTarget));
    Require(sceKernelMkdir("/remove_cached_dir", 0755) == 0);
    Require(stat_nid_postfix("/remove_cached_dir", &app0Stat) == 0);
    Require(remove_nid_postfix("/remove_cached_dir") == 0);
    Require(CreateHostDirectorySymlink("../..", sandbox / "remove_cached_dir"));
    Require(open_nid_postfix("/remove_cached_dir/canary_removed.txt", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT, 0600) == -1 && Error() == 13);
    Require(!std::filesystem::exists(work / "canary_removed.txt"));
    RemoveSymlink(sandbox / "remove_cached_dir");
    std::filesystem::remove(removeKeepTarget);

    Require(sceKernelClose(dirDFd) == 0);
    Require(sceKernelClose(dirAFd) == 0);
    Require(sceKernelClose(rootFd) == 0);

    RemoveSymlink(sandbox / "a" / "b" / "escape");
    RemoveSymlink(sandbox / "d" / "e" / "sub" / "dir_escape");
    RemoveSymlink(sandbox / "ok" / "dir" / "sub_moved" / "link_moved");
    RemoveSymlink(sandbox / "ok" / "dir" / "dangling");
    std::filesystem::current_path(originalCwd);
    std::filesystem::remove_all(work);
    return 0;
}
