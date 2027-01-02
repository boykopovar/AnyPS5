#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/RemoveTree.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <xmmintrin.h>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif
#endif
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
std::vector<std::filesystem::path> longTree;
#endif

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Kernel sys check failed at line %u (guest errno %d)\n", location.line(), *__error_nid_postfix());
#ifdef _WIN32
        for (auto entry = longTree.rbegin(); entry != longTree.rend(); ++entry) {
            const auto path = LR"(\\?\)" + std::filesystem::absolute(*entry).wstring();
            if (::RemoveDirectoryW(path.c_str()) == FALSE) ::DeleteFileW(path.c_str());
        }
#endif
        std::abort();
    }
}

int Error() {
    return *__error_nid_postfix();
}

void WriteHostSentinel(const std::filesystem::path& path) {
    {
        std::ofstream out(path);
        out << "HOST-SECRET";
    }
    std::error_code status;
    Require(std::filesystem::is_regular_file(path, status) && std::filesystem::file_size(path, status) == 11 && !status);
}

template <typename Callable>
bool Faults(const char* function, Callable&& callable) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t length = std::strlen(function);
        return std::strncmp(message, function, length) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

void ThreadAndSessionTests(int descriptor) {
    PthreadMutex mutex = nullptr;
    Require(scePthreadMutexIsowned(&mutex) == 0);
    Require(scePthreadMutexInit(&mutex, nullptr, "isowned") == 0);
    Require(scePthreadMutexIsowned(&mutex) == 0);
    Require(scePthreadMutexLock(&mutex) == 0);
    Require(scePthreadMutexIsowned(&mutex) == SceKernelError(1));
    int fromOther = -1;
    std::thread([&] { fromOther = scePthreadMutexIsowned(&mutex); }).join();
    Require(fromOther == 0);
    Require(scePthreadMutexUnlock(&mutex) == 0);
    Require(scePthreadMutexIsowned(&mutex) == 0);
    Require(scePthreadMutexDestroy(&mutex) == 0);
    Require(scePthreadMutexIsowned(&mutex) == 0);

    const char record[] = "trace";
    *__error_nid_postfix() = 0;
    Require(utrace_nid_postfix(record, sizeof(record)) == 0 && Error() == 0);
    Require(utrace_nid_postfix(nullptr, 0) == 0);
    Require(utrace_nid_postfix(nullptr, 4096) == 0 && Error() == 0);

    const int session = getsid_nid_postfix(0);
    Require(session > 0);
    Require(tcsetsid_nid_postfix(descriptor, session + 1) == -1 && Error() == 22);
    Require(tcsetsid_nid_postfix(-1, session + 1) == -1 && Error() == 22);
    Require(tcsetsid_nid_postfix(descriptor, session) == -1 && Error() == 25);
    Require(tcsetsid_nid_postfix(-1, session) == -1 && Error() == 9);
    const int socketDescriptor = socket_nid_postfix(2, 2, 0);
    Require(socketDescriptor >= 0);
    Require(tcsetsid_nid_postfix(socketDescriptor, session) == -1 && Error() == 49);
    Require(close_nid_postfix(socketDescriptor) == 0);
    int localPair[2] = {-1, -1};
    Require(socketpair_nid_postfix(1, 1, 0, localPair) == 0);
    Require(tcsetsid_nid_postfix(localPair[0], session) == -1 && Error() == 45);
    Require(close_nid_postfix(localPair[0]) == 0 && close_nid_postfix(localPair[1]) == 0);
}

bool ChrootThrows(const std::string& path) {
    try {
        chroot_nid_postfix(path.c_str());

    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), path.c_str()) != nullptr;
    }
    return false;
}

template <typename Call>
bool ThrowsNaming(Call call, const char* text) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), text) != nullptr;
    }
    return false;
}

#ifdef _WIN32
unsigned long LinkCount(const std::string& path) {
    const HANDLE link = CreateFileW(std::filesystem::path(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(link != INVALID_HANDLE_VALUE);
    BY_HANDLE_FILE_INFORMATION information{};
    const bool read = GetFileInformationByHandle(link, &information) != 0;
    CloseHandle(link);
    Require(read);
    return information.nNumberOfLinks;
}
#else
nlink_t LinkCount(const std::string& path) {
    struct stat status {};
    Require(::lstat(path.c_str(), &status) == 0);
    return status.st_nlink;
}
#endif

std::string LinkTarget(const std::string& path) {
    char buffer[256]{};
    const std::int64_t length = readlink_nid_postfix(path.c_str(), buffer, sizeof(buffer));
    Require(length > 0);
    return std::string(buffer, static_cast<std::size_t>(length));
}

#ifndef _WIN32
void LinkPermissionErrorTests(const std::filesystem::path& root, const std::string& file) {
    if (geteuid() == 0) return;
    const auto denied = root / "link-denied";
    Require(std::filesystem::create_directory(denied));
    const auto originalPermissions = std::filesystem::status(denied).permissions();
    std::filesystem::permissions(denied, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    if (::access(denied.c_str(), W_OK) == 0) {
        std::filesystem::permissions(denied, originalPermissions);
        Require(std::filesystem::remove(denied));
        return;
    }
    const auto created = (denied / "new.txt").string();
    const auto symbolic = (root / "link-permission-source").string();
    Require(symlink_nid_postfix("owned.txt", symbolic.c_str()) == 0);
    const int result = link_nid_postfix(file.c_str(), created.c_str());
    const int error = Error();
    const int nofollowResult = linkat_nid_postfix(-100, symbolic.c_str(), -100, created.c_str(), 0);
    const int nofollowError = Error();
    std::filesystem::permissions(denied, originalPermissions);
    Require(result == -1 && error == 13);
    Require(nofollowResult == -1 && nofollowError == 13);
    Require(std::filesystem::remove(symbolic) && std::filesystem::remove(denied));
}

void SymlinkPermissionErrorTests(const std::filesystem::path& root) {
    if (geteuid() == 0) return;
    const auto denied = root / "symlink-denied";
    Require(std::filesystem::create_directory(denied));
    const auto originalPermissions = std::filesystem::status(denied).permissions();
    std::filesystem::permissions(denied, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    if (::access(denied.c_str(), W_OK) == 0) {
        std::filesystem::permissions(denied, originalPermissions);
        Require(std::filesystem::remove(denied));
        return;
    }
    const auto created = (denied / "new.link").string();
    const int result = symlink_nid_postfix("owned.txt", created.c_str());
    const int error = Error();
    const int atResult = symlinkat_nid_postfix("owned.txt", -100, created.c_str());
    const int atError = Error();
    std::filesystem::permissions(denied, originalPermissions);
    Require(result == -1 && error == 13);
    Require(atResult == -1 && atError == 13);
    Require(std::filesystem::remove(denied));
}
#endif

void OwnershipAndLinkTests(const std::filesystem::path& root) {
    constexpr std::uint32_t Unchanged = 0xFFFFFFFFu;
    const auto file = (root / "owned.txt").string();
    std::ofstream(file).put('x');
#ifndef _WIN32
    LinkPermissionErrorTests(root, file);
    SymlinkPermissionErrorTests(root);
#endif
    const auto missing = (root / "missing.txt").string();
    const auto throughFile = file + "/inner";
    const auto linked = (root / "linked.txt").string();
    const auto other = (root / "other.txt").string();
    Require(chown_nid_postfix(file.c_str(), 0, 0) == 0);
    Require(chown_nid_postfix(file.c_str(), Unchanged, Unchanged) == 0);
    Require(lchown_nid_postfix(file.c_str(), 0, Unchanged) == 0);
    Require(fchownat_nid_postfix(-100, file.c_str(), Unchanged, 0, 0) == 0);
    Require(fchownat_nid_postfix(-100, file.c_str(), 0, 0, 0x200) == 0);
    for (const auto call : {chown_nid_postfix, lchown_nid_postfix}) {
        Require(call(missing.c_str(), 0, 0) == -1 && Error() == 2);
        Require(call(throughFile.c_str(), 0, 0) == -1 && Error() == 20);
        Require(call("", 0, 0) == -1 && Error() == 2);
        Require(call(nullptr, 0, 0) == -1 && Error() == 14);
    }
    Require(fchownat_nid_postfix(-100, missing.c_str(), 0, 0, 0) == -1 && Error() == 2);
    Require(fchownat_nid_postfix(-100, file.c_str(), 0, 0, 0x400) == -1 && Error() == 22);
    Require(chown_nid_postfix(missing.c_str(), 1000, 0) == -1 && Error() == 2);
    Require(chown_nid_postfix(nullptr, 1000, 0) == -1 && Error() == 14);
    Require(lchown_nid_postfix(throughFile.c_str(), 0, 1000) == -1 && Error() == 20);
    Require(fchownat_nid_postfix(-100, missing.c_str(), 1000, 0, 0) == -1 && Error() == 2);
    Require(fchownat_nid_postfix(4321, "owned.txt", 1000, 0, 0) == -1 && Error() == 9);
    Require(fchownat_nid_postfix(-100, file.c_str(), 1000, 0, 0x400) == -1 && Error() == 22);
    const int directory = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    Require(fchownat_nid_postfix(directory, "owned.txt", 0, 0, 0) == 0);
    Require(fchownat_nid_postfix(directory, "missing.txt", 0, 0, 0) == -1 && Error() == 2);
    Require(fchownat_nid_postfix(directory, "missing.txt", 1000, 0, 0) == -1 && Error() == 2);
    Require(linkat_nid_postfix(-100, file.c_str(), -100, linked.c_str(), 0) == 0);
    Require(std::filesystem::hard_link_count(file) == 2);
    Require(linkat_nid_postfix(-100, file.c_str(), -100, linked.c_str(), 0x400) == -1 && Error() == 17);
    Require(linkat_nid_postfix(-100, missing.c_str(), -100, other.c_str(), 0x400) == -1 && Error() == 2);
    Require(linkat_nid_postfix(-100, file.c_str(), -100, other.c_str(), 0x200) == -1 && Error() == 22);
    Require(linkat_nid_postfix(-100, nullptr, -100, other.c_str(), 0) == -1 && Error() == 14);
    Require(linkat_nid_postfix(-100, "", -100, other.c_str(), 0) == -1 && Error() == 2);
    Require(linkat_nid_postfix(directory, "owned.txt", -100, other.c_str(), 0) == 0);
    Require(std::filesystem::hard_link_count(file) == 3 && std::filesystem::remove(other));
    Require(linkat_nid_postfix(-100, file.c_str(), directory, "other.txt", 0) == 0);
    Require(std::filesystem::hard_link_count(file) == 3);
    Require(linkat_nid_postfix(directory, "owned.txt", directory, "other.txt", 0) == -1 && Error() == 17);
    Require(linkat_nid_postfix(directory, "missing.txt", directory, "absent.txt", 0) == -1 && Error() == 2);
    Require(linkat_nid_postfix(4321, "owned.txt", directory, "absent.txt", 0) == -1 && Error() == 9);
    Require(linkat_nid_postfix(directory, "owned.txt", 4321, "absent.txt", 0) == -1 && Error() == 9);
    Require(linkat_nid_postfix(directory, "missing.txt", 4321, "absent.txt", 0) == -1 && Error() == 2);
    Require(linkat_nid_postfix(directory, "missing.txt", -100, nullptr, 0) == -1 && Error() == 2);
    Require(linkat_nid_postfix(-100, root.string().c_str(), 4321, "absent.txt", 0) == -1 && Error() == 1);
    Require(linkat_nid_postfix(-100, root.string().c_str(), -100, "", 0) == -1 && Error() == 1);
    Require(linkat_nid_postfix(directory, "owned.txt", -100, nullptr, 0) == -1 && Error() == 14);
    Require(linkat_nid_postfix(directory, "owned.txt", -100, "", 0) == -1 && Error() == 2);
    const int plain = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(plain >= 0);
    Require(linkat_nid_postfix(plain, "owned.txt", directory, "absent.txt", 0) == -1 && Error() == 20);
    Require(linkat_nid_postfix(directory, "owned.txt", plain, "absent.txt", 0) == -1 && Error() == 20);
    Require(sceKernelClose(plain) == 0 && std::filesystem::remove(other));
    Require(!std::filesystem::exists(root / "absent.txt"));
    const auto symbolic = (root / "owned.link").string();
    const auto dangling = (root / "dangling.link").string();
    if (symlink_nid_postfix("owned.txt", symbolic.c_str()) == 0) {
        Require(symlink_nid_postfix("missing.txt", dangling.c_str()) == 0);
        Require(chown_nid_postfix(symbolic.c_str(), 0, 0) == 0 && lchown_nid_postfix(symbolic.c_str(), 0, 0) == 0);
        Require(chown_nid_postfix(dangling.c_str(), 0, 0) == -1 && Error() == 2);
        Require(lchown_nid_postfix(dangling.c_str(), 0, 0) == 0);
        Require(fchownat_nid_postfix(-100, dangling.c_str(), 0, 0, 0) == -1 && Error() == 2);
        Require(fchownat_nid_postfix(-100, dangling.c_str(), 0, 0, 0x200) == 0);
        const auto symbolicCopy = (root / "copy.link").string();
        const auto danglingCopy = (root / "dangling.copy").string();
        Require(linkat_nid_postfix(-100, symbolic.c_str(), -100, symbolicCopy.c_str(), 0) == 0);
        Require(LinkTarget(symbolicCopy) == "owned.txt" && LinkCount(symbolic) == 2);
        Require(std::filesystem::hard_link_count(file) == 2);
        Require(linkat_nid_postfix(directory, "dangling.link", directory, "dangling.copy", 0) == 0);
        Require(LinkTarget(danglingCopy) == "missing.txt" && LinkCount(dangling) == 2);
        Require(linkat_nid_postfix(-100, dangling.c_str(), -100, other.c_str(), 0x400) == -1 && Error() == 2);
        Require(linkat_nid_postfix(-100, symbolic.c_str(), -100, linked.c_str(), 0) == -1 && Error() == 17);
        Require(linkat_nid_postfix(-100, symbolic.c_str(), -100, (missing + "/inner").c_str(), 0) == -1 && Error() == 2);
        Require(linkat_nid_postfix(-100, symbolic.c_str(), -100, (throughFile + "/inner").c_str(), 0) == -1 && Error() == 20);
        Require(LinkCount(symbolic) == 2 && !std::filesystem::exists(std::filesystem::symlink_status(other)));
        Require(unlink_nid_postfix(symbolicCopy.c_str()) == 0 && unlink_nid_postfix(danglingCopy.c_str()) == 0);
        Require(LinkCount(symbolic) == 1 && LinkCount(dangling) == 1 && std::filesystem::hard_link_count(file) == 2);
        const auto folder = root / "folder";
        const auto folderLink = (root / "folder.link").string();
        Require(std::filesystem::create_directory(folder) && symlink_nid_postfix("folder", folderLink.c_str()) == 0);
        Require(linkat_nid_postfix(-100, folderLink.c_str(), -100, other.c_str(), 0x400) == -1 && Error() == 1);
#ifdef _WIN32
        Require(RemoveDirectoryW(std::filesystem::path(folderLink).c_str()) != 0 && std::filesystem::remove(folder));
#else
        const auto folderCopy = (root / "folder.copy").string();
        Require(linkat_nid_postfix(-100, folderLink.c_str(), -100, folderCopy.c_str(), 0) == 0);
        Require(LinkTarget(folderCopy) == "folder" && LinkCount(folderLink) == 2);
        Require(std::filesystem::remove(folderCopy));
        Require(std::filesystem::remove(folderLink) && std::filesystem::remove(folder));
#endif
        Require(linkat_nid_postfix(-100, symbolic.c_str(), -100, other.c_str(), 0x400) == 0);
#ifdef _WIN32
        Require((GetFileAttributesW(std::filesystem::path(other).c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) == 0);
#else
        Require(!std::filesystem::is_symlink(std::filesystem::symlink_status(other)));
#endif
        Require(std::filesystem::hard_link_count(file) == 3);
        Require(std::filesystem::remove(other) && unlink_nid_postfix(symbolic.c_str()) == 0 && unlink_nid_postfix(dangling.c_str()) == 0);
    }
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove(linked) && std::filesystem::remove(file));
}

bool SymlinkTargetThrows(const char* target, const std::string& created) {
    try {
        symlink_nid_postfix(target, created.c_str());

    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool RemoveSymlink(const std::string& link) {
#ifdef _WIN32
    // std::filesystem::remove follows the link, reports a dangling one as
    // missing and clears the error, so remove the reparse point itself. A
    // directory reparse point, such as the one the "..." target creates, is
    // refused by DeleteFileW and needs RemoveDirectoryW instead.
    const auto wide = std::filesystem::path(link).wstring();
    return DeleteFileW(wide.c_str()) != FALSE || RemoveDirectoryW(wide.c_str()) != FALSE;
#else
    return std::filesystem::remove(link);
#endif
}

class GuardedPaths {
public:
    GuardedPaths() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    }

    ~GuardedPaths() {
#ifdef _WIN32
        Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(memory, 2 * page) == 0);
#endif
    }

    char* Unreadable() const { return memory + page; }
    char* Crossing() const { return memory + page - 3; }
    char* Boundary() const { return memory + page - 2; }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

void CheckUnreadablePaths(const std::string& renameSource, int directory) {
    constexpr int Fault = 14;
    constexpr int KernelFault = static_cast<int>(0x8002000Eu);
    GuardedPaths paths;
    std::memcpy(paths.Crossing(), "abc", 3);
    std::string copy;
    Require(CopyGuestPath_nid_no_patch(paths.Unreadable(), copy) == Fault);
    Require(CopyGuestPath_nid_no_patch(paths.Crossing(), copy) == Fault);
    paths.Boundary()[0] = '.';
    paths.Boundary()[1] = '\0';
    Require(CopyGuestPath_nid_no_patch(paths.Boundary(), copy) == 0 && copy == ".");
    const std::string maximum(1023, 'p');
    std::array<char, 1024> unterminated{};
    unterminated.fill('p');
    Require(CopyGuestPath_nid_no_patch(maximum.c_str(), copy) == 0 && copy == maximum);
    Require(CopyGuestPath_nid_no_patch(unterminated.data(), copy) == 63);
    const auto posixFault = [&](auto call) {
        *__error_nid_postfix() = 0;
        Require(call() == -1 && Error() == Fault);
    };
    FileStat status{};
    char linkBuffer[16]{};
    posixFault([&] { return open_nid_postfix(paths.Unreadable(), SCE_KERNEL_O_RDONLY, 0); });
    posixFault([&] { return chmod_nid_postfix(paths.Unreadable(), 0); });
    posixFault([&] { return mkdir_nid_postfix(paths.Unreadable(), 0755); });
    posixFault([&] { return rmdir_nid_postfix(paths.Unreadable()); });
    posixFault([&] { return unlink_nid_postfix(paths.Unreadable()); });
    posixFault([&] { return stat_nid_postfix(paths.Unreadable(), &status); });
    posixFault([&] { return lstat_nid_postfix(paths.Unreadable(), &status); });
    posixFault([&] { return truncate_nid_postfix(paths.Unreadable(), 0); });
    posixFault([&] { return utimes_nid_postfix(paths.Unreadable(), nullptr); });
    posixFault([&] { return lutimes_nid_postfix(paths.Unreadable(), nullptr); });
    posixFault([&] { return readlink_nid_postfix(paths.Unreadable(), linkBuffer, sizeof(linkBuffer)); });
    posixFault([&] { return pathconf_nid_postfix(paths.Unreadable(), 4); });
    posixFault([&] { return chroot_nid_postfix(paths.Unreadable()); });
    posixFault([&] { return link_nid_postfix(paths.Unreadable(), "unused-link"); });
    posixFault([&] { return link_nid_postfix(renameSource.c_str(), paths.Unreadable()); });
    posixFault([&] { return symlink_nid_postfix(paths.Unreadable(), "unused-symlink"); });
    posixFault([&] { return symlink_nid_postfix("target", paths.Unreadable()); });
    posixFault([&] { return openat_nid_postfix(-100, paths.Unreadable(), SCE_KERNEL_O_RDONLY); });
    posixFault([&] { return mkdirat_nid_postfix(-100, paths.Unreadable(), 0755); });
    posixFault([&] { return fchmodat_nid_postfix(-100, paths.Unreadable(), 0, 0); });
    posixFault([&] { return lchmod_nid_postfix(paths.Unreadable(), 0); });
    posixFault([&] { return fstatat_nid_postfix(-100, paths.Unreadable(), &status, 0); });
    posixFault([&] { return unlinkat_nid_postfix(-100, paths.Unreadable(), 0); });
    posixFault([&] { return readlinkat_nid_postfix(-100, paths.Unreadable(), linkBuffer, sizeof(linkBuffer)); });
    posixFault([&] { return renameat_nid_postfix(-100, paths.Unreadable(), -100, "unused-rename"); });
    posixFault([&] { return renameat_nid_postfix(-100, renameSource.c_str(), -100, paths.Unreadable()); });
    posixFault([&] { return openat_nid_postfix(directory, paths.Unreadable(), SCE_KERNEL_O_RDONLY); });
    posixFault([&] { return mkdirat_nid_postfix(directory, paths.Unreadable(), 0755); });
    posixFault([&] { return fchmodat_nid_postfix(directory, paths.Unreadable(), 0, 0); });
    posixFault([&] { return fstatat_nid_postfix(directory, paths.Unreadable(), &status, 0); });
    posixFault([&] { return unlinkat_nid_postfix(directory, paths.Unreadable(), 0); });
    posixFault([&] { return readlinkat_nid_postfix(directory, paths.Unreadable(), linkBuffer, sizeof(linkBuffer)); });
    posixFault([&] { return renameat_nid_postfix(directory, paths.Unreadable(), directory, "unused-rename"); });
    posixFault([&] { return renameat_nid_postfix(directory, "file.txt", directory, paths.Unreadable()); });
    *__error_nid_postfix() = 0;
    Require(renameat_nid_postfix(directory, "missing", directory, paths.Unreadable()) == -1 && Error() == 2);
    *__error_nid_postfix() = 0;
    Require(link_nid_postfix("missing", paths.Unreadable()) == -1 && Error() == 2);
    posixFault([&] { return shm_open_nid_postfix(paths.Unreadable(), SCE_KERNEL_O_RDWR, 0600); });
    posixFault([&] { return shm_unlink_nid_postfix(paths.Unreadable()); });
    posixFault([&] { return kldload_nid_postfix(paths.Unreadable()); });
    posixFault([&] { return mount_nid_postfix(paths.Unreadable(), "/mnt", 0, nullptr); });
    *__error_nid_postfix() = 0;
    Require(unmount_nid_postfix(paths.Unreadable(), 0) == -1 && Error() == 1);
    Require(sceKernelOpen(paths.Unreadable(), SCE_KERNEL_O_RDONLY, 0) == KernelFault);
    Require(sceKernelStat(paths.Unreadable(), &status) == KernelFault);
    Require(sceKernelMkdir(paths.Unreadable(), 0755) == KernelFault);
    Require(sceKernelRmdir(paths.Unreadable()) == KernelFault);
    Require(sceKernelUnlink(paths.Unreadable()) == KernelFault);
    Require(sceKernelChmod_nid_postfix(paths.Unreadable(), 0) == KernelFault);
    Require(sceKernelTruncate_nid_postfix(paths.Unreadable(), 0) == KernelFault);
    Require(sceKernelUtimes_nid_postfix(paths.Unreadable(), nullptr) == KernelFault);
    Require(sceKernelCheckReachability(paths.Unreadable()) == KernelFault);
    Require(sceKernelRename(paths.Unreadable(), ".") == KernelFault);
    Require(sceKernelRename(renameSource.c_str(), paths.Unreadable()) == KernelFault);
    Require(!std::filesystem::exists("unused-link") && !std::filesystem::exists("unused-symlink") && !std::filesystem::exists("unused-rename"));
}

void CheckReservedNameInDirectoryDescriptor(const std::filesystem::path& root) {
    constexpr const char* name = "\xC3\x9C" "bung:1?.sav";
    constexpr std::int64_t seconds = 1000000000;
    const int directory = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    const int file = openat_nid_postfix(directory, name, SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_WRONLY, 0666);
    Require(directory >= 0 && file >= 0 && sceKernelClose(file) == 0);
    const KernelTimeval times[2] = {{seconds, 0}, {seconds, 0}};
    Require(futimesat_nid_postfix(directory, name, times) == 0);
    FileStat status{};
    const auto path = root.string() + "/" + name;
    Require(sceKernelStat(path.c_str(), &status) == 0 && status.st_mtim.tv_sec == seconds);
    Require(sceKernelUnlink(path.c_str()) == 0 && sceKernelClose(directory) == 0);
}

void CheckSymlinkTargetRestrictions(const std::filesystem::path& root) {
    const auto created = (root / "rejected").string();
    for (const auto& target : {std::string("a/../b"), std::string("a/../../x"), std::string("/abs")})
        Require(SymlinkTargetThrows(target.c_str(), created));
#ifdef _WIN32
    for (const auto& target : {std::string("C:/"), std::string("\\\\server\\share")})
        Require(SymlinkTargetThrows(target.c_str(), created));
#endif
    const auto links = [](const std::string& created, const char* target) {
        char buffer[64];
        const auto length = std::strlen(target);
        return readlink_nid_postfix(created.c_str(), buffer, sizeof(buffer)) == static_cast<std::int64_t>(length) &&
            std::memcmp(buffer, target, length) == 0;
    };
    const auto nested = (root / "accepted-nested").string();
    const int link = symlink_nid_postfix("sub/dir", nested.c_str());
    if (link == 0) {
        Require(links(nested, "sub/dir"));
        const auto dots = (root / "accepted-dots").string();
        Require(symlink_nid_postfix("a..b", dots.c_str()) == 0 && links(dots, "a..b"));
        const auto ellipsis = (root / "accepted-ellipsis").string();
        Require(symlink_nid_postfix("...", ellipsis.c_str()) == 0 && links(ellipsis, "..."));
        Require(RemoveSymlink(nested) && RemoveSymlink(dots) && RemoveSymlink(ellipsis));
        const auto climb = root / "climb";
        Require(std::filesystem::create_directories(climb / "deeper"));
        const auto readsFile = [](const std::string& link) {
            const int fd = sceKernelOpen(link.c_str(), SCE_KERNEL_O_RDONLY, 0);
            char byte = 0;
            const bool read = fd >= 0 && sceKernelRead(fd, &byte, 1) == 1 && byte == 'x';
            return fd >= 0 && sceKernelClose(fd) == 0 && read;
        };
        const auto up = (climb / "up").string();
        Require(symlink_nid_postfix("../file.txt", up.c_str()) == 0 && links(up, "../file.txt") && readsFile(up));
        const auto inner = (climb / "inner").string();
        Require(symlink_nid_postfix("deeper/../../file.txt", inner.c_str()) == 0 && links(inner, "deeper/../../file.txt") && readsFile(inner));
        const auto parent = (climb / "parent").string();
        Require(symlink_nid_postfix("..", parent.c_str()) == 0 && links(parent, "..") && readsFile((climb / "parent" / "file.txt").string()));
        const auto parentDangling = (climb / "dangling").string();
        Require(symlink_nid_postfix("../missing/x", parentDangling.c_str()) == 0 && links(parentDangling, "../missing/x"));
        const auto reservedTarget = (climb / "deeper").string() + "/re:a?l.txt";
        const int reservedFile = sceKernelOpen(reservedTarget.c_str(), SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_WRONLY, 0666);
        Require(reservedFile >= 0 && sceKernelWrite(reservedFile, "x", 1) == 1 && sceKernelClose(reservedFile) == 0);
        const auto reserved = (climb / "reserved").string();
        Require(symlink_nid_postfix("deeper/re:a?l.txt", reserved.c_str()) == 0 && links(reserved, "deeper/re:a?l.txt") && readsFile(reserved));
        Require(RemoveSymlink(reserved) && sceKernelUnlink(reservedTarget.c_str()) == 0);
        const auto mount = "/anyps5-symlink-climb-mount";
        AddPathAlias_nid_no_patch(mount, std::filesystem::absolute(climb).string().c_str());
        Require(symlink_nid_postfix("deeper/../up", (std::string(mount) + "/kept").c_str()) == 0 && readsFile((climb / "kept").string()));
        RemovePathAlias_nid_no_patch(mount);
        Require(RemoveSymlink(up) && RemoveSymlink(inner) && RemoveSymlink(parent) && RemoveSymlink(parentDangling));
        Require(RemoveSymlink((climb / "kept").string()));
        Require(std::filesystem::remove(climb / "deeper") && std::filesystem::remove(climb));
    } else {
        Require(link == -1 && Error() == 1);
        std::fprintf(stderr, "symbolic links unavailable: the symlink target success cases not tested\n");
    }
}

void CheckLinkSymbolicLinkLimit(const std::filesystem::path& root) {
    const auto chain = root / "link-chain";
    const auto folder = chain / "folder";
    Require(std::filesystem::create_directories(folder));
    std::ofstream((chain / "file.txt").string()).put('x');
    std::ofstream((folder / "file.txt").string()).put('x');
    const auto at = [&](const std::string& name) { return (chain / name).string(); };
    const auto fileLink = [](int index) { return "file" + std::to_string(index); };
    const auto folderLink = [](int index) { return "folder" + std::to_string(index); };
    const int first = symlink_nid_postfix("file.txt", at(fileLink(1)).c_str());
    if (first != 0) {
        Require(first == -1 && Error() == 1);
        std::fprintf(stderr, "symbolic links unavailable: the link chain limit not tested\n");
        Require(std::filesystem::remove(folder / "file.txt") && std::filesystem::remove(folder));
        Require(std::filesystem::remove(chain / "file.txt") && std::filesystem::remove(chain));
        return;
    }
    Require(symlink_nid_postfix("folder", at(folderLink(1)).c_str()) == 0);
    for (int index = 2; index <= 33; ++index) {
        Require(symlink_nid_postfix(fileLink(index - 1).c_str(), at(fileLink(index)).c_str()) == 0);
        Require(symlink_nid_postfix(folderLink(index - 1).c_str(), at(folderLink(index)).c_str()) == 0);
    }
    const auto copy = at("copy.txt");
    const auto linksTo = [&](const std::string& source, const std::string& created, const std::filesystem::path& file, const std::filesystem::path& createdFile) {
        const bool linked = link_nid_postfix(source.c_str(), created.c_str()) == 0 && std::filesystem::hard_link_count(file) == 2;
        return linked && std::filesystem::remove(createdFile);
    };
    const auto refused = [](int result) { return result == -1 && Error() == 62; };
    Require(linksTo(at(fileLink(32)), copy, chain / "file.txt", copy));
    Require(refused(link_nid_postfix(at(fileLink(33)).c_str(), copy.c_str())));
    Require(refused(linkat_nid_postfix(-100, at(fileLink(33)).c_str(), -100, copy.c_str(), 0x400)));
    Require(linkat_nid_postfix(-100, at(fileLink(33)).c_str(), -100, copy.c_str(), 0) == 0 && RemoveSymlink(copy));
    Require(linksTo(at(folderLink(32) + "/file.txt"), copy, folder / "file.txt", copy));
    Require(refused(link_nid_postfix(at(folderLink(33) + "/file.txt").c_str(), copy.c_str())));
    Require(refused(linkat_nid_postfix(-100, at(folderLink(33) + "/file.txt").c_str(), -100, copy.c_str(), 0)));
    Require(symlink_nid_postfix("file.txt", (folder / "inner").string().c_str()) == 0);
    Require(linksTo(at(folderLink(31) + "/inner"), copy, folder / "file.txt", copy));
    Require(refused(link_nid_postfix(at(folderLink(32) + "/inner").c_str(), copy.c_str())));
    Require(RemoveSymlink((folder / "inner").string()));
    Require(linksTo(at("file.txt"), at(folderLink(32) + "/created.txt"), chain / "file.txt", folder / "created.txt"));
    Require(refused(link_nid_postfix(at("file.txt").c_str(), at(folderLink(33) + "/created.txt").c_str())));
    Require(refused(linkat_nid_postfix(-100, at("file.txt").c_str(), -100, at(folderLink(33) + "/created.txt").c_str(), 0x400)));
#ifndef _WIN32
    const int chainDirectory = sceKernelOpen(chain.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(chainDirectory >= 0);
    const auto belowMissing = "missing/../" + fileLink(33);
    Require(linkat_nid_postfix(chainDirectory, belowMissing.c_str(), -100, copy.c_str(), 0x400) == -1 && Error() == 2);
    const auto belowFile = "file.txt/../" + fileLink(33);
    Require(linkat_nid_postfix(chainDirectory, belowFile.c_str(), -100, copy.c_str(), 0x400) == -1 && Error() == 20);
    Require(sceKernelClose(chainDirectory) == 0);
#endif
    Require(!std::filesystem::exists(copy) && !std::filesystem::exists(folder / "created.txt"));
    for (int index = 1; index <= 33; ++index) Require(RemoveSymlink(at(fileLink(index))) && RemoveSymlink(at(folderLink(index))));
    Require(std::filesystem::remove(folder / "file.txt") && std::filesystem::remove(folder));
    Require(std::filesystem::remove(chain / "file.txt") && std::filesystem::remove(chain));
}

UserUcontext sigreturnContext{};
UserUcontext sigreturnResume{};
volatile int sigreturnPasses = 0;
volatile std::uint32_t sigreturnMxcsr = 0;

std::uint32_t RoundingAndMasks(std::uint32_t mxcsr) {
    return mxcsr & ~0x3fu;
}

#ifndef _WIN32
void CheckLinkPreflightPermissions(const std::filesystem::path& root) {
    if (::geteuid() == 0) return;
    const auto sourceDirectory = root / "link-source-no-search";
    Require(std::filesystem::create_directory(sourceDirectory));
    const auto source = sourceDirectory / "source.txt";
    std::ofstream(source).put('x');
    const auto originalPermissions = std::filesystem::status(sourceDirectory).permissions();
    std::filesystem::permissions(sourceDirectory, std::filesystem::perms::none);
    if (::access(sourceDirectory.c_str(), X_OK) == 0) {
        std::filesystem::permissions(sourceDirectory, originalPermissions);
        Require(std::filesystem::remove(source) && std::filesystem::remove(sourceDirectory));
        return;
    }
    const auto nativeSourceDestination = root / "link-source-native.txt";
    const auto guestSourceDestination = root / "link-source-guest.txt";
    Require(::link(source.c_str(), nativeSourceDestination.c_str()) == -1 && errno == EACCES);
    Require(link_nid_postfix(source.string().c_str(), guestSourceDestination.string().c_str()) == -1 && Error() == 13);
    std::filesystem::permissions(sourceDirectory, originalPermissions);
    Require(std::filesystem::remove(source) && std::filesystem::remove(sourceDirectory));

    const auto destinationDirectory = root / "link-destination-no-search";
    Require(std::filesystem::create_directory(destinationDirectory));
    const auto accessible = root / "link-accessible.txt";
    std::ofstream(accessible).put('x');
    const auto destinationPermissions = std::filesystem::status(destinationDirectory).permissions();
    std::filesystem::permissions(destinationDirectory, std::filesystem::perms::none);
    const auto nativeDestination = destinationDirectory / "native.txt";
    const auto guestDestination = destinationDirectory / "guest.txt";
    Require(::link(accessible.c_str(), nativeDestination.c_str()) == -1 && errno == EACCES);
    Require(linkat_nid_postfix(-100, accessible.string().c_str(), -100, guestDestination.string().c_str(), 0) == -1 && Error() == 13);
    std::filesystem::permissions(destinationDirectory, destinationPermissions);
    Require(std::filesystem::remove(accessible) && std::filesystem::remove(destinationDirectory));
}
#endif

void SetContextMxcsr(UserUcontext& context, std::uint32_t mxcsr) {
    std::memcpy(reinterpret_cast<std::uint8_t*>(context.mcontext.fpstate) + 24, &mxcsr, sizeof(mxcsr));
}

void CheckSigreturnRefusals(const UserUcontext& valid) {
    UserUcontext bad = valid;
    bad.mcontext.flags = 0x8;
    Require(sigreturn_nid_postfix(&bad) == -1 && Error() == 22);
    for (const std::uint64_t privileged : {0x200ull, 0x3000ull, 0x20000ull, 0x80000ull}) {
        bad = valid;
        bad.mcontext.rflags ^= privileged;
        Require(sigreturn_nid_postfix(&bad) == -1 && Error() == 22);
    }
    bad = valid;
    bad.mcontext.fpformat = 0x10001;
    Require(sigreturn_nid_postfix(&bad) == -1 && Error() == 22);
    bad = valid;
    bad.mcontext.ownedfp = 0x20003;
    Require(sigreturn_nid_postfix(&bad) == -1 && Error() == 22);
    bad = valid;
    bad.mcontext.cs &= ~std::uint64_t{3};
    Require(ThrowsNaming([&] { sigreturn_nid_postfix(&bad); }, "not a user selector"));
}

void CheckSigreturn() {
    Require(sigreturn_nid_postfix(nullptr) == -1 && Error() == 14);
    const std::uint32_t savedMxcsr = _mm_getcsr();
    sigreturnPasses = 0;
    Require(getcontext_nid_postfix(&sigreturnContext) == 0);
    sigreturnMxcsr = _mm_getcsr();
    sigreturnPasses = sigreturnPasses + 1;
    std::uint32_t mask[4] = {};
    Require(sigprocmask_nid_postfix(1, nullptr, mask) == 0);
    const bool blocked = (mask[0] & (1u << 29)) != 0;
    if (sigreturnPasses == 1) {
        CheckSigreturnRefusals(sigreturnContext);
        sigreturnResume = sigreturnContext;
        sigreturnResume.mcontext.len = 0;
        sigreturnResume.sigmask[0] |= 1u << 29;
        SetContextMxcsr(sigreturnResume, 0x7f80);
        Require(setcontext_nid_postfix(&sigreturnResume) == -1 && Error() == 22);
        sigreturn_nid_postfix(&sigreturnResume);
        Require(false);
    }
    if (sigreturnPasses == 2) {
        Require(RoundingAndMasks(sigreturnMxcsr) == 0x7f80 && blocked);
        sigreturnResume = sigreturnContext;
        sigreturnResume.mcontext.fpformat = 0x10000;
        SetContextMxcsr(sigreturnResume, 0x5f80);
        _mm_setcsr(0x3f80);
        sigreturn_nid_postfix(&sigreturnResume);
        Require(false);
    }
    if (sigreturnPasses == 3) {
        Require(RoundingAndMasks(sigreturnMxcsr) == 0x3f80 && !blocked);
        sigreturnResume = sigreturnContext;
        sigreturnResume.mcontext.ownedfp = 0x20000;
        SetContextMxcsr(sigreturnResume, 0x5f80);
        sigreturn_nid_postfix(&sigreturnResume);
        Require(false);
    }
    Require(sigreturnPasses == 4 && RoundingAndMasks(sigreturnMxcsr) == 0x1f80 && !blocked);
    _mm_setcsr(savedMxcsr);
}

void CheckReboot() {
    for (const int options : {std::numeric_limits<std::int32_t>::min(), -1, 0, 1, 2, 0x10000, std::numeric_limits<std::int32_t>::max()}) {
        *__error_nid_postfix() = 73;
        Require(reboot_nid_postfix(options) == -1 && Error() == 1);
    }
}

void CheckSchedSetscheduler() {
    const Pthread self = scePthreadSelf();
    int savedPolicy = 0;
    KernelSchedParam saved{};
    Require(scePthreadGetschedparam(self, &savedPolicy, &saved) == 0);
    KernelSchedParam param{700};
    Require(sched_setscheduler_nid_postfix(0, 1, nullptr) == -1 && Error() == 14);
    Require(sched_setscheduler_nid_postfix(getpid_nid_postfix() + 1, 1, &param) == -1 && Error() == 3);
    Require(sched_setscheduler_nid_postfix(-1, 1, &param) == -1 && Error() == 3);
    Require(sched_setscheduler_nid_postfix(0, 1, reinterpret_cast<const KernelSchedParam*>(std::uintptr_t{0x10})) == -1 && Error() == 14);
    Require(sched_setscheduler_nid_postfix(getpid_nid_postfix() + 1, 1, reinterpret_cast<const KernelSchedParam*>(std::uintptr_t{0x10})) == -1 && Error() == 14);
    for (const int pid : {0, getpid_nid_postfix()}) {
        for (const int policy : {-1, 0, 1, 2, 3, 4, 7}) {
            Require(sched_setscheduler_nid_postfix(pid, policy, &param) == -1 && Error() == 1);
            param.sched_priority = 300;
            Require(sched_setscheduler_nid_postfix(pid, policy, &param) == -1 && Error() == 1);
            param.sched_priority = 700;
        }
    }
    int policy = 0;
    KernelSchedParam current{};
    Require(scePthreadGetschedparam(self, &policy, &current) == 0 && policy == savedPolicy && current.sched_priority == saved.sched_priority);
}

void CheckCondattrClock() {
    constexpr KernelClockid Realtime = 0;
    constexpr KernelClockid Monotonic = 4;
    PthreadCondattr attr = nullptr;
    KernelClockid clock = -1;
    Require(scePthreadCondattrGetclock(nullptr, &clock) == SCE_KERNEL_ERROR_EINVAL && clock == -1);
    Require(scePthreadCondattrGetclock(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadCondattrGetclock(&attr, &clock) == SCE_KERNEL_ERROR_EINVAL && clock == -1);
    Require(scePthreadCondattrGetclock(reinterpret_cast<const PthreadCondattr*>(0x10), &clock) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadCondattrInit(&attr) == 0 && attr != nullptr);
    Require(scePthreadCondattrGetclock(&attr, &clock) == 0 && clock == Realtime);
    Require(scePthreadCondattrSetclock(&attr, Monotonic) == 0);
    Require(scePthreadCondattrGetclock(&attr, &clock) == 0 && clock == Monotonic);
    bool unwritableFaulted = false;
    try { scePthreadCondattrGetclock(&attr, reinterpret_cast<KernelClockid*>(0x10)); } catch (const std::runtime_error& error) { unwritableFaulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr; }
    Require(unwritableFaulted);
    bool nullFaulted = false;
    try { scePthreadCondattrGetclock(&attr, nullptr); } catch (const std::runtime_error& error) { nullFaulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr; }
    Require(nullFaulted);
    Require(scePthreadCondattrDestroy(&attr) == 0 && attr == nullptr);
    clock = -1;
    Require(scePthreadCondattrGetclock(&attr, &clock) == SCE_KERNEL_ERROR_EINVAL && clock == -1);
}

template<class TRecord, class TWrite>
void CheckAmmWriter(TRecord record, TWrite write, int expected) {
    std::array<std::uint8_t, 64> recorded{};
    Apr::CommandBufferObject buffer{Apr::BufferType::Generic, 0, 0, 0, static_cast<std::uint32_t>(recorded.size()), recorded.data()};
    Require(record(&buffer) == expected);
    std::uint64_t measured = ~std::uint64_t{0};
    Require(write(nullptr, &measured) == expected);
    std::array<std::uint8_t, 64> written{};
    written.fill(0xCC);
    std::uint64_t reported = ~std::uint64_t{0};
    Require(write(written.data(), &reported) == expected);
    if (expected != 0) {
        Require(buffer.offset == 0 && measured == ~std::uint64_t{0} && reported == ~std::uint64_t{0});
        Require(std::all_of(written.begin(), written.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
        return;
    }
    Require(buffer.offset != 0 && measured == buffer.offset && reported == buffer.offset);
    Require(std::memcmp(written.data(), recorded.data(), buffer.offset) == 0 && written[buffer.offset] == 0xCC);
    written.fill(0xCC);
    Require(write(written.data(), nullptr) == 0 && std::memcmp(written.data(), recorded.data(), buffer.offset) == 0);
}

void CheckAmmWriteCommands() {
    constexpr std::uint64_t page = 0x4000;
    constexpr std::uint64_t address = 0x10000000;
    constexpr std::uint64_t source = 0x20000000;
    constexpr std::uint64_t directOffset = 0x300000;
    constexpr std::uint64_t size = 2 * page;
    constexpr std::int32_t type = 3;
    constexpr std::int32_t protection = 0x33;
    constexpr std::int32_t mask = 0x13;
    constexpr std::uint8_t gpuMaskId = 5;
    constexpr std::int32_t badProtection = 0x04;
    for (const auto [mapped, offset, protect, expected] : {std::tuple{address, directOffset, protection, 0}, std::tuple{address + 8, directOffset, protection, SCE_KERNEL_ERROR_EINVAL}, std::tuple{address, directOffset + 8, protection, SCE_KERNEL_ERROR_EINVAL}, std::tuple{address, directOffset, badProtection, SCE_KERNEL_ERROR_EINVAL}}) {
        const bool alignedOffset = offset == directOffset;
        if (alignedOffset) {
            CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMap(buffer, mapped, size, type, protect); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapCommand(dst, mapped, size, type, static_cast<std::uint32_t>(protect), outSize); }, expected);
            CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapWithGpuMaskId(buffer, mapped, size, type, protect, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapWithGpuMaskIdCommand(dst, mapped, size, type, static_cast<std::uint32_t>(protect), gpuMaskId, outSize); }, expected);
        }
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapDirect(buffer, mapped, offset, size, type, protect); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapDirectCommand(dst, mapped, offset, size, type, static_cast<std::uint32_t>(protect), outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapDirectWithGpuMaskId(buffer, mapped, offset, size, type, protect, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapDirectWithGpuMaskIdCommand(dst, mapped, offset, size, type, static_cast<std::uint32_t>(protect), gpuMaskId, outSize); }, expected);
    }
    for (const auto [mapped, length, expected] : {std::tuple{address, size, 0}, std::tuple{address + 8, size, SCE_KERNEL_ERROR_EINVAL}, std::tuple{address, std::uint64_t{0}, SCE_KERNEL_ERROR_EINVAL}}) {
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferUnmap(buffer, mapped, length); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteUnmapCommand(dst, mapped, length, outSize); }, expected);
    }
    for (const auto [from, protect, expected] : {std::tuple{source, protection, 0}, std::tuple{source + 8, protection, SCE_KERNEL_ERROR_EINVAL}, std::tuple{source, badProtection, SCE_KERNEL_ERROR_EINVAL}}) {
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferRemap(buffer, address, from, size, protect); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteRemapCommand(dst, address, from, size, static_cast<std::uint32_t>(protect), outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferRemapWithGpuMaskId(buffer, address, from, size, protect, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteRemapWithGpuMaskIdCommand(dst, address, from, size, static_cast<std::uint32_t>(protect), gpuMaskId, outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMultiMap(buffer, address, from, size, protect); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMultiMapCommand(dst, address, from, size, static_cast<std::uint32_t>(protect), outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMultiMapWithGpuMaskId(buffer, address, from, size, protect, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMultiMapWithGpuMaskIdCommand(dst, address, from, size, static_cast<std::uint32_t>(protect), gpuMaskId, outSize); }, expected);
    }
    for (const auto [protect, masked, expected] : {std::tuple{protection, mask, 0}, std::tuple{badProtection, mask, SCE_KERNEL_ERROR_EINVAL}, std::tuple{protection, badProtection, SCE_KERNEL_ERROR_EINVAL}}) {
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferModifyProtect(buffer, address, size, protect, masked); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteModifyProtectCommand(dst, address, size, static_cast<std::uint32_t>(protect), static_cast<std::uint32_t>(masked), outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferModifyProtectWithGpuMaskId(buffer, address, size, protect, masked, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteModifyProtectWithGpuMaskIdCommand(dst, address, size, static_cast<std::uint32_t>(protect), static_cast<std::uint32_t>(masked), gpuMaskId, outSize); }, expected);
        CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferModifyMtypeProtectWithGpuMaskId(buffer, address, size, type, protect, masked, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteModifyMtypeProtectWithGpuMaskIdCommand(dst, address, size, type, static_cast<std::uint32_t>(protect), static_cast<std::uint32_t>(masked), gpuMaskId, outSize); }, expected);
    }
    std::uint64_t untouched = ~std::uint64_t{0};
    constexpr std::uint64_t wide = std::uint64_t{1} << 32 | 0x33;
    Require(sceKernelWriteMapCommand(nullptr, address, size, type, wide, &untouched) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWriteRemapCommand(nullptr, address, source, size, wide, &untouched) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWriteModifyProtectCommand(nullptr, address, size, protection, wide, &untouched) == SCE_KERNEL_ERROR_EINVAL);
    Require(untouched == ~std::uint64_t{0});
    constexpr std::uint64_t wideType = std::uint64_t{1} << 32 | static_cast<std::uint64_t>(type);
    CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMap(buffer, address, size, type, protection); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapCommand(dst, address, size, wideType, static_cast<std::uint32_t>(protection), outSize); }, 0);
    CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapWithGpuMaskId(buffer, address, size, type, protection, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapWithGpuMaskIdCommand(dst, address, size, wideType, static_cast<std::uint32_t>(protection), gpuMaskId, outSize); }, 0);
    CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapDirect(buffer, address, directOffset, size, type, protection); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapDirectCommand(dst, address, directOffset, size, wideType, static_cast<std::uint32_t>(protection), outSize); }, 0);
    CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferMapDirectWithGpuMaskId(buffer, address, directOffset, size, type, protection, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapDirectWithGpuMaskIdCommand(dst, address, directOffset, size, wideType, static_cast<std::uint32_t>(protection), gpuMaskId, outSize); }, 0);
    CheckAmmWriter([&](Apr::CommandBufferObject* buffer) { return sceAmprAmmCommandBufferModifyMtypeProtectWithGpuMaskId(buffer, address, size, type, protection, mask, gpuMaskId); }, [&](void* dst, std::uint64_t* outSize) { return sceKernelWriteModifyMtypeProtectWithGpuMaskIdCommand(dst, address, size, wideType, static_cast<std::uint32_t>(protection), static_cast<std::uint32_t>(mask), gpuMaskId, outSize); }, 0);
}

void CheckAmmWaitCompletion() {
    constexpr std::uint64_t page = 0x4000;
    constexpr std::int32_t cpuReadWrite = 0x03;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0);
    std::int64_t pool = -1;
    Require(sceAmprAmmGiveDirectMemory(0, static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), 2 * page, page, 1, &pool) == 0);
    const std::uint64_t target = start + 0x400000;
    std::array<std::uint8_t, 64> commands{};
    std::uint64_t bytes = 0;
    Require(sceKernelWriteMapCommand(commands.data(), target, page, 0, cpuReadWrite, &bytes) == 0);
    std::uint32_t id = 0;
    Require(sceAmprAmmSubmitCommandBuffer3(commands.data(), static_cast<std::uint32_t>(bytes), 0, &id) == 0 && id != 0);
    Require(sceKernelWaitCommandBufferCompletion(id) == 0);
    auto* mapped = reinterpret_cast<volatile std::uint8_t*>(target);
    *mapped = 0x5A;
    Require(*mapped == 0x5A);
    Require(sceKernelWaitCommandBufferCompletion(id) == 0);
    Require(sceKernelWaitCommandBufferCompletion(0) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelWaitCommandBufferCompletion(id + 1) == SCE_KERNEL_ERROR_ESRCH && sceAmprAmmWaitCommandBufferCompletion(id + 1) == SCE_KERNEL_ERROR_ESRCH);
}

template<class TCommand, class TWrite>
void CheckRecordedCommand(TWrite write, const TCommand& expected) {
    std::uint64_t measured = ~std::uint64_t{0};
    Require(write(nullptr, &measured) == 0 && measured == sizeof(TCommand));
    std::array<std::uint8_t, 64> written{};
    written.fill(0xCC);
    std::uint64_t reported = ~std::uint64_t{0};
    Require(write(written.data(), &reported) == 0 && reported == sizeof(TCommand));
    Require(std::memcmp(written.data(), &expected, sizeof(TCommand)) == 0 && written[sizeof(TCommand)] == 0xCC);
    written.fill(0xCC);
    Require(write(written.data(), nullptr) == 0 && std::memcmp(written.data(), &expected, sizeof(TCommand)) == 0);
}

template<class TWrite>
void CheckRejectedCommand(TWrite write) {
    std::array<std::uint8_t, 64> written{};
    written.fill(0xCC);
    std::uint64_t reported = ~std::uint64_t{0};
    Require(write(written.data(), &reported) == SCE_KERNEL_ERROR_EINVAL && reported == ~std::uint64_t{0});
    Require(std::all_of(written.begin(), written.end(), [](std::uint8_t byte) { return byte == 0xCC; }));
}

template<class TWrite>
bool CommandThrows(TWrite write) {
    std::array<std::uint8_t, 64> written{};
    std::uint64_t reported = 0;
    try {
        write(written.data(), &reported);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void CheckAmmCommandWriters() {
    using Apr::Opcode;
    constexpr std::uint64_t page = 0x4000;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0);
    const std::uint64_t prt = start + 0x400000;

    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteUnmapToPrtCommand(dst, prt, 2 * page, size); }, Apr::AmmUnmapCommand{{Opcode::AmmUnmapToPrt, sizeof(Apr::AmmUnmapCommand)}, prt, 2 * page});
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, prt, page, 0, 0, 1, size); }, Apr::AmmUnmapCommand{{Opcode::AmmMapAsPrt, sizeof(Apr::AmmUnmapCommand)}, prt, page});
    constexpr std::uint64_t top = std::uint64_t{0} - page;
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteUnmapToPrtCommand(dst, top, page, size); }, Apr::AmmUnmapCommand{{Opcode::AmmUnmapToPrt, sizeof(Apr::AmmUnmapCommand)}, top & 0xFFFFFFFFFFFFull, page});
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, top, page, 0, 0, 1, size); }, Apr::AmmUnmapCommand{{Opcode::AmmMapAsPrt, sizeof(Apr::AmmUnmapCommand)}, top & 0xFFFFFFFFFFFFull, page});
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteUnmapToPrtCommand(dst, top - page, page, size); });
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, top - page, page, 0, 0, 1, size); });
    for (const std::uint64_t wrapped : {std::uint64_t{0} - page, std::uint64_t{0} - 0x800000}) {
        CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteUnmapToPrtCommand(dst, prt, wrapped, size); }, Apr::AmmUnmapCommand{{Opcode::AmmUnmapToPrt, sizeof(Apr::AmmUnmapCommand)}, prt, wrapped & 0x1FFFFFFC000ull});
        CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, prt, wrapped, 0, 0, 1, size); }, Apr::AmmUnmapCommand{{Opcode::AmmMapAsPrt, sizeof(Apr::AmmUnmapCommand)}, prt, wrapped & 0x1FFFFFFC000ull});
    }
    for (const auto [address, size] : {std::pair{prt, std::uint64_t{0}}, std::pair{prt + 8, page}, std::pair{end - page, 2 * page}, std::pair{start - page, page}}) {
        CheckRejectedCommand([&](void* dst, std::uint64_t* outSize) { return sceKernelWriteUnmapToPrtCommand(dst, address, size, outSize); });
        CheckRejectedCommand([&](void* dst, std::uint64_t* outSize) { return sceKernelWriteMapCommand2(dst, address, size, 0, 0, 1, outSize); });
    }
    Require(CommandThrows([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, prt, page, 3, 0, 1, size); }));
    Require(CommandThrows([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, prt, page, 0, 0x03, 1, size); }));
    std::array<std::uint8_t, 64> map{};
    std::array<std::uint8_t, 64> map2{};
    std::uint64_t mapBytes = 0;
    std::uint64_t map2Bytes = 0;
    Require(sceKernelWriteMapCommand(map.data(), prt, page, 0, 0x03, &mapBytes) == 0);
    Require(sceKernelWriteMapCommand2(map2.data(), prt, page, 0, 0x03, 0, &map2Bytes) == 0 && map2Bytes == mapBytes && map2 == map);
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteMapCommand2(dst, prt + 8, page, 0, 0x03, 0, size); });

    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWriteAddressCommand(dst, 0xFFFF123456789AB7ull, 0x1122334455667788ull, size); }, Apr::WriteAddressCommand{{Opcode::WriteAddress, sizeof(Apr::WriteAddressCommand)}, 0x123456789AB0ull, 0x1122334455667788ull, 0, 0});
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWriteCounterCommand(dst, 7, 0xDEADBEEFu, size); }, Apr::WriteCounterCommand{{Opcode::WriteCounter, sizeof(Apr::WriteCounterCommand)}, 7, Apr::CounterAccess::Size4, Apr::CounterOperation::Store, 0, 0xDEADBEEFu});

    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, 0xFFFF000000001000ull, 42, 2, 1, size); }, Apr::WaitCommand{{Opcode::WaitOnAddress, sizeof(Apr::WaitCommand)}, 0x1000, 42, ~std::uint64_t{0}, 0, 2, Apr::CounterAccess::Size8, 0});
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, 0x1000, 42, -1, 0, size); }, Apr::WaitCommand{{Opcode::WaitOnAddress, sizeof(Apr::WaitCommand)}, 0x1000, 42, ~std::uint64_t{0}, 0, 7, Apr::CounterAccess::Size8, 0});
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, 0x1000, 42, 4, 0, size); });
    Require(CommandThrows([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, 0x1004, 42, 2, 0, size); }));
    std::uint64_t unalignedSize = 0;
    Require(sceKernelWriteWaitOnAddressCommand(nullptr, 0x1004, 42, 2, 0, &unalignedSize) == 0 && unalignedSize == sizeof(Apr::WaitCommand));
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnCounterCommand(dst, 9, 100, 3, 1, size); }, Apr::WaitCommand{{Opcode::WaitOnCounter, sizeof(Apr::WaitCommand)}, 0, 100, ~std::uint64_t{0}, 9, 3, Apr::CounterAccess::Size4, 0});
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnCounterCommand(dst, 9, 100, 4, 0, size); });

    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteEventQueueOnCompletionCommand(dst, 0x1234, -2, 0xABCD, size); }, Apr::WriteKernelEventQueueCommand{{Opcode::WriteKernelEventQueue, sizeof(Apr::WriteKernelEventQueueCommand)}, 0x1234, 0xFFFFFFFFFFFFFFFEull, 0xABCD, 0});
    CheckRecordedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteEventQueueOnCompletionCommand(dst, std::uint64_t{1} << 48u, 1, 2, size); }, Apr::WriteKernelEventQueueCommand{{Opcode::WriteKernelEventQueue, sizeof(Apr::WriteKernelEventQueueCommand)}, 0, 1, 2, 0});
    CheckRejectedCommand([&](void* dst, std::uint64_t* size) { return sceKernelWriteEventQueueOnCompletionCommand(dst, (std::uint64_t{1} << 48u) + 1, 1, 2, size); });
}

template<class TCall>
bool CommandFaults(const std::string& name, TCall call) {
    try {
        call();
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).starts_with(name + " called with an input the console module faults on");
    }
    return false;
}

void CheckAmmCommandWriterFaults() {
    constexpr std::uint64_t page = 0x4000;
    constexpr std::uint64_t wide = std::uint64_t{1} << 32 | 0x33;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0);
    const std::uint64_t address = start + 0x400000;
    const std::uint64_t other = address + 0x400000;
    const GuardedPaths guarded;
    void* unwritable = guarded.Unreadable();
    auto* unwritableSize = reinterpret_cast<std::uint64_t*>(guarded.Unreadable());
    const auto check = [&](const std::string& name, auto write) {
        std::array<std::uint8_t, 64> expected{};
        std::array<std::uint8_t, 64> written{};
        expected.fill(0xCC);
        written.fill(0xCC);
        std::uint64_t reported = ~std::uint64_t{0};
        Require(CommandFaults(name, [&] { write(unwritable, &reported); }) && reported == ~std::uint64_t{0});
        Require(CommandFaults(name, [&] { write(nullptr, unwritableSize); }));
        Require(CommandFaults(name, [&] { write(written.data(), unwritableSize); }));
        Require(write(expected.data(), nullptr) == 0 && written == expected);
        Require(write(nullptr, nullptr) == 0);
    };
#define CHECK_WRITER(function, ...) check(#function, [&](void* dst, std::uint64_t* size) { return function(dst, __VA_ARGS__, size); })
    CHECK_WRITER(sceKernelWriteEventQueueOnCompletionCommand, 0x1234, 1, 2);
    CHECK_WRITER(sceKernelWriteMapCommand, address, page, 0, 0x03);
    CHECK_WRITER(sceKernelWriteMapCommand2, address, page, 0, 0x03, 0);
    CHECK_WRITER(sceKernelWriteMapCommand2, address, page, 0, 0, 1);
    CHECK_WRITER(sceKernelWriteMapDirectCommand, address, 0, page, 0, 0x03);
    CHECK_WRITER(sceKernelWriteMapDirectWithGpuMaskIdCommand, address, 0, page, 0, 0x03, 0);
    CHECK_WRITER(sceKernelWriteMapWithGpuMaskIdCommand, address, page, 0, 0x03, 0);
    CHECK_WRITER(sceKernelWriteModifyMtypeProtectWithGpuMaskIdCommand, address, page, 0, 0x03, 0x03, 0);
    CHECK_WRITER(sceKernelWriteModifyProtectCommand, address, page, 0x03, 0x03);
    CHECK_WRITER(sceKernelWriteModifyProtectWithGpuMaskIdCommand, address, page, 0x03, 0x03, 0);
    CHECK_WRITER(sceKernelWriteMultiMapCommand, address, other, page, 0x03);
    CHECK_WRITER(sceKernelWriteMultiMapWithGpuMaskIdCommand, address, other, page, 0x03, 0);
    CHECK_WRITER(sceKernelWriteRemapCommand, address, other, page, 0x03);
    CHECK_WRITER(sceKernelWriteRemapWithGpuMaskIdCommand, address, other, page, 0x03, 0);
    CHECK_WRITER(sceKernelWriteUnmapCommand, address, page);
    CHECK_WRITER(sceKernelWriteUnmapToPrtCommand, address, page);
    CHECK_WRITER(sceKernelWriteWaitOnAddressCommand, address, 42, 2, 0);
    CHECK_WRITER(sceKernelWriteWaitOnCounterCommand, 9, 100, 3, 0);
    CHECK_WRITER(sceKernelWriteWriteAddressCommand, address, 42);
    CHECK_WRITER(sceKernelWriteWriteCounterCommand, 7, 1);
#undef CHECK_WRITER
    Require(sceKernelWriteMapCommand(unwritable, address, page, 3, wide, unwritableSize) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWriteWaitOnCounterCommand(unwritable, 9, 100, 4, 0, unwritableSize) == SCE_KERNEL_ERROR_EINVAL);
}

void CheckAmmWrittenWaitsRun() {
    alignas(8) static std::uint64_t ready = 5;
    alignas(8) static std::uint64_t done = 0;
    std::array<std::uint8_t, 256> commands{};
    std::uint64_t used = 0;
    const auto append = [&](auto write) {
        std::uint64_t bytes = 0;
        Require(write(commands.data() + used, &bytes) == 0);
        used += bytes;
    };
    append([&](void* dst, std::uint64_t* size) { return sceKernelWriteWriteCounterCommand(dst, 3, 9, size); });
    append([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnCounterCommand(dst, 3, 9, 0, 0, size); });
    append([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, reinterpret_cast<std::uint64_t>(&ready), 5, 0, 0, size); });
    append([&](void* dst, std::uint64_t* size) { return sceKernelWriteWaitOnAddressCommand(dst, reinterpret_cast<std::uint64_t>(&ready), 5, -4, 0, size); });
    append([&](void* dst, std::uint64_t* size) { return sceKernelWriteWriteAddressCommand(dst, reinterpret_cast<std::uint64_t>(&done), 0x1234, size); });
    Require(used <= commands.size());
    std::uint32_t id = 0;
    Require(sceAmprAmmSubmitCommandBuffer3(commands.data(), static_cast<std::uint32_t>(used), 0, &id) == 0 && id != 0);
    Require(sceKernelWaitCommandBufferCompletion(id) == 0);
    Require(std::atomic_ref<std::uint64_t>(done).load(std::memory_order_acquire) == 0x1234);
}

template<class TCall>
bool MapperCallThrows(TCall call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void CheckAmmMapperCalls() {
    constexpr std::uint64_t page = 0x4000;
    constexpr std::uint64_t granule = 0x200000;
    constexpr std::int32_t cpuReadWrite = 0x03;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t multimapStart = 0;
    std::uint64_t multimapEnd = 0;
    Require(sceAmprAmmGetVirtualAddressRanges(&start, &end, &multimapStart, &multimapEnd) == 0);

    const std::int64_t memoryEnd = static_cast<std::int64_t>(sceKernelGetDirectMemorySize());
    std::int64_t offset = -1;
    Require(sceKernelGiveDirectMemoryToMapper(0, memoryEnd, 0, granule, 1, &offset) == SCE_KERNEL_ERROR_EINVAL && offset == -1);
    Require(sceKernelGiveDirectMemoryToMapper(0, memoryEnd, page, granule, 1, &offset) == SCE_KERNEL_ERROR_EINVAL && offset == -1);
    Require(sceKernelGiveDirectMemoryToMapper(0, memoryEnd, granule, page, 1, &offset) == SCE_KERNEL_ERROR_EINVAL && offset == -1);
    Require(sceKernelGiveDirectMemoryToMapper(0, memoryEnd, granule, granule, 1, &offset) == 0 && offset >= 0);

    std::array<std::uint64_t, 8> param{};
    param.fill(0xAAAAAAAAAAAAAAAAull);
    Require(sceKernelMapperGetParam(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(Faults("sceKernelMapperGetParam", [] { sceKernelMapperGetParam(reinterpret_cast<std::uint64_t*>(0x10)); }));
    param[0] = 0x39;
    Require(sceKernelMapperGetParam(param.data()) == SCE_KERNEL_ERROR_EINVAL && param[0] == 0x39 && param[1] == 0xAAAAAAAAAAAAAAAAull);
    param[0] = 0x28;
    Require(sceKernelMapperGetParam(param.data()) == 0 && param[0] == 0x38 && param[1] == start && param[2] == end && param[3] == multimapStart && param[4] == multimapEnd
            && param[5] == 0xAAAAAAAAAAAAAAAAull);
    param.fill(0xAAAAAAAAAAAAAAAAull);
    param[0] = 0x10;
    Require(sceKernelMapperGetParam(param.data()) == 0 && param[0] == 0x38 && param[1] == start && param[2] == 0xAAAAAAAAAAAAAAAAull);
    param.fill(0xAAAAAAAAAAAAAAAAull);
    param[0] = 0x30;
    Require(sceKernelMapperGetParam(param.data()) == 0 && param[5] == 0 && param[6] == 0xAAAAAAAAAAAAAAAAull);
    param[0] = 0x38;
    Require(sceKernelMapperGetParam(param.data()) == 0 && param[5] == 0 && param[6] == 0);

    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page, 3, 0) == 0);
    auto* const readOnly = static_cast<std::uint64_t*>(mapped);
    readOnly[0] = 0x38;
    readOnly[1] = 0xAAAAAAAAAAAAAAAAull;
    Require(sceKernelMprotect(mapped, page, 1) == 0);
    *__error_nid_postfix() = 71;
    Require(CommandFaults("sceKernelMapperGetParam", [&] { sceKernelMapperGetParam(readOnly); }));
    Require(Error() == 71 && readOnly[0] == 0x38 && readOnly[1] == 0xAAAAAAAAAAAAAAAAull);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);

    std::array<std::uint8_t, 64> commands{};
    std::uint64_t bytes = 0;
    const std::uint64_t first = start + 0x800000;
    Require(sceKernelWriteMapDirectCommand(commands.data(), first, static_cast<std::uint64_t>(offset), page, 0, cpuReadWrite, &bytes) == 0);
    Require(sceKernelCallIndirectBuffer(0, commands.data(), bytes) == 0);
    const std::uint64_t second = first + page;
    Require(sceKernelWriteMapDirectCommand(commands.data(), second, static_cast<std::uint64_t>(offset) + page, page, 0, cpuReadWrite, &bytes) == 0);
    KernelMapperSubmitResult result{7, 7};
    std::uint32_t id = 0;
    Require(sceKernelCallIndirectBuffer2(1, commands.data(), bytes, &result, &id) == 0 && result.result == 0 && result.errorOffset == 0 && id != 0);
    Require(sceKernelWaitCommandBufferCompletion(id) == 0);
    const std::uint64_t third = second + page;
    Require(sceKernelWriteMapDirectCommand(commands.data(), third, static_cast<std::uint64_t>(offset) + 2 * page, page, 0, cpuReadWrite, &bytes) == 0);
    std::uint32_t thirdId = 0;
    Require(sceKernelCallIndirectBuffer3(2, commands.data(), bytes, &thirdId) == 0 && thirdId > id);
    Require(sceKernelWaitCommandBufferCompletion(thirdId) == 0);
    for (const std::uint64_t mapped : {first, second, third}) {
        auto* byte = reinterpret_cast<volatile std::uint8_t*>(mapped);
        *byte = 0x5A;
        Require(*byte == 0x5A);
    }
    Require(MapperCallThrows([&] { sceKernelCallIndirectBuffer(3, commands.data(), bytes); }));
    Require(MapperCallThrows([&] { sceKernelCallIndirectBuffer3(0, nullptr, bytes, &thirdId); }));
    Require(sceKernelCallIndirectBuffer2(0, commands.data(), bytes, nullptr, nullptr) == 0);
    Require(sceKernelCallIndirectBuffer3(0, commands.data(), bytes, nullptr) == 0);
    Require(sceKernelCallIndirectBuffer2(0, commands.data(), bytes, reinterpret_cast<KernelMapperSubmitResult*>(0x10), &id) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelCallIndirectBuffer2(0, commands.data(), bytes, &result, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelCallIndirectBuffer3(0, commands.data(), bytes, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        auto* watchedPage = reinterpret_cast<void*>(first);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watchedPage, page);
        const auto noop = [](void*, std::uintptr_t, std::uintptr_t) {};
        auto* watchedResult = reinterpret_cast<KernelMapperSubmitResult*>(first);
        auto* watchedId = reinterpret_cast<std::uint32_t*>(first + sizeof(KernelMapperSubmitResult));
        *watchedResult = {7, 7};
        *watchedId = 0;
        Require(GuestWriteWatch::GuestWriteWatchCollectArmed_nid_postfix(first, page, noop, nullptr));
        Require(sceKernelCallIndirectBuffer2(1, commands.data(), bytes, watchedResult, watchedId) == 0 && watchedResult->result == 0 && watchedResult->errorOffset == 0 && *watchedId != 0);
        Require(sceKernelWaitCommandBufferCompletion(*watchedId) == 0);
        Require(GuestWriteWatch::GuestWriteWatchCollectArmed_nid_postfix(first, page, noop, nullptr));
        Require(sceKernelCallIndirectBuffer3(2, commands.data(), bytes, watchedId) == 0 && *watchedId > id);
        Require(sceKernelWaitCommandBufferCompletion(*watchedId) == 0);
        Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watchedPage, page));
    }
}

void CheckAmmWaitConcurrentSubmits() {
    constexpr int submitters = 4;
    constexpr int submissions = 4000;
    std::array<std::uint8_t, 16> empty{};
    std::atomic<std::uint32_t> newest{0};
    std::atomic<int> running{submitters};
    std::atomic<int> rejected{0};
    std::vector<std::thread> threads;
    for (int thread = 0; thread < submitters; ++thread) {
        threads.emplace_back([&] {
            for (int index = 0; index < submissions; ++index) {
                std::uint32_t id = 0;
                if (sceAmprAmmSubmitCommandBuffer3(empty.data(), 0, 0, &id) != 0 || id == 0) ++rejected;
                auto seen = newest.load();
                while (seen < id && !newest.compare_exchange_weak(seen, id)) {}
            }
            --running;
        });
    }
    std::thread waiter([&] {
        while (running.load() != 0) {
            const auto id = newest.load();
            if (id != 0 && (sceKernelWaitCommandBufferCompletion(id) != 0 || sceAmprAmmWaitCommandBufferCompletion(id) != 0)) ++rejected;
        }
    });
    for (auto& thread : threads) thread.join();
    waiter.join();
    Require(rejected.load() == 0);
    Require(sceKernelWaitCommandBufferCompletion(newest.load()) == 0);
}

void CheckPathconf(const std::filesystem::path& root, const std::string& file) {
    const auto directory = root.generic_string();
    for (const auto& path : {file, directory}) {
        Require(pathconf_nid_postfix(path.c_str(), 1) == 32767);
        Require(pathconf_nid_postfix(path.c_str(), 4) == 255);
        Require(pathconf_nid_postfix(path.c_str(), 5) == 1024);
        Require(pathconf_nid_postfix(path.c_str(), 6) == 512);
        Require(pathconf_nid_postfix(path.c_str(), 7) == 1);
        Require(pathconf_nid_postfix(path.c_str(), 8) == 1);
        Require(pathconf_nid_postfix(path.c_str(), 12) == 64);
        *__error_nid_postfix() = 0;
        Require(pathconf_nid_postfix(path.c_str(), 15) == -1 && Error() == 0);
        Require(pathconf_nid_postfix(path.c_str(), 18) == 1024);
        Require(pathconf_nid_postfix(path.c_str(), 54) == 0);
        Require(pathconf_nid_postfix(path.c_str(), 55) == 0);
        for (const int name : {10, 14, 16, 21}) Require(pathconf_nid_postfix(path.c_str(), name) == 65536);
        Require(pathconf_nid_postfix(path.c_str(), 17) == 16384);
        Require(pathconf_nid_postfix(path.c_str(), 60) == 3);
        for (const int name : {59, 63, 64}) Require(pathconf_nid_postfix(path.c_str(), name) == 0);
    }
    for (const int name : {0, 2, 3, 9, 11, 53, 61, 62, 65, -1})
        Require(pathconf_nid_postfix(file.c_str(), name) == -1 && Error() == 22);
    const auto missing = (root / "missing").string();
    Require(pathconf_nid_postfix(missing.c_str(), 4) == -1 && Error() == 2);
    Require(pathconf_nid_postfix(missing.c_str(), 0) == -1 && Error() == 2);
    Require(pathconf_nid_postfix((root / "missing" / "file").string().c_str(), 4) == -1 && Error() == 2);
    Require(pathconf_nid_postfix("", 4) == -1 && Error() == 2);
    Require(pathconf_nid_postfix(nullptr, 4) == -1 && Error() == 14);
    const auto longName = directory + "/" + std::string(256, 'n');
    Require(pathconf_nid_postfix(longName.c_str(), 4) == -1 && Error() == 63);
    Require(pathconf_nid_postfix((directory + "/missing/" + std::string(256, 'n')).c_str(), 4) == -1 && Error() == 2);
    const auto longPath = directory + "/" + std::string(1024, 'p');
    Require(pathconf_nid_postfix(longPath.c_str(), 4) == -1 && Error() == 63);
}

void CheckSettimeofday() {
    constexpr int Fault = 14;
    constexpr int Permission = 1;
    KernelTimezone zone{-1, -1};
    const KernelTimezone west{60, 1};
    const KernelTimeval valid{1000000000, 0};
    Require(settimeofday_nid_postfix(nullptr, nullptr) == 0);
    for (const std::uintptr_t bad : {std::uintptr_t{1}, std::uintptr_t{0x10}}) {
        const auto unreadableTime = reinterpret_cast<const KernelTimeval*>(bad);
        const auto unreadableZone = reinterpret_cast<const KernelTimezone*>(bad);
        Require(settimeofday_nid_postfix(unreadableTime, &west) == -1 && Error() == Fault);
        Require(settimeofday_nid_postfix(unreadableTime, unreadableZone) == -1 && Error() == Fault);
        Require(settimeofday_nid_postfix(nullptr, unreadableZone) == -1 && Error() == Fault);
        Require(settimeofday_nid_postfix(&valid, unreadableZone) == -1 && Error() == Fault);
        for (const KernelTimeval invalid : {KernelTimeval{0, 1000000}, KernelTimeval{0, -1}, KernelTimeval{-1, 0}})
            Require(settimeofday_nid_postfix(&invalid, unreadableZone) == -1 && Error() == Fault);
    }
    for (const KernelTimeval invalid : {KernelTimeval{0, 1000000}, KernelTimeval{0, -1}, KernelTimeval{-1, 0}}) {
        Require(settimeofday_nid_postfix(&invalid, &west) == -1 && Error() == Permission);
        Require(settimeofday_nid_postfix(&invalid, nullptr) == -1 && Error() == 22);
    }
    Require(settimeofday_nid_postfix(&valid, &west) == -1 && Error() == Permission);
    Require(settimeofday_nid_postfix(&valid, nullptr) == -1 && Error() == Permission);
    Require(settimeofday_nid_postfix(nullptr, &west) == -1 && Error() == Permission);
    KernelTimeval now{};
    Require(gettimeofday_nid_postfix(&now, &zone) == 0 && zone.tz_minuteswest == 0 && zone.tz_dsttime == 0 && now.tv_sec > 0 && now.tv_sec != valid.tv_sec);
}

void CheckSceKernelSettimeofday() {
    constexpr int KernelFault = static_cast<int>(0x8002000Eu);
    constexpr int KernelPermission = static_cast<int>(0x80020001u);
    KernelTimezone zone{-1, -1};
    const KernelTimezone west{60, 1};
    const KernelTimeval valid{1000000000, 0};
    Require(sceKernelSettimeofday(nullptr, nullptr) == 0);
    Require(sceKernelSettimeofday(reinterpret_cast<const KernelTimeval*>(1), &west) == KernelFault);
    Require(sceKernelSettimeofday(nullptr, reinterpret_cast<const KernelTimezone*>(1)) == KernelFault);
    for (const KernelTimeval invalid : {KernelTimeval{0, 1000000}, KernelTimeval{0, -1}, KernelTimeval{-1, 0}})
        Require(sceKernelSettimeofday(&invalid, &west) == KernelPermission);
    Require(sceKernelSettimeofday(&valid, &west) == KernelPermission);
    Require(sceKernelSettimeofday(nullptr, &west) == KernelPermission);
    Require(gettimeofday_nid_postfix(nullptr, &zone) == 0 && zone.tz_minuteswest == 0 && zone.tz_dsttime == 0);
}

void DirectoryRenameTests(const std::filesystem::path& parent) {
    const auto fixture = parent / "directory-identity";
    const auto original = fixture / "original";
    const auto moved = fixture / "moved";
    const auto twice = fixture / "twice";
    Require(std::filesystem::create_directory(fixture));
    Require(std::filesystem::create_directory(original));
    { std::ofstream(original / "marker").put('o'); }
    { std::ofstream(original / "old-only").put('a'); }
    const auto readMarker = [](int directory) {
        const int file = openat_nid_postfix(directory, "marker", SCE_KERNEL_O_RDONLY);
        Require(file >= 0);
        char marker = 0;
        Require(sceKernelRead(file, &marker, 1) == 1);
        Require(sceKernelClose(file) == 0);
        return marker;
    };
    const auto names = [](int directory) {
        std::set<std::string> result;
        std::array<char, 4096> buffer{};
        for (;;) {
            const int bytes = sceKernelGetdents(directory, buffer.data(), buffer.size());
            Require(bytes >= 0);
            if (bytes == 0) return result;
            for (int offset = 0; offset < bytes;) {
                std::uint16_t length = 0;
                std::memcpy(&length, buffer.data() + offset + 4, sizeof(length));
                Require(length >= 12 && offset + length <= bytes);
                result.emplace(buffer.data() + offset + 8);
                offset += length;
            }
        }
    };
    const int first = sceKernelOpen(original.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(first >= 0 && readMarker(first) == 'o');
    FileStat before{};
    Require(sceKernelFstat(first, &before) == 0 && (before.st_mode & 0170000) == 0040000);
    const int duplicate = dup_nid_postfix(first);
    const int target = sceKernelOpen((original / "marker").string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(duplicate >= 0 && target >= 0);
    Require(dup2_nid_postfix(first, target) == target);
    Require(sceKernelClose(first) == 0);
    Require(sceKernelRename(original.string().c_str(), moved.string().c_str()) == 0);
    Require(std::filesystem::create_directory(original));
    { std::ofstream(original / "marker").put('r'); }
    { std::ofstream(original / "new-only").put('b'); }
    const char marker = readMarker(duplicate);
    std::fprintf(stderr, "directory marker after rename/replacement: %c, expected o\n", marker);
    Require(marker == 'o' && readMarker(target) == 'o');
    const std::set<std::string> expected{".", "..", "marker", "old-only"};
    Require(names(duplicate) == expected);
    Require(names(target).empty());
    FileStat after{};
    Require(sceKernelFstat(target, &after) == 0 && after.st_dev == before.st_dev && after.st_ino == before.st_ino);
    Require(sceKernelLseek(target, 0, 0) == 0);
    char directoryByte = 0;
    Require(sceKernelRead(target, &directoryByte, 1) == static_cast<int>(0x80020015u));
    Require(sceKernelPread(target, &directoryByte, 1, 0) == static_cast<int>(0x80020015u));
    char previous[4096];
    Require(getcwd_nid_postfix(previous, sizeof(previous)) == previous);
    Require(fchdir_nid_postfix(target) == 0 && readMarker(-100) == 'o');
    Require(chdir_nid_postfix(previous) == 0);
    Require(mkdirat_nid_postfix(target, "created", 0755) == 0);
#ifndef _WIN32
    Require(mkfifoat_nid_postfix(-100, (moved / "pipe").string().c_str(), 0600) == 0 && std::filesystem::is_fifo(moved / "pipe"));
    Require(std::filesystem::remove(moved / "pipe"));
#endif
    Require(std::filesystem::is_directory(moved / "created") && !std::filesystem::exists(original / "created"));
    Require(unlinkat_nid_postfix(duplicate, "created", 0x800) == 0);
    Require(sceKernelRename(moved.string().c_str(), twice.string().c_str()) == 0);
    Require(std::filesystem::create_directory(moved));
    { std::ofstream(moved / "different").put('c'); }
    Require(sceKernelLseek(target, 0, 0) == 0 && names(target) == expected);
    Require(sceKernelClose(duplicate) == 0);
    Require(readMarker(target) == 'o');
    Require(unlinkat_nid_postfix(target, "marker", 0) == 0);
    Require(unlinkat_nid_postfix(target, "old-only", 0) == 0);
    Require(std::filesystem::remove(twice));
    Require(sceKernelFstat(target, &after) == 0 && after.st_dev == before.st_dev && after.st_ino == before.st_ino && (after.st_mode & 0170000) == 0040000);
    Require(sceKernelClose(target) == 0);
    Require(std::filesystem::remove(original / "marker") && std::filesystem::remove(original / "new-only"));
    Require(std::filesystem::remove(moved / "different"));
    Require(std::filesystem::remove(original) && std::filesystem::remove(moved) && std::filesystem::remove(fixture));
    const auto links = parent / "rename-links";
    Require(std::filesystem::create_directory(links));
    { std::ofstream(links / "first").put('l'); }
    std::filesystem::create_hard_link(links / "first", links / "second");
    const int linksDirectory = sceKernelOpen(links.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(linksDirectory >= 0);
    Require(renameat_nid_postfix(linksDirectory, "first", linksDirectory, "second") == 0);
    Require(std::filesystem::exists(links / "first") && std::filesystem::exists(links / "second"));
    Require(sceKernelClose(linksDirectory) == 0);
    Require(std::filesystem::remove(links / "first") && std::filesystem::remove(links / "second") && std::filesystem::remove(links));
#ifndef _WIN32
    if (::geteuid() != 0) {
#ifndef __APPLE__
        const auto nativeSource = parent / "native-rename-source";
        const auto nativeTarget = parent / "native-rename-target";
        Require(std::filesystem::create_directory(nativeSource));
        Require(std::filesystem::create_directory(nativeTarget));
        std::filesystem::permissions(nativeTarget, std::filesystem::perms::none);
        Require(::rename(nativeSource.c_str(), nativeTarget.c_str()) == 0);
        Require(!std::filesystem::exists(nativeSource) && std::filesystem::is_directory(nativeTarget));
#endif
        const auto guestSource = parent / "guest-rename-source";
        const auto guestTarget = parent / "guest-rename-target";
        Require(std::filesystem::create_directory(guestSource));
        Require(std::filesystem::create_directory(guestTarget));
        std::filesystem::permissions(guestTarget, std::filesystem::perms::none);
        const int base = sceKernelOpen(parent.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
        Require(base >= 0);
        Require(renameat_nid_postfix(base, "guest-rename-source", base, "guest-rename-target") == 0);
        Require(!std::filesystem::exists(guestSource) && std::filesystem::is_directory(guestTarget));
        Require(sceKernelClose(base) == 0);
        const auto directSource = parent / "direct-rename-source";
        const auto directTarget = parent / "direct-rename-target";
        Require(std::filesystem::create_directory(directSource));
        const auto directMode = std::filesystem::status(directSource).permissions();
        Require(std::filesystem::create_directory(directTarget));
        std::filesystem::permissions(directTarget, std::filesystem::perms::none);
        Require(rename_nid_postfix(directSource.string().c_str(), directTarget.string().c_str()) == 0);
        Require(!std::filesystem::exists(directSource) && std::filesystem::is_directory(directTarget));
        Require(std::filesystem::status(directTarget).permissions() == directMode);
        const auto lockedSource = parent / "locked-rename-source";
        const auto otherParent = parent / "locked-rename-parent";
        const auto keptTarget = otherParent / "target";
        constexpr auto keptMode = std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec;
        Require(std::filesystem::create_directory(lockedSource));
        Require(std::filesystem::create_directories(keptTarget));
        std::filesystem::permissions(keptTarget, keptMode);
        std::filesystem::permissions(otherParent, keptMode);
        struct stat keptBefore{};
        struct stat keptAfter{};
        Require(::stat(keptTarget.c_str(), &keptBefore) == 0);
        Require(rename_nid_postfix(lockedSource.string().c_str(), keptTarget.string().c_str()) == -1 && Error() == 13);
        Require(::stat(keptTarget.c_str(), &keptAfter) == 0 && keptAfter.st_ino == keptBefore.st_ino && keptAfter.st_mode == keptBefore.st_mode);
        const int lockedBase = sceKernelOpen(parent.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
        Require(lockedBase >= 0);
        Require(renameat_nid_postfix(lockedBase, "locked-rename-source", lockedBase, "locked-rename-parent/target") == -1 && Error() == 13);
        Require(sceKernelClose(lockedBase) == 0);
        Require(::stat(keptTarget.c_str(), &keptAfter) == 0 && keptAfter.st_ino == keptBefore.st_ino && keptAfter.st_mode == keptBefore.st_mode);
        std::filesystem::permissions(otherParent, std::filesystem::perms::owner_all);
        Require(std::filesystem::remove(lockedSource) && std::filesystem::remove(keptTarget) && std::filesystem::remove(otherParent));
    }
#endif
}

static void SceKernelFlock() {
    const auto path = "anyps5-sce-flock-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin";
    const int first = open_nid_postfix(path.c_str(), 0x602, 0644);
    const int second = open_nid_postfix(path.c_str(), 2, 0);
    Require(first >= 0 && second >= 0);
    Require(sceKernelFlock(first, 2 | 4) == 0);
    Require(sceKernelFlock(second, 2 | 4) == static_cast<int>(0x80020023u));
    Require(sceKernelFlock(first, 8) == 0);
    Require(sceKernelFlock(second, 2 | 4) == 0);
    Require(sceKernelFlock(second, 8) == 0);
    Require(sceKernelFlock(-1, 2) == static_cast<int>(0x80020009u));
    Require(close_nid_postfix(second) == 0 && close_nid_postfix(first) == 0);
    std::filesystem::remove(path);
}

static void CheckKqueueFromEqueue() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "kqueue from equeue") == 0);
    int kq = -1;
    Require(sceKernelGetKqueueFromEqueue(eq, &kq) == 0 && kq == static_cast<int>(static_cast<std::uint32_t>(eq)));
    const KernelEvent change{9, -11, 0x0001, 0, 0, nullptr};
    Require(kevent_nid_postfix(kq, &change, 1, nullptr, 0, nullptr) == 0);
    Require(sceKernelGetKqueueFromEqueue(eq, nullptr) == static_cast<int>(0x80020016));
    bool unwritableFaulted = false;
    try { sceKernelGetKqueueFromEqueue(eq, reinterpret_cast<int*>(0x10)); } catch (const std::runtime_error& error) { unwritableFaulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr; }
    Require(unwritableFaulted);
    Require(sceKernelDeleteEqueue(eq) == 0);
}

static void CheckProcessQueries() {
    KernelTitleWorkaround workaround{1, 0, {(1ull << 3) | (1ull << 0x39) | (1ull << 63), (1ull << 0) | (1ull << 56) | (1ull << 0x3F)}};
    for (auto query : {sceKernelTitleWorkaroundIsEnabled, sceKernelTitleWorkdaroundIsEnabled}) {
        std::int32_t enabled = -1;
        Require(query(nullptr, 3, &enabled) == static_cast<int>(0x8002000E));
        Require(query(&workaround, 3, nullptr) == static_cast<int>(0x8002000E));
        Require(query(reinterpret_cast<const KernelTitleWorkaround*>(0x10), 3, &enabled) == static_cast<int>(0x8002000E));
        Require(query(&workaround, 3, reinterpret_cast<std::int32_t*>(0x10)) == static_cast<int>(0x8002000E));
        Require(query(nullptr, 0x80, &enabled) == static_cast<int>(0x8002000E));
        Require(query(&workaround, 0x80, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        Require(query(&workaround, -1, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        Require(query(&workaround, 3, &enabled) == 0 && enabled == 1);
        Require(query(&workaround, 4, &enabled) == 0 && enabled == 0);
        Require(query(&workaround, 0x39, &enabled) == 0 && enabled == 1);
        Require(query(&workaround, 0x3A, &enabled) == 0 && enabled == 0);
        Require(query(&workaround, 63, &enabled) == 0 && enabled == 1);
        Require(query(&workaround, 64, &enabled) == 0 && enabled == 1);
        Require(query(&workaround, 65, &enabled) == 0 && enabled == 0);
        Require(query(&workaround, 0x77, &enabled) == 0 && enabled == 0);
        Require(query(&workaround, 0x78, &enabled) == 0 && enabled == 1);
        for (const std::int32_t refused : {0x79, 0x7E, 0x7F}) {
            enabled = -1;
            Require(query(&workaround, refused, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        }
    }
    for (const std::uint64_t selector : {std::uint64_t{0}, std::uint64_t{0x28}}) {
        std::int32_t enabled = -1;
        Require(sceKernelTitleWorkaroundIsEnabled2(nullptr, selector, 3, &enabled) == static_cast<int>(0x8002000E) && enabled == -1);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 3, nullptr) == static_cast<int>(0x8002000E));
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 0x80, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 0xFFFFFFFFu, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 3, &enabled) == 0 && enabled == 1);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 4, &enabled) == 0 && enabled == 0);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 64, &enabled) == 0 && enabled == 1);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 0x77, &enabled) == 0 && enabled == 0);
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 0x78, &enabled) == 0 && enabled == 1);
        for (const std::uint32_t refused : {0x79u, 0x7Eu, 0x7Fu}) {
            enabled = -1;
            Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, refused, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        }
    }
    for (const std::uint64_t selector : {std::uint64_t{0x29}, std::uint64_t{0x2A}, ~std::uint64_t{0}}) {
        std::int32_t enabled = -1;
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 3, &enabled) == static_cast<int>(0x80020016) && enabled == -1);
        Require(sceKernelTitleWorkaroundIsEnabled2(nullptr, selector, 3, &enabled) == static_cast<int>(0x8002000E));
        Require(sceKernelTitleWorkaroundIsEnabled2(&workaround, selector, 3, nullptr) == static_cast<int>(0x8002000E));
    }
    Require(sceKernelGetProcessType(getpid_nid_postfix()) == 0);
    Require(sceKernelGetProcessType(-1) == 0);
    Require(sceKernelGetProcessType(0) == static_cast<int>(0x80020002));
    Require(sceKernelGetProcessType(1) == static_cast<int>(0x80020002));
    Require(sceKernelGetProcessType(getpid_nid_postfix() + 1) == static_cast<int>(0x80020003));
}

template <typename F>
void CheckDescriptorPathconf(F fn, int descriptor) {
    Require(fn(descriptor, 1) == 32767);
    Require(fn(descriptor, 4) == 255);
    Require(fn(descriptor, 5) == 1024);
    Require(fn(descriptor, 6) == 512);
    Require(fn(descriptor, 7) == 1);
    Require(fn(descriptor, 8) == 1);
    Require(fn(descriptor, 12) == 64);
    *__error_nid_postfix() = 0;
    Require(fn(descriptor, 15) == -1 && Error() == 0);
    Require(fn(descriptor, 18) == 1024);
    Require(fn(descriptor, 54) == 0);
    Require(fn(descriptor, 55) == 0);
    for (const int name : {10, 14, 16, 21}) Require(fn(descriptor, name) == 65536);
    Require(fn(descriptor, 17) == 16384);
    Require(fn(descriptor, 60) == 3);
    for (const int name : {59, 63, 64}) Require(fn(descriptor, name) == 0);
    for (const int name : {0, 2, 3, 9, 11, 61, 62, 65, -1})
        Require(fn(descriptor, name) == -1 && Error() == 22);
    Require(fn(descriptor, 53) == 200112);
    Require(fn(-1, 4) == -1 && Error() == 9);
    Require(fn(descriptor + 1000, 4) == -1 && Error() == 9);
}

template <typename F>
void CheckPipeBufferPathconf(F fn, int descriptor) {
    Require(fn(descriptor, 6) == 512);
    Require(fn(descriptor, 53) == 200112);
    for (const int name : {0, 1, 4, 5, 7, 8, 12, 18, 54, 55, 61, -1})
        Require(fn(descriptor, name) == -1 && Error() == 22);
}

template <typename F>
void CheckPipePathconf(F fn) {
    int ends[2]{-1, -1};
    Require(pipe_nid_postfix(ends) == 0);
    for (const int end : ends) CheckPipeBufferPathconf(fn, end);
    Require(close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0);
}

template <typename F>
void CheckSocketPathconf(F fn) {
    for (const int type : {1, 2}) {
        const int descriptor = socket_nid_postfix(2, type, 0);
        Require(descriptor >= 0);
        CheckPipeBufferPathconf(fn, descriptor);
        Require(close_nid_postfix(descriptor) == 0);
        const int net = sceNetSocket("pathconf", 2, type, 0);
        Require(net >= 0);
        CheckPipeBufferPathconf(fn, net);
        Require(sceNetSocketClose(net) == 0);
    }
}

int Kenv(int what, const char* name, const char* value, int len) {
    return kenv_nid_postfix(what, name, const_cast<char*>(value), len);
}

void CheckKernelEnvironment() {
    constexpr int get = 0, set = 1, unset = 2, dump = 3;
    char buffer[300];
    std::memset(buffer, 0x5a, sizeof(buffer));
    const std::string longName(129, 'n');
    const std::string longestName(128, 'n');
    const std::string longValue(1000, 'v');
    Require(Kenv(dump, nullptr, nullptr, 0) == 0);
    Require(Kenv(dump, nullptr, buffer, sizeof(buffer)) == 0 && buffer[0] == 0x5a);
    Require(Kenv(dump, nullptr, reinterpret_cast<char*>(0x10), sizeof(buffer)) == 0);
    Require(Kenv(dump, reinterpret_cast<const char*>(0x10), buffer, -1) == 0);
    Require(Kenv(get, "anyps5.alpha", buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(Kenv(get, longestName.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(Kenv(get, longName.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 63);
    GuardedPaths guards;
    char* const unterminated = guards.Unreadable() - longName.size();
    std::memcpy(unterminated, longName.data(), longName.size());
    Require(Kenv(get, unterminated, buffer, sizeof(buffer)) == -1 && Error() == 63);
    Require(Kenv(get, unterminated + 1, buffer, sizeof(buffer)) == -1 && Error() == 14);
    Require(Kenv(get, nullptr, buffer, sizeof(buffer)) == -1 && Error() == 14);
    Require(Kenv(get, reinterpret_cast<const char*>(0x10), buffer, sizeof(buffer)) == -1 && Error() == 14);
    Require(Kenv(4, "anyps5.alpha", buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(Kenv(-1, "anyps5.alpha", buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(Kenv(4, nullptr, buffer, sizeof(buffer)) == -1 && Error() == 14);
    for (const int what : {set, unset}) {
        Require(Kenv(what, "anyps5.alpha", "one", 4) == -1 && Error() == 1);
        Require(Kenv(what, "anyps5.alpha", "one", 0) == -1 && Error() == 1);
        Require(Kenv(what, "anyps5.alpha", "one", -1) == -1 && Error() == 1);
        Require(Kenv(what, "anyps5.alpha", longValue.c_str(), 1000) == -1 && Error() == 1);
        Require(Kenv(what, "anyps5.alpha", nullptr, 4) == -1 && Error() == 1);
        Require(Kenv(what, "anyps5.alpha", reinterpret_cast<const char*>(0x10), 4) == -1 && Error() == 1);
        Require(Kenv(what, nullptr, "one", 4) == -1 && Error() == 1);
        Require(Kenv(what, reinterpret_cast<const char*>(0x10), "one", 4) == -1 && Error() == 1);
        Require(Kenv(what, longName.c_str(), "one", 4) == -1 && Error() == 1);
        Require(Kenv(what, "", "one", 4) == -1 && Error() == 1);
    }
    Require(Kenv(get, "anyps5.alpha", buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(Kenv(dump, nullptr, nullptr, 0) == 0);
}

template <typename F>
void CheckUnsupportedPathconf(F fn, int descriptor) {
    Require(fn(descriptor, 53) == 200112);
    for (const int name : {0, 1, 4, 5, 6, 7, 8, 12, 18, 54, 55, 61, -1})
        Require(fn(descriptor, name) == -1 && Error() == 45);
}

void CheckRawGetcwdErrors() {
    std::array<char, 4096> previous{};
    Require(getcwd_nid_postfix(previous.data(), previous.size()) == previous.data());
    const std::string directory = "anyps5-getcwd-errors-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(mkdirat_nid_postfix(-100, directory.c_str(), 0755) == 0);
    Require(chdir_nid_postfix(directory.c_str()) == 0);
    std::array<char, 4096> expected{};
    Require(getcwd_nid_postfix(expected.data(), expected.size()) == expected.data());
    const std::size_t length = std::strlen(expected.data());
    Require(length >= 2);

    std::array<char, 4096> buffer;
    buffer.fill('#');
    Require(__getcwd_nid_postfix(buffer.data(), length) == -1 && Error() == 12);
    Require(buffer[0] == '#');
    Require(__getcwd_nid_postfix(buffer.data(), length + 1) == 0);
    Require(std::strcmp(buffer.data(), expected.data()) == 0);

    Require(__getcwd_nid_postfix(nullptr, 0) == -1 && Error() == 22);
    Require(__getcwd_nid_postfix(nullptr, 1) == -1 && Error() == 22);
    Require(__getcwd_nid_postfix(buffer.data(), (std::size_t{1} << 32) + 1) == -1 && Error() == 22);

    GuardedPaths guards;
    Require(__getcwd_nid_postfix(guards.Unreadable(), buffer.size()) == -1 && Error() == 14);
    Require(__getcwd_nid_postfix(guards.Crossing(), buffer.size()) == -1 && Error() == 14);

    Require(chdir_nid_postfix(previous.data()) == 0);
    Require(unlinkat_nid_postfix(-100, directory.c_str(), 0x800) == 0);
}

void CheckRawGetcwdPathLimit() {
    std::array<char, 4096> previous{};
    Require(getcwd_nid_postfix(previous.data(), previous.size()) == previous.data());
    const std::string root = "anyps5-getcwd-limit-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Require(mkdirat_nid_postfix(-100, root.c_str(), 0755) == 0);
    Require(chdir_nid_postfix(root.c_str()) == 0);
    std::array<char, 4096> current{};
    Require(getcwd_nid_postfix(current.data(), current.size()) == current.data());
    std::size_t length = std::strlen(current.data());
    const std::string component(200, 'd');
    std::size_t depth = 0;
    while (1024 - length > 256) {
        Require(mkdirat_nid_postfix(-100, component.c_str(), 0755) == 0);
        Require(chdir_nid_postfix(component.c_str()) == 0);
        length += component.size() + 1;
        ++depth;
    }

    Require(getcwd_nid_postfix(current.data(), current.size()) == current.data());
    std::string climb;
    for (std::size_t level = 0; level < depth + 4; ++level) climb += "../";
    const std::string inside = std::string(current.data() + 1) + "/" + std::string(1023 - climb.size() - length, 'e');
    std::error_code hostError;
    const auto host = NativeVerbatimPath_nid_no_patch(inside, hostError);
    Require(!hostError);
    Require(mkdirat_nid_postfix(-100, (climb + inside).c_str(), 0755) == 0);
    Require(std::filesystem::is_directory(host));
    Require(unlinkat_nid_postfix(-100, ("/../../" + inside).c_str(), 0x800) == 0);
    Require(!std::filesystem::exists(host));

    std::array<char, 4096> buffer;
    for (const std::size_t target : {std::size_t{1023}, std::size_t{1024}}) {
        const std::string leaf(target - length - 1, target == 1023 ? 'a' : 'b');
        Require(mkdirat_nid_postfix(-100, leaf.c_str(), 0755) == 0);
        Require(chdir_nid_postfix(leaf.c_str()) == 0);
        Require(getcwd_nid_postfix(current.data(), current.size()) == current.data());
        Require(std::strlen(current.data()) == target);
        buffer.fill('#');
        if (target == 1023) {
            Require(__getcwd_nid_postfix(buffer.data(), buffer.size()) == 0);
            Require(std::strcmp(buffer.data(), current.data()) == 0 && buffer[1024] == '#');
        } else {
            Require(__getcwd_nid_postfix(buffer.data(), buffer.size()) == -1 && Error() == 12);
            Require(std::all_of(buffer.begin(), buffer.end(), [](char c) { return c == '#'; }));
            Require(__getcwd_nid_postfix(nullptr, buffer.size()) == -1 && Error() == 12);
        }
        Require(chdir_nid_postfix("..") == 0);
        Require(unlinkat_nid_postfix(-100, leaf.c_str(), 0x800) == 0);
    }
    for (; depth > 0; --depth) {
        Require(chdir_nid_postfix("..") == 0);
        Require(unlinkat_nid_postfix(-100, component.c_str(), 0x800) == 0);
    }
    Require(chdir_nid_postfix(previous.data()) == 0);
    Require(unlinkat_nid_postfix(-100, root.c_str(), 0x800) == 0);
}

void CheckRawGetcwd() {
    std::array<char, 4096> expected{};
    Require(getcwd_nid_postfix(expected.data(), expected.size()) == expected.data());
    std::array<char, 4096> buffer;
    buffer.fill('#');
    Require(__getcwd_nid_postfix(buffer.data(), buffer.size()) == 0);
    Require(std::strcmp(buffer.data(), expected.data()) == 0);
    Require(buffer[std::strlen(expected.data()) + 1] == '#');

    std::array<char, 1> shortBuffer{'#'};
    Require(__getcwd_nid_postfix(shortBuffer.data(), shortBuffer.size()) == -1 && Error() == 22);
    Require(shortBuffer[0] == '#');
    Require(__getcwd_nid_postfix(buffer.data(), 0) == -1 && Error() == 22);
    Require(__getcwd_nid_postfix(nullptr, buffer.size()) == -1 && Error() == 14);
}

static void CheckGetfsstat() {
    constexpr std::int64_t Size = sizeof(KernelStatfs);
    constexpr int MntWait = 1;
    constexpr int MntNowait = 2;
    KernelStatfs slots[2];
    auto Fill = [&] { std::memset(slots, 0x5a, sizeof(slots)); };
    auto Untouched = [&](int index) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(&slots[index]);
        for (std::size_t i = 0; i < sizeof(KernelStatfs); ++i) if (bytes[i] != 0x5a) return false;
        return true;
    };
    for (const int mode : {0, 3, -1, 4}) {
        Fill();
        Require(getfsstat_nid_postfix(slots, Size, mode) == -1 && Error() == 22 && Untouched(0));
    }
    Require(getfsstat_nid_postfix(slots, -1, MntWait) == -1 && Error() == 22);
    Require(getfsstat_nid_postfix(nullptr, -Size, MntNowait) == -1 && Error() == 22);
    Fill();
    Require(getfsstat_nid_postfix(slots, 0, MntWait) == 1 && Untouched(0));
    Require(getfsstat_nid_postfix(nullptr, 0, MntNowait) == 1);
    Require(getfsstat_nid_postfix(slots, Size - 1, MntWait) == 0 && Untouched(0));
    Require(getfsstat_nid_postfix(slots, 1, MntNowait) == 0 && Untouched(0));
    Require(getfsstat_nid_postfix(nullptr, Size - 1, MntWait) == 1);
    Require(getfsstat_nid_postfix(nullptr, Size, MntWait) == 1);
    Require(getfsstat_nid_postfix(nullptr, INT64_C(0x100000000) + Size, MntNowait) == 1);
    Require(getfsstat_nid_postfix(nullptr, INT64_C(-0x100000000) + Size, MntNowait) == -1 && Error() == 22);
    Require(getfsstat_nid_postfix(reinterpret_cast<KernelStatfs*>(0x10), Size, MntNowait) == -1 && Error() == 14);
    for (const int mode : {MntWait, MntNowait}) {
        Fill();
        Require(getfsstat_nid_postfix(slots, 2 * Size, mode) == 1);
        Require(Untouched(1));
        Require(slots[0].f_version == 0x20030518 && slots[0].f_bsize != 0 && slots[0].f_blocks != 0 && slots[0].f_namemax >= 255);
        const int top = open_nid_postfix("/", 0, 0);
        Require(top >= 0);
        KernelStatfs expected{};
        Require(_fstatfs_nid_postfix(top, &expected) == 0);
        Require(close_nid_postfix(top) == 0);
        Require(slots[0].f_bsize == expected.f_bsize && slots[0].f_blocks == expected.f_blocks && slots[0].f_flags == expected.f_flags);
    }
}

#ifdef _WIN32
static void LongDirectoryAtCalls(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> levels{root / "long-at"};
    for (int level = 0; level < 5; ++level) levels.push_back(levels.back() / std::string(60, 'd'));
    longTree = levels;
    for (const char* name : {"file.txt", "moved.txt", "made"}) longTree.push_back(levels.back() / name);
    const auto verbatim = [](const std::filesystem::path& path) { return LR"(\\?\)" + std::filesystem::absolute(path).wstring(); };
    for (const auto& level : levels) Require(::CreateDirectoryW(verbatim(level).c_str(), nullptr) != FALSE);
    const auto& path = levels.back();
    Require(std::filesystem::absolute(path).native().size() > MAX_PATH);
    const auto exists = [&](const char* name) { return ::GetFileAttributesW(verbatim(path / name).c_str()) != INVALID_FILE_ATTRIBUTES; };
    const HANDLE file = ::CreateFileW(verbatim(path / "file.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    Require(file != INVALID_HANDLE_VALUE && ::CloseHandle(file) != FALSE);
    const int directory = sceKernelOpen(path.generic_string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    Require(mkdirat_nid_postfix(directory, "made", 0755) == 0 && exists("made"));
    Require(mkdirat_nid_postfix(directory, "made", 0755) == -1 && Error() == 17);
    char link[16];
    Require(readlinkat_nid_postfix(directory, "file.txt", link, sizeof(link)) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(directory, "missing", link, sizeof(link)) == -1 && Error() == 2);
    Require(renameat_nid_postfix(directory, "file.txt", directory, "moved.txt") == 0 && !exists("file.txt") && exists("moved.txt"));
    Require(renameat_nid_postfix(directory, "missing", directory, "other.txt") == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(directory, "moved.txt", 0) == 0 && !exists("moved.txt"));
    Require(unlinkat_nid_postfix(directory, "missing", 0) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(directory, "made", 0x800) == 0 && !exists("made"));
    Require(sceKernelClose(directory) == 0);
    for (auto level = levels.rbegin(); level != levels.rend(); ++level) Require(::RemoveDirectoryW(verbatim(*level).c_str()) != FALSE);
    longTree.clear();
}

static void LongDirectoryFchdir(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> levels{root / "long"};
    for (int level = 0; level < 5; ++level) levels.push_back(levels.back() / std::string(60, 'd'));
    longTree = levels;
    const auto verbatim = [](const std::filesystem::path& path) { return LR"(\\?\)" + std::filesystem::absolute(path).wstring(); };
    for (const auto& level : levels) Require(::CreateDirectoryW(verbatim(level).c_str(), nullptr) != FALSE);
    const auto& path = levels.back();
    Require(std::filesystem::absolute(path).native().size() > MAX_PATH);
    const int directory = sceKernelOpen(path.generic_string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    char previous[4096];
    Require(getcwd_nid_postfix(previous, sizeof(previous)) == previous);
    const std::string expected = (std::strcmp(previous, "/") == 0 ? std::string() : std::string(previous)) + "/" + path.generic_string();
    Require(fchdir_nid_postfix(directory) == 0);
    char current[4096];
    Require(getcwd_nid_postfix(current, sizeof(current)) == current && expected == current);
    Require(chdir_nid_postfix(previous) == 0);
    Require(sceKernelClose(directory) == 0);
    for (auto level = levels.rbegin(); level != levels.rend(); ++level) Require(::RemoveDirectoryW(verbatim(*level).c_str()) != FALSE);
    longTree.clear();
}
#else
static void CheckUnreadableEmptyRmdir(const std::filesystem::path& root) {
    if (::geteuid() == 0) return;
    const auto native = root / "native-unreadable-empty";
    Require(std::filesystem::create_directory(native));
    std::filesystem::permissions(native, std::filesystem::perms::none);
    Require(::rmdir(native.c_str()) == 0);
    const auto direct = root / "direct-unreadable-empty";
    Require(std::filesystem::create_directory(direct));
    std::filesystem::permissions(direct, std::filesystem::perms::none);
    Require(rmdir_nid_postfix(direct.string().c_str()) == 0);
    Require(!std::filesystem::exists(direct));
    const auto guest = root / "guest-unreadable-empty";
    Require(std::filesystem::create_directory(guest));
    std::filesystem::permissions(guest, std::filesystem::perms::none);
    const int base = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(base >= 0);
    Require(unlinkat_nid_postfix(base, "guest-unreadable-empty", 0x800) == 0);
    Require(!std::filesystem::exists(guest));
    Require(sceKernelClose(base) == 0);
}
#endif

void CheckDirectoryDescriptorRootClamp() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree("anyps5-dirfd-clamp-" + stamp);
    const std::filesystem::path outside("anyps5-dirfd-outside-" + stamp);
    Require(std::filesystem::create_directories(tree / "inner"));
    {
        std::ofstream out(tree / "inside.txt");
        out << "INSIDE";
    }
    const std::filesystem::path outsideDirectory = std::filesystem::path("..") / outside;
    Require(std::filesystem::create_directory(outsideDirectory));
    WriteHostSentinel(outsideDirectory / "outside.txt");
    const std::string escape = std::filesystem::absolute(outsideDirectory / "outside.txt").lexically_relative(std::filesystem::absolute(tree / "inner")).generic_string();
    Require(!escape.empty() && escape.rfind("..", 0) == 0);
    const int directory = sceKernelOpen((tree / "inner").string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, escape.c_str(), &status, 0) == -1 && Error() == 2);
    Require(openat_nid_postfix(directory, escape.c_str(), SCE_KERNEL_O_RDONLY) == -1 && Error() == 2);
    const int inside = openat_nid_postfix(directory, "../inside.txt", SCE_KERNEL_O_RDONLY);
    char text[6]{};
    Require(inside >= 0 && sceKernelRead(inside, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "INSIDE", sizeof(text)) == 0);
    Require(sceKernelClose(inside) == 0);
    const int parent = openat_nid_postfix(directory, "..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY);
    Require(parent >= 0);
    Require(sceKernelClose(parent) == 0);
    const std::string clamped = "../../../" + tree.generic_string() + "/inside.txt";
    const int reclamped = openat_nid_postfix(directory, clamped.c_str(), SCE_KERNEL_O_RDONLY);
    Require(reclamped >= 0);
    Require(sceKernelClose(reclamped) == 0);
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove_all(outsideDirectory) != 0);
    Require(std::filesystem::remove_all(tree) != 0);
}

void CheckDirectoryDescriptorApp0Alias() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path app0 = "anyps5-dirfd-app0-" + stamp;
    const std::filesystem::path secret = std::filesystem::path("..") / ("anyps5-dirfd-app0-secret-" + stamp + ".txt");
    Require(std::filesystem::create_directories(app0 / "inner"));
    {
        std::ofstream out(app0 / "marker.txt");
        out << "MARKER";
    }
    WriteHostSentinel(secret);
    const std::string mount = "/mnt/sandbox/ANYPS5DIRFD" + stamp + "_000/app0";
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(app0).string().c_str());
    const int directory = sceKernelOpen(app0.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    *__error_nid_postfix() = 0;
    const int parent = openat_nid_postfix(directory, "..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY);
    Require(parent >= 0);
    const std::string marker = app0.generic_string() + "/marker.txt";
    const int opened = openat_nid_postfix(parent, marker.c_str(), SCE_KERNEL_O_RDONLY);
    char text[6]{};
    Require(opened >= 0 && sceKernelRead(opened, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "MARKER", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(parent, marker.c_str(), &status, 0) == 0 && status.st_size == 6);
    Require(sceKernelClose(parent) == 0);
    Require(fstatat_nid_postfix(directory, "..", &status, 0) == 0 && (status.st_mode & 0170000) == 0040000);
    const std::string viaParent = "../" + marker;
    const int reached = openat_nid_postfix(directory, viaParent.c_str(), SCE_KERNEL_O_RDONLY);
    Require(reached >= 0 && sceKernelClose(reached) == 0);
    const std::string escape = "../../" + secret.filename().generic_string();
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, escape.c_str(), SCE_KERNEL_O_RDONLY) == -1);
    Require(Error() == 2);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove(secret));
    Require(std::filesystem::remove_all(app0) != 0);
}

void CheckDirectoryDescriptorTrailingAlias() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path aliasDirectory = std::filesystem::path("..") / ("anyps5-dirfd-alias-" + stamp);
    const std::filesystem::path secret = std::filesystem::path("..") / ("anyps5-dirfd-alias-secret-" + stamp + ".txt");
    Require(std::filesystem::create_directories(aliasDirectory / "inner"));
    {
        std::ofstream out(aliasDirectory / "legit.txt");
        out << "LEGIT";
    }
    WriteHostSentinel(secret);
    const std::string mount = "/anyps5-dirfd-mount-" + stamp;
    const std::string trailingRoot = std::filesystem::canonical(aliasDirectory).generic_string() + "/";
    AddPathAlias_nid_no_patch(mount.c_str(), trailingRoot.c_str());
    const int directory = sceKernelOpen((mount + "/inner").c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int legit = openat_nid_postfix(directory, "../legit.txt", SCE_KERNEL_O_RDONLY);
    char text[5]{};
    Require(legit >= 0 && sceKernelRead(legit, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "LEGIT", sizeof(text)) == 0);
    Require(sceKernelClose(legit) == 0);
    const std::string escape = "../../" + secret.filename().generic_string();
    FileStat status{};
    *__error_nid_postfix() = 0;
    const int escaped = openat_nid_postfix(directory, escape.c_str(), SCE_KERNEL_O_RDONLY);
    Require(escaped == -1);
    Require(Error() == 2);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, escape.c_str(), &status, 0) == -1 && Error() == 2);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove(secret));
    Require(std::filesystem::remove_all(aliasDirectory) != 0);
}

#ifndef _WIN32
void CheckDirectoryDescriptorSymlinkParent() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = "anyps5-dirfd-symlink-" + stamp;
    const std::filesystem::path secret = std::filesystem::path("..") / ("anyps5-dirfd-symlink-secret-" + stamp + ".txt");
    Require(std::filesystem::create_directories(tree / "sub" / "deep"));
    {
        std::ofstream out(tree / "file");
        out << "TOPTOP";
    }
    {
        std::ofstream out(tree / "sub" / "file");
        out << "SUB";
    }
    WriteHostSentinel(secret);
    Require(symlink_nid_postfix("sub/deep", (tree / "link").string().c_str()) == 0);
    const int directory = sceKernelOpen(tree.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    *__error_nid_postfix() = 0;
    const int opened = openat_nid_postfix(directory, "link/../file", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[3]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "SUB", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "link/../file", &status, 0) == 0);
    Require(status.st_size == 3);
    const int physicalParent = openat_nid_postfix(directory, "link/..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY);
    Require(physicalParent >= 0);
    Require(fstatat_nid_postfix(physicalParent, "file", &status, 0) == 0);
    Require(status.st_size == 3);
    Require(sceKernelClose(physicalParent) == 0);
    const std::string clamped = "link/../../../../" + secret.filename().generic_string();
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, clamped.c_str(), SCE_KERNEL_O_RDONLY) == -1);
    Require(Error() == 2);
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove(secret));
    Require(std::filesystem::remove_all(tree) != 0);
}
#endif

void CheckDirectoryDescriptorResolveErrors() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = "anyps5-dirfd-errors-" + stamp;
    Require(std::filesystem::create_directory(tree));
    const int directory = sceKernelOpen(tree.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    FileStat status{};
#ifndef _WIN32
    Require(symlink_nid_postfix("loop-b", (tree / "loop-a").string().c_str()) == 0);
    Require(symlink_nid_postfix("loop-a", (tree / "loop-b").string().c_str()) == 0);
    Require(openat_nid_postfix(directory, "loop-a/..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY) == -1 && Error() == 62);
    Require(fstatat_nid_postfix(directory, "loop-a/..", &status, 0) == -1 && Error() == 62);
#endif
    const std::string longName(256, 'a');
    Require(openat_nid_postfix(directory, longName.c_str(), SCE_KERNEL_O_RDONLY) == -1 && Error() == 63);
    Require(fstatat_nid_postfix(directory, longName.c_str(), &status, 0) == -1 && Error() == 63);
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove_all(tree) != 0);
}

#ifndef _WIN32
void CheckDirectoryDescriptorColdArchive() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree("anyps5-dirfd-cold-" + stamp);
    Require(std::filesystem::create_directory(tree));
    const auto directory = std::filesystem::canonical(tree);
    const int native = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY);
    Require(native >= 0);
    std::atomic<int> outcome{-1};
    std::atomic<bool> done{false};
    std::thread worker([&] {
        const int parent = openat_nid_postfix(native, "absent/..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY);
        outcome.store(parent == -1 && Error() == 2 ? 0 : 1);
        done.store(true);
    });
    for (int attempt = 0; attempt < 200 && !done.load(std::memory_order_acquire); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    if (!done.load(std::memory_order_acquire)) {
        std::fprintf(stderr, "Kernel sys check failed: descriptor-relative resolution did not complete on a cold archive\n");
        std::_Exit(1);
    }
    worker.join();
    Require(outcome.load(std::memory_order_acquire) == 0);
    Require(::close(native) == 0);
    Require(std::filesystem::remove(directory));
}
#endif

void CheckDirectoryDescriptorShadowedRoot() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path own("anyps5-dirfd-shadow-" + stamp);
    const std::filesystem::path aliased = std::filesystem::path("..") / ("anyps5-dirfd-shadow-alias-" + stamp);
    Require(std::filesystem::create_directories(own / "inner"));
    Require(std::filesystem::create_directories(aliased / "inner"));
    {
        std::ofstream out(own / "marker.txt");
        out << "OWNER";
    }
    {
        std::ofstream out(own / "inner" / "marker.txt");
        out << "OWNER";
    }
    {
        std::ofstream out(aliased / "inner" / "marker.txt");
        out << "OTHER";
    }
    const int directory = sceKernelOpen((own / "inner").string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const std::string mount = "/" + own.generic_string();
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(aliased).string().c_str());
    const int inner = openat_nid_postfix(directory, "marker.txt", SCE_KERNEL_O_RDONLY);
    Require(inner >= 0);
    char text[5]{};
    Require(sceKernelRead(inner, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "OWNER", sizeof(text)) == 0);
    Require(sceKernelClose(inner) == 0);
    const int parent = openat_nid_postfix(directory, "../marker.txt", SCE_KERNEL_O_RDONLY);
    Require(parent >= 0);
    char parentText[5]{};
    Require(sceKernelRead(parent, parentText, sizeof(parentText)) == sizeof(parentText));
    Require(std::memcmp(parentText, "OWNER", sizeof(parentText)) == 0);
    Require(sceKernelClose(parent) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "..", &status, 0) == 0 && (status.st_mode & 0170000) == 0040000);
    const std::filesystem::path secret = std::filesystem::path("..") / ("anyps5-dirfd-shadow-secret-" + stamp + ".txt");
    WriteHostSentinel(secret);
    Require(std::filesystem::is_regular_file(own / "inner" / "../../.." / secret.filename()));
    const std::string escape = "../../../" + secret.filename().generic_string();
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, escape.c_str(), SCE_KERNEL_O_RDONLY) == -1);
    Require(Error() == 2);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "absent/../marker.txt", SCE_KERNEL_O_RDONLY) == -1);
    Require(Error() == 2);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove(secret));
    Require(std::filesystem::remove_all(own) != 0);
    Require(std::filesystem::remove_all(aliased) != 0);
}

void CheckDirectoryDescriptorReverseAlias() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path outer = std::filesystem::path("..") / ("anyps5-dirfd-reverse-" + stamp);
    const std::filesystem::path nested = std::filesystem::path("..") / ("anyps5-dirfd-reverse-nested-" + stamp);
    Require(std::filesystem::create_directories(outer / "nested" / "inner"));
    Require(std::filesystem::create_directories(nested / "inner"));
    {
        std::ofstream out(outer / "nested" / "inner" / "marker.txt");
        out << "SHADOW";
    }
    {
        std::ofstream out(nested / "inner" / "marker.txt");
        out << "OWNER";
    }
    const std::string mount = "/anyps5-dirfd-reverse-mount-" + stamp;
    const std::string direct = "/anyps5-dirfd-reverse-direct-" + stamp;
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(outer).string().c_str());
    AddPathAlias_nid_no_patch((mount + "/nested").c_str(), std::filesystem::canonical(nested).string().c_str());
    AddPathAlias_nid_no_patch(direct.c_str(), std::filesystem::canonical(nested).string().c_str());
    const int directory = sceKernelOpen((direct + "/inner").c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int opened = openat_nid_postfix(directory, "marker.txt", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[5]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "OWNER", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "marker.txt", &status, 0) == 0 && status.st_size == 5);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(direct.c_str());
    RemovePathAlias_nid_no_patch((mount + "/nested").c_str());
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(nested) != 0);
    Require(std::filesystem::remove_all(outer) != 0);
}

#ifndef _WIN32
void CheckDirectoryDescriptorSymlinkAnchoredParent() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path own = "anyps5-dirfd-symlink-own-" + stamp;
    const std::filesystem::path aliased = std::filesystem::path("..") / ("anyps5-dirfd-symlink-alias-" + stamp);
    Require(std::filesystem::create_directories(own / "inner"));
    Require(std::filesystem::create_directory(aliased));
    {
        std::ofstream out(own / "owner.txt");
        out << "OWNER";
    }
    {
        std::ofstream out(aliased / "owner.txt");
        out << "OTHER";
    }
    std::error_code linkError;
    std::filesystem::create_directory_symlink(std::filesystem::canonical(own / "inner"), aliased / "x", linkError);
    Require(!linkError);
    const std::string mount = "/" + own.generic_string();
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(aliased).string().c_str());
    const int directory = sceKernelOpen(mount.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int opened = openat_nid_postfix(directory, "x/../owner.txt", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[5]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "OWNER", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "x/../owner.txt", &status, 0) == 0 && status.st_size == 5);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(aliased) != 0);
    Require(std::filesystem::remove_all(own) != 0);
}

void CheckDirectoryDescriptorAnchoredSymlinkParent() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = "anyps5-dirfd-anchored-symlink-" + stamp;
    const std::filesystem::path shadow = std::filesystem::path("..") / ("anyps5-dirfd-anchored-shadow-" + stamp);
    Require(std::filesystem::create_directories(tree / "sub" / "deep"));
    Require(std::filesystem::create_directory(shadow));
    {
        std::ofstream out(tree / "file");
        out << "TOPTOP";
    }
    {
        std::ofstream out(tree / "sub" / "file");
        out << "SUB";
    }
    Require(symlink_nid_postfix("sub/deep", (tree / "link").string().c_str()) == 0);
    const std::string mount = "/" + tree.generic_string();
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(shadow).string().c_str());
    const int directory = ::open(std::filesystem::absolute(tree).c_str(), O_RDONLY | O_DIRECTORY);
    Require(directory >= 0);
    const int opened = openat_nid_postfix(directory, "link/../file", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[3]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "SUB", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "link/../file", &status, 0) == 0 && status.st_size == 3);
    const int parent = openat_nid_postfix(directory, "link/..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY);
    Require(parent >= 0);
    Require(fstatat_nid_postfix(parent, "file", &status, 0) == 0 && status.st_size == 3);
    Require(sceKernelClose(parent) == 0);
    Require(::close(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(shadow) != 0);
    Require(std::filesystem::remove_all(tree) != 0);
}

void CheckOrdinarySymlinkParent() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = "anyps5-dirfd-ordinary-" + stamp;
    Require(std::filesystem::create_directories(tree / "sub" / "deep"));
    {
        std::ofstream out(tree / "file");
        out << "TOPTOP";
    }
    {
        std::ofstream out(tree / "sub" / "file");
        out << "SUB";
    }
    Require(symlink_nid_postfix("sub/deep", (tree / "link").string().c_str()) == 0);
    const std::string absolute = "/" + tree.generic_string() + "/link/../file";
    Require(std::filesystem::equivalent(ResolveDiskPath_nid_no_patch(absolute.c_str()), tree / "file"));
    FileStat status{};
    Require(sceKernelStat(absolute.c_str(), &status) == 0 && status.st_size == 6);
    const std::string relative = tree.generic_string() + "/link/../file";
    const int opened = sceKernelOpen(relative.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(opened >= 0);
    char text[6]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text));
    Require(std::memcmp(text, "TOPTOP", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    const int directory = sceKernelOpen(tree.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int throughDescriptor = openat_nid_postfix(directory, "link/../file", SCE_KERNEL_O_RDONLY);
    Require(throughDescriptor >= 0);
    char descriptorText[3]{};
    Require(sceKernelRead(throughDescriptor, descriptorText, sizeof(descriptorText)) == sizeof(descriptorText));
    Require(std::memcmp(descriptorText, "SUB", sizeof(descriptorText)) == 0);
    Require(sceKernelClose(throughDescriptor) == 0);
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove_all(tree) != 0);
}
#endif

#ifndef _WIN32
void CheckDirectoryDescriptorSearchPermission() {
    if (::geteuid() == 0) return;
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree("anyps5-dirfd-search-" + stamp);
    Require(std::filesystem::create_directories(tree / "child"));
    {
        std::ofstream out(tree / "marker.txt");
        out << "MARKER";
    }
    std::filesystem::permissions(tree / "child", std::filesystem::perms::owner_read, std::filesystem::perm_options::replace);
    FileStat status{};
    Require(fstatat_nid_postfix(-100, (tree / "child").string().c_str(), &status, 0) == 0);
    Require(fstatat_nid_postfix(-100, (tree / "marker.txt").string().c_str(), &status, 0) == 0);
    const int directory = sceKernelOpen(tree.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "child/../marker.txt", &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "child/../marker.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "child/.", &status, 0) == -1 && Error() == 13);
    Require(sceKernelClose(directory) == 0);
    std::filesystem::permissions(tree / "child", std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
    Require(std::filesystem::remove_all(tree) != 0);
}

void CheckGuestRootDescriptorSearchPermission() {
    if (::geteuid() == 0) return;
    const int directory = sceKernelOpen("/", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const auto root = std::filesystem::current_path();
    const auto original = std::filesystem::status(root).permissions();
    std::filesystem::permissions(root, std::filesystem::perms::owner_read, std::filesystem::perm_options::replace);
    FileStat status{};
    Require(sceKernelStat("/", &status) == 0);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, ".", &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, ".", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "..", &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "..", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY) == -1 && Error() == 13);
    std::filesystem::permissions(root, original, std::filesystem::perm_options::replace);
    Require(fstatat_nid_postfix(directory, ".", &status, 0) == 0 && (status.st_mode & 0170000) == 0040000);
    Require(sceKernelClose(directory) == 0);
}

void CheckGuestRootDescriptorDiscardedSearchPermission() {
    if (::geteuid() == 0) return;
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path outside = std::filesystem::path("..") / ("anyps5-root-discard-alias-" + stamp);
    Require(std::filesystem::create_directory(outside));
    {
        std::ofstream out(outside / "marker.txt");
        out << "OUTSIDE";
    }
    const std::string mount = "/anyps5-root-discard-mount-" + stamp;
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(outside).string().c_str());
    const int directory = sceKernelOpen("/", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const auto root = std::filesystem::current_path();
    const auto original = std::filesystem::status(root).permissions();
    std::filesystem::permissions(root, std::filesystem::perms::owner_read, std::filesystem::perm_options::replace);
    const std::string alias = mount.substr(1);
    const std::string parentDot = "../" + alias + "/marker.txt";
    const std::string currentDot = "./" + alias + "/marker.txt";
    FileStat status{};
    Require(sceKernelStat("/", &status) == 0);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, parentDot.c_str(), &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, parentDot.c_str(), SCE_KERNEL_O_RDONLY) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, currentDot.c_str(), &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, currentDot.c_str(), SCE_KERNEL_O_RDONLY) == -1 && Error() == 13);
    std::filesystem::permissions(root, original, std::filesystem::perm_options::replace);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove(outside / "marker.txt"));
    Require(std::filesystem::remove(outside));
}

void CheckDirectoryDescriptorAnchoredSearchPermission() {
    if (::geteuid() == 0) return;
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path own("anyps5-dirfd-anchored-search-" + stamp);
    const std::filesystem::path aliased = std::filesystem::path("..") / ("anyps5-dirfd-anchored-search-alias-" + stamp);
    Require(std::filesystem::create_directories(own / "inner" / "child"));
    Require(std::filesystem::create_directory(aliased));
    {
        std::ofstream out(own / "inner" / "marker.txt");
        out << "MARKER";
    }
    const std::string mount = "/" + own.generic_string();
    const int directory = sceKernelOpen((own / "inner").string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(aliased).string().c_str());
    std::filesystem::permissions(own / "inner" / "child", std::filesystem::perms::owner_read, std::filesystem::perm_options::replace);
    FileStat status{};
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "child/../marker.txt", &status, 0) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "child/../marker.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 13);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "child/.", &status, 0) == -1 && Error() == 13);
    Require(sceKernelClose(directory) == 0);
    std::filesystem::permissions(own / "inner" / "child", std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(aliased) != 0);
    Require(std::filesystem::remove_all(own) != 0);
}
#endif

void CheckDirectoryDescriptorChildAlias() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path base("anyps5-dirfd-child-" + stamp);
    const std::filesystem::path volume = std::filesystem::path("..") / ("anyps5-dirfd-child-volume-" + stamp);
    Require(std::filesystem::create_directories(base / "child"));
    Require(std::filesystem::create_directory(volume));
    {
        std::ofstream out(base / "child" / "marker.txt");
        out << "OWNER";
    }
    {
        std::ofstream out(volume / "marker.txt");
        out << "OTHER";
    }
    const std::string mount = "/" + base.generic_string() + "/child";
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(volume).string().c_str());
    const int directory = sceKernelOpen(base.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int opened = openat_nid_postfix(directory, "child/marker.txt", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[5]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "OTHER", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "child/marker.txt", &status, 0) == 0 && status.st_size == 5);
    const int absolute = open_nid_postfix((mount + "/marker.txt").c_str(), 0, 0);
    Require(absolute >= 0);
    char absoluteText[5]{};
    Require(sceKernelRead(absolute, absoluteText, sizeof(absoluteText)) == sizeof(absoluteText) && std::memcmp(absoluteText, "OTHER", sizeof(absoluteText)) == 0);
    Require(sceKernelClose(absolute) == 0);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(volume) != 0);
    Require(std::filesystem::remove_all(base) != 0);
}

void CheckDirectoryDescriptorAliasRemap() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path first = std::filesystem::path("..") / ("anyps5-dirfd-remap-a-" + stamp);
    const std::filesystem::path second = std::filesystem::path("..") / ("anyps5-dirfd-remap-b-" + stamp);
    Require(std::filesystem::create_directories(first / "sub"));
    Require(std::filesystem::create_directories(second / "sub"));
    {
        std::ofstream out(first / "sub" / "marker.txt");
        out << "OWNER";
    }
    {
        std::ofstream out(second / "sub" / "marker.txt");
        out << "OTHER";
    }
    const std::string mount = "/anyps5-dirfd-remap-" + stamp;
    const std::string firstRoot = std::filesystem::canonical(first).string();
    const std::string secondRoot = std::filesystem::canonical(second).string();
    AddPathAlias_nid_no_patch(mount.c_str(), firstRoot.c_str());
    const int directory = sceKernelOpen((mount + "/sub").c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    std::atomic<bool> stop{false};
    const auto flip = [&] {
        while (!stop.load(std::memory_order_acquire)) {
            AddPathAlias_nid_no_patch(mount.c_str(), secondRoot.c_str());
            AddPathAlias_nid_no_patch(mount.c_str(), firstRoot.c_str());
        }
    };
    std::thread flipper(flip);
    std::thread secondFlipper(flip);
    int mismatches = 0;
    constexpr int attempts = 2000;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        const int opened = openat_nid_postfix(directory, "marker.txt", SCE_KERNEL_O_RDONLY);
        Require(opened >= 0);
        char text[5]{};
        if (sceKernelRead(opened, text, sizeof(text)) != sizeof(text) || std::memcmp(text, "OWNER", sizeof(text)) != 0) ++mismatches;
        Require(sceKernelClose(opened) == 0);
    }
    stop.store(true, std::memory_order_release);
    flipper.join();
    secondFlipper.join();
    Require(mismatches == 0);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(second) != 0);
    Require(std::filesystem::remove_all(first) != 0);
}

#ifdef _WIN32
void CheckDirectoryDescriptorAnchoredFileParent() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path own("anyps5-dirfd-fileparent-" + stamp);
    const std::filesystem::path aliased = std::filesystem::path("..") / ("anyps5-dirfd-fileparent-alias-" + stamp);
    Require(std::filesystem::create_directory(own));
    Require(std::filesystem::create_directory(aliased));
    {
        std::ofstream out(own / "file");
        out << "TOPTOP";
    }
    const std::string mount = "/" + own.generic_string();
    const int directory = sceKernelOpen(own.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(aliased).string().c_str());
    FileStat status{};
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "file/x/../file", &status, 0) == -1 && Error() == 20);
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "file/x/../file", SCE_KERNEL_O_RDONLY) == -1 && Error() == 20);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "file/.", &status, 0) == -1 && Error() == 20);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(aliased) != 0);
    Require(std::filesystem::remove_all(own) != 0);
}

void CheckDirectoryDescriptorCaseFoldedAlias() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = std::filesystem::path("..") / ("anyps5-dirfd-case-" + stamp);
    Require(std::filesystem::create_directory(tree));
    const auto sensitiveHandle = CreateFileW(std::filesystem::absolute(tree).c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (sensitiveHandle == INVALID_HANDLE_VALUE) {
        Require(std::filesystem::remove(tree));
        return;
    }
    struct { ULONG flags; } information{FILE_CS_FLAG_CASE_SENSITIVE_DIR};
    constexpr auto caseSensitiveInfo = static_cast<FILE_INFO_BY_HANDLE_CLASS>(23);
    const bool sensitive = SetFileInformationByHandle(sensitiveHandle, caseSensitiveInfo, &information, sizeof(information)) != FALSE;
    CloseHandle(sensitiveHandle);
    if (!sensitive) {
        Require(std::filesystem::remove(tree));
        return;
    }
    Require(std::filesystem::create_directories(tree / "Mount" / "sub"));
    Require(std::filesystem::create_directories(tree / "mount" / "sub"));
    {
        std::ofstream out(tree / "Mount" / "sub" / "marker.txt");
        out << "OTHER";
    }
    {
        std::ofstream out(tree / "mount" / "sub" / "marker.txt");
        out << "OWNER";
    }
    std::error_code identityError;
    Require(!std::filesystem::equivalent(tree / "Mount", tree / "mount", identityError) && !identityError);
    const std::string mount = "/anyps5-dirfd-case-mount-" + stamp;
    AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(tree / "Mount").string().c_str());
    const int directory = sceKernelOpen(std::filesystem::absolute(tree / "mount" / "sub").string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int opened = openat_nid_postfix(directory, "marker.txt", SCE_KERNEL_O_RDONLY);
    Require(opened >= 0);
    char text[5]{};
    Require(sceKernelRead(opened, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "OWNER", sizeof(text)) == 0);
    Require(sceKernelClose(opened) == 0);
    FileStat status{};
    Require(fstatat_nid_postfix(directory, "marker.txt", &status, 0) == 0 && status.st_size == 5);
    Require(sceKernelClose(directory) == 0);
    RemovePathAlias_nid_no_patch(mount.c_str());
    Require(std::filesystem::remove_all(tree) != 0);
}
#endif

void CheckDirectoryDescriptorAmbiguousCase() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tree = "anyps5-dirfd-ambiguous-" + stamp;
    Require(std::filesystem::create_directories(tree / "inner"));
    {
        std::ofstream out(tree / "inner" / "item.txt");
        out << "LOWER";
    }
    {
        std::ofstream out(tree / "inner" / "ITEM.TXT");
        out << "UPPER";
    }
    {
        std::ofstream out(tree / "inner" / "unique.txt");
        out << "UNIQUE\n";
    }
    const int directory = sceKernelOpen(tree.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int folded = openat_nid_postfix(directory, "inner/UNIQUE.TXT", SCE_KERNEL_O_RDONLY);
    Require(folded >= 0);
    char text[7]{};
    Require(sceKernelRead(folded, text, sizeof(text)) == sizeof(text) && std::memcmp(text, "UNIQUE\n", sizeof(text)) == 0);
    Require(sceKernelClose(folded) == 0);
    FileStat status{};
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(directory, "inner/Item.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 2);
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(directory, "inner/Item.txt", &status, 0) == -1 && Error() == 2);
    Require(chdir_nid_postfix("/") == 0);
    Require(chdir_nid_postfix(tree.string().c_str()) == 0);
    *__error_nid_postfix() = 0;
    Require(chdir_nid_postfix("inner/Item.txt") == -1 && Error() == 2);
    char cwd[256]{};
    Require(getcwd_nid_postfix(cwd, sizeof(cwd)) != nullptr && std::string(cwd) == "/" + tree.generic_string());
    Require(chdir_nid_postfix("/") == 0);
    const std::string absolute = "/" + (tree / "inner" / "Item.txt").generic_string();
    *__error_nid_postfix() = 0;
    Require(sceKernelOpen(absolute.c_str(), SCE_KERNEL_O_RDONLY, 0) == SCE_KERNEL_ERROR_ENOENT);
    *__error_nid_postfix() = 0;
    Require(remove_nid_postfix(absolute.c_str()) == -1 && Error() == 2);
    *__error_nid_postfix() = 0;
    Require(access_nid_postfix(absolute.c_str(), 0) == -1 && Error() == 2);
    const std::string renamed = "/" + (tree / "inner" / "renamed.txt").generic_string();
    *__error_nid_postfix() = 0;
    Require(rename_nid_postfix(absolute.c_str(), renamed.c_str()) == -1 && Error() == 2);
    char resolved[256]{};
    *__error_nid_postfix() = 0;
    Require(realpath_nid_postfix(absolute.c_str(), resolved) == nullptr && Error() == 2);
    Require(sceKernelClose(directory) == 0);
    Require(std::filesystem::remove_all(tree) != 0);
}

std::mutex g_supersededGrantMutex;
std::condition_variable g_supersededGrantCondition;
bool g_supersededGrantEntered = false;
bool g_supersededGrantReleased = false;
std::filesystem::path g_supersededGrantTarget;

std::filesystem::path SupersededGrantProvider(const std::filesystem::path&) {
    std::unique_lock lock(g_supersededGrantMutex);
    g_supersededGrantEntered = true;
    g_supersededGrantCondition.notify_all();
    g_supersededGrantCondition.wait(lock, [] { return g_supersededGrantReleased; });
    return g_supersededGrantTarget;
}

void CheckSupersededMountGrantDenied() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path parked = std::filesystem::path("..") / ("anyps5-mount-grant-" + stamp);
    Require(std::filesystem::create_directories(parked / "mounted" / "sub"));
    {
        std::ofstream out(parked / "mounted" / "file.txt");
        out << "GRANT";
    }
    {
        std::ofstream out(parked / "mounted" / "sub" / "file.txt");
        out << "SUBGR";
    }
    const std::string providerGuest = "/anyps5-mount-park-" + stamp;
    g_supersededGrantTarget = std::filesystem::canonical(parked);
    AddPathProvider_nid_no_patch(providerGuest.c_str(), &SupersededGrantProvider);
    const auto interleave = [&](const std::string& mount, const auto& lookup) {
        {
            std::lock_guard lock(g_supersededGrantMutex);
            g_supersededGrantEntered = false;
            g_supersededGrantReleased = false;
        }
        int parkedResult = SCE_KERNEL_ERROR_ENOENT;
        std::thread parkedLookup([&] {
            parkedResult = sceKernelOpen(providerGuest.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
            if (parkedResult >= 0) sceKernelClose(parkedResult);
        });
        {
            std::unique_lock lock(g_supersededGrantMutex);
            Require(g_supersededGrantCondition.wait_for(lock, std::chrono::seconds(30), [] { return g_supersededGrantEntered; }));
        }
        std::atomic<bool> finished{false};
        int result = 0;
        int error = 0;
        std::thread supersededLookup([&] {
            *__error_nid_postfix() = 0;
            result = lookup();
            error = Error();
            finished.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        Require(!finished.load(std::memory_order_acquire));
        BlockPathAlias_nid_no_patch(mount.c_str());
        {
            std::lock_guard lock(g_supersededGrantMutex);
            g_supersededGrantReleased = true;
        }
        g_supersededGrantCondition.notify_all();
        parkedLookup.join();
        supersededLookup.join();
        Require(parkedResult >= 0);
        return std::pair<int, int>{result, error};
    };
    for (int iteration = 0; iteration < 8; ++iteration) {
        const std::string mount = "/anyps5-mount-open-" + stamp + "-" + std::to_string(iteration);
        AddPathAlias_nid_no_patch(mount.c_str(), std::filesystem::canonical(parked / "mounted").string().c_str());
        const std::string guestFile = mount + "/file.txt";
        const auto superseded = interleave(mount, [&] { return sceKernelOpen(guestFile.c_str(), SCE_KERNEL_O_RDONLY, 0); });
        Require(superseded.first == SCE_KERNEL_ERROR_ENOENT);
        *__error_nid_postfix() = 0;
        Require(sceKernelOpen(guestFile.c_str(), SCE_KERNEL_O_RDONLY, 0) == SCE_KERNEL_ERROR_ENOENT && Error() == 2);
    }
    const std::string chdirMount = "/anyps5-mount-chdir-" + stamp;
    AddPathAlias_nid_no_patch(chdirMount.c_str(), std::filesystem::canonical(parked / "mounted").string().c_str());
    const std::string chdirTarget = chdirMount + "/sub";
    const auto chdirSuperseded = interleave(chdirMount, [&] { return chdir_nid_postfix(chdirTarget.c_str()); });
    Require(chdirSuperseded.first == -1 && chdirSuperseded.second == 2);
    Require(std::filesystem::remove_all(parked) != 0);
}

int main() {
    const auto fixture = std::filesystem::absolute("anyps5-kernel-sys-fixture-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(fixture));
    Require(std::filesystem::create_directory(fixture / "root"));
    Require(std::filesystem::create_directory(fixture / "outside"));
    std::error_code fixtureError;
    std::filesystem::current_path(fixture / "root", fixtureError);
    Require(!fixtureError);
#ifdef _WIN32
    auto hostDirectorySpelling = std::filesystem::current_path().native();
    CharUpperBuffW(hostDirectorySpelling.data(), static_cast<DWORD>(hostDirectorySpelling.size()));
    Require(SetCurrentDirectoryW(hostDirectorySpelling.c_str()) != 0);
#endif
    Require(sceKernelGetPhysPageSize() == 16384);
#ifndef _WIN32
    CheckDirectoryDescriptorColdArchive();
#endif
    CheckProcessQueries();
    CheckRawGetcwdErrors();
    CheckRawGetcwdPathLimit();
    CheckRawGetcwd();
    CheckKqueueFromEqueue();
    Require(setsid_nid_postfix() == -1 && Error() == 1);
    SceKernelFlock();
    Require(profil_nid_postfix(nullptr, 0, 0, (1u << 16) + 1) == -1 && Error() == 22);
    Require(profil_nid_postfix(nullptr, 0, 0, 0xFFFFFFFFu) == -1 && Error() == 22);
    Require(profil_nid_postfix(reinterpret_cast<void*>(0x10), 4096, 0, 0) == 0);
    Require(profil_nid_postfix(nullptr, 0, 0, 0) == 0);
    Require(is_in_sandbox_nid_postfix() == 1);
    Require(sceKernelIsInSandbox() == 1);
    Require(umask_nid_postfix(0) == 022);
    Require(umask_nid_postfix(07777) == 0);
    Require(umask_nid_postfix(022) == 07777);
    CheckCondattrClock();
    CheckAmmWriteCommands();
    CheckAmmWaitCompletion();
    CheckAmmCommandWriters();
    CheckAmmCommandWriterFaults();
    CheckAmmWrittenWaitsRun();
    CheckAmmMapperCalls();
    CheckAmmWaitConcurrentSubmits();
    CheckReboot();
    CheckSchedSetscheduler();
    CheckSigreturn();
    CheckKernelEnvironment();
    const auto root = std::filesystem::path("anyps5-kernel-sys-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
#ifdef _WIN32
    LongDirectoryAtCalls(root);
    LongDirectoryFchdir(root);
#else
    CheckUnreadableEmptyRmdir(root);
#endif
    DirectoryRenameTests(root);
    OwnershipAndLinkTests(root);
    CheckLinkSymbolicLinkLimit(root);
#ifndef _WIN32
    CheckLinkPreflightPermissions(root);
#endif
    const auto file = (root / "file.txt").string();
    std::ofstream(file).put('x');
    CheckPathconf(root, file);
    const int descriptor = open_nid_postfix(file.c_str(), 0, 0);
    Require(descriptor >= 0);
    ThreadAndSessionTests(descriptor);
    KernelStatfs publicStats{};
    auto* viaPublic = reinterpret_cast<unsigned char*>(&publicStats);
    KernelStatfs syscallStats{};
    auto* viaSyscall = reinterpret_cast<unsigned char*>(&syscallStats);
    Require(fstatfs_nid_postfix(descriptor, reinterpret_cast<KernelStatfs*>(viaPublic)) == 0 && _fstatfs_nid_postfix(descriptor, reinterpret_cast<KernelStatfs*>(viaSyscall)) == 0);
    Require(std::memcmp(viaPublic, viaSyscall, 4) == 0 && std::memcmp(viaPublic + 16, viaSyscall + 16, 8) == 0);
    Require(std::memcmp(viaPublic + 280, viaSyscall + 280, 16) == 0);
    Require(fstatfs_nid_postfix(descriptor, nullptr) == -1 && Error() == 14);
    FileStat viaFstat{};
    FileStat viaUnderscore{};
    Require(fstat_nid_postfix(descriptor, &viaFstat) == 0 && _fstat_nid_postfix(descriptor, &viaUnderscore) == 0);
    Require(std::memcmp(&viaFstat, &viaUnderscore, sizeof(FileStat)) == 0 && viaFstat.st_size == 1);
    Require(fstat_nid_postfix(descriptor, nullptr) == -1 && Error() == 14);
    CheckDescriptorPathconf(fpathconf_nid_postfix, descriptor);
    CheckDescriptorPathconf(_fpathconf_nid_postfix, descriptor);
    CheckPipePathconf(fpathconf_nid_postfix);
    CheckPipePathconf(_fpathconf_nid_postfix);
    Require(sceNetInit_nid_postfix() == 0);
    CheckSocketPathconf(fpathconf_nid_postfix);
    CheckSocketPathconf(_fpathconf_nid_postfix);
    const int kqueueDescriptor = kqueue_nid_postfix();
    Require(kqueueDescriptor >= 0);
    CheckUnsupportedPathconf(fpathconf_nid_postfix, kqueueDescriptor);
    CheckUnsupportedPathconf(_fpathconf_nid_postfix, kqueueDescriptor);
    Require(close_nid_postfix(kqueueDescriptor) == 0);
    std::intptr_t semaphore = -1;
    Require(ksem_init_nid_postfix(&semaphore, 0) == 0 && semaphore >= 0);
    CheckUnsupportedPathconf(fpathconf_nid_postfix, static_cast<int>(semaphore));
    CheckUnsupportedPathconf(_fpathconf_nid_postfix, static_cast<int>(semaphore));
    Require(fchdir_nid_postfix(static_cast<int>(semaphore)) == -1 && Error() == 22);
    Require(ksem_destroy_nid_postfix(semaphore) == 0);
    const std::string namedSharedMemory = "/anyps5-kernel-sys-pathconf-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int sharedMemoryDescriptor = shm_open_nid_postfix(namedSharedMemory.c_str(), SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT, 0600);
    Require(sharedMemoryDescriptor >= 0);
    CheckUnsupportedPathconf(fpathconf_nid_postfix, sharedMemoryDescriptor);
    CheckUnsupportedPathconf(_fpathconf_nid_postfix, sharedMemoryDescriptor);
    Require(close_nid_postfix(sharedMemoryDescriptor) == 0);
    Require(shm_unlink_nid_postfix(namedSharedMemory.c_str()) == 0);
    const int anonymousSharedMemoryDescriptor = shm_open_nid_postfix(reinterpret_cast<const char*>(1), SCE_KERNEL_O_RDWR, 0600);
    Require(anonymousSharedMemoryDescriptor >= 0);
    CheckUnsupportedPathconf(fpathconf_nid_postfix, anonymousSharedMemoryDescriptor);
    CheckUnsupportedPathconf(_fpathconf_nid_postfix, anonymousSharedMemoryDescriptor);
    Require(close_nid_postfix(anonymousSharedMemoryDescriptor) == 0);
    Require(close_nid_postfix(descriptor) == 0);
    Require(fstatfs_nid_postfix(-1, reinterpret_cast<KernelStatfs*>(viaPublic)) == -1 && Error() == 9);
    Require(fstat_nid_postfix(descriptor, &viaFstat) == -1 && Error() == 9);
    Require(fstat_nid_postfix(-1, &viaFstat) == -1 && Error() == 9);
    Require(fpathconf_nid_postfix(descriptor, 4) == -1 && Error() == 9);
    Require(_fpathconf_nid_postfix(descriptor, 4) == -1 && Error() == 9);
    CheckGetfsstat();
    const int dirDescriptor = open_nid_postfix(root.generic_string().c_str(), 0, 0);
    Require(dirDescriptor >= 0);
    CheckDescriptorPathconf(fpathconf_nid_postfix, dirDescriptor);
    CheckDescriptorPathconf(_fpathconf_nid_postfix, dirDescriptor);
    Require(close_nid_postfix(dirDescriptor) == 0);
    char buffer[64];
    for (const auto& component : {std::string("missing"), std::string("file.txt")}) {
        const auto prefix = root.generic_string() + "/" + component + "/../";
        const auto invalid = prefix + "file.txt";
        const auto created = prefix + "new.txt";
        const int expected = component == "missing" ? 2 : 20;
        Require(readlink_nid_postfix(invalid.c_str(), buffer, sizeof(buffer)) == -1 && Error() == expected);
        Require(link_nid_postfix(invalid.c_str(), created.c_str()) == -1 && Error() == expected);
        Require(link_nid_postfix(file.c_str(), created.c_str()) == -1 && Error() == expected);
        Require(symlink_nid_postfix("file.txt", created.c_str()) == -1 && Error() == expected);
        Require(std::filesystem::hard_link_count(file) == 1 && !std::filesystem::exists(root / "new.txt"));
    }
    for (const std::size_t length : {std::size_t{1024}, std::size_t{1100}}) {
        const auto tooLong = std::string(length, 'a');
        const auto created = (root / "target-too-long").string();
        Require(symlink_nid_postfix(tooLong.c_str(), created.c_str()) == -1 && Error() == 63);
        Require(!std::filesystem::exists(std::filesystem::symlink_status(root / "target-too-long")));
    }
    {
        const auto longest = std::string(1023, 'a');
        const auto created = (root / "target-longest").string();
        const int made = symlink_nid_postfix(longest.c_str(), created.c_str());
        Require(made == 0 || Error() != 63);
        if (made == 0) Require(RemoveSymlink(created));
    }
    Require(readlink_nid_postfix(file.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(readlink_nid_postfix(root.string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(readlink_nid_postfix((root / "missing").string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(readlink_nid_postfix((root / "file.txt" / "child").string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 20);
    Require(readlink_nid_postfix("", buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(readlink_nid_postfix(nullptr, buffer, sizeof(buffer)) == -1 && Error() == 14);
    constexpr auto hugeSize = static_cast<std::size_t>(-1);
    Require(readlink_nid_postfix(nullptr, buffer, hugeSize) == -1 && Error() == 22);
    Require(readlink_nid_postfix("", buffer, hugeSize) == -1 && Error() == 22);
    Require(readlink_nid_postfix((root / "missing").string().c_str(), buffer, hugeSize) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(-100, nullptr, buffer, hugeSize) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(-100, "", buffer, hugeSize) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(-100, nullptr, buffer, sizeof(buffer)) == -1 && Error() == 14);
#ifndef _WIN32
    Require(readlink_nid_postfix((root / std::string(300, 'n')).string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 63);
#else
    const auto setReparseTag = [](const std::filesystem::path& path, DWORD tag) {
        const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Require(handle != INVALID_HANDLE_VALUE);
        std::array<std::byte, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE + 4> reparseData{};
        REPARSE_GUID_DATA_BUFFER reparseHeader{};
        reparseHeader.ReparseTag = tag;
        reparseHeader.ReparseDataLength = 4;
        reparseHeader.ReparseGuid = {0x6a1e3d0b, 0x1f6c, 0x4c1e, {0x9b, 0x52, 0x3d, 0x8e, 0x41, 0x07, 0x5c, 0x2a}};
        std::memcpy(reparseData.data(), &reparseHeader, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE);
        DWORD returned = 0;
        const bool set = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, reparseData.data(), static_cast<DWORD>(reparseData.size()),
            nullptr, 0, &returned, nullptr) != 0;
        if (!set) Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD || GetLastError() == ERROR_ACCESS_DENIED);
        Require(CloseHandle(handle) != 0);
        if (!set) {
            Require(std::filesystem::remove(path));
            std::fprintf(stderr, "Windows reparse point checks skipped: setting a reparse point on a file needs rights this user lacks\n");
            return false;
        }
        Require((GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        return true;
    };
    const auto clearReparseTag = [](const std::filesystem::path& path, DWORD tag) {
        const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Require(handle != INVALID_HANDLE_VALUE);
        REPARSE_GUID_DATA_BUFFER reparseHeader{};
        reparseHeader.ReparseTag = tag;
        reparseHeader.ReparseGuid = {0x6a1e3d0b, 0x1f6c, 0x4c1e, {0x9b, 0x52, 0x3d, 0x8e, 0x41, 0x07, 0x5c, 0x2a}};
        DWORD returned = 0;
        Require(DeviceIoControl(handle, FSCTL_DELETE_REPARSE_POINT, &reparseHeader, REPARSE_GUID_DATA_BUFFER_HEADER_SIZE,
            nullptr, 0, &returned, nullptr) != 0);
        Require(CloseHandle(handle) != 0 && std::filesystem::remove(path));
    };
    const auto tagged = root / "tagged.bin";
    std::ofstream(tagged, std::ios::binary) << "abc";
    if (setReparseTag(tagged, 0x00000ABC)) {
        Require(readlink_nid_postfix(tagged.string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
        clearReparseTag(tagged, 0x00000ABC);
    }
    const auto surrogate = root / "surrogate.bin";
    std::ofstream(surrogate, std::ios::binary) << "abc";
    if (setReparseTag(surrogate, 0x20000ABC)) {
        Require(readlink_nid_postfix(surrogate.string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
        FileStat surrogateStatus{};
        Require(lstat_nid_postfix(surrogate.string().c_str(), &surrogateStatus) == 0);
        Require(surrogateStatus.st_mode == 0100666 && surrogateStatus.st_nlink == 1);
        const int surrogateDirectory = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
        Require(surrogateDirectory >= 0);
        Require(openat_nid_postfix(surrogateDirectory, "surrogate.bin", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW) == -1 && Error() == 13);
        Require(openat_nid_postfix(surrogateDirectory, "surrogate.bin", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW | SCE_KERNEL_O_DIRECTORY) == -1 && Error() == 13);
        Require(sceKernelOpen(surrogate.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW, 0) == static_cast<int>(0x8002000du));
        Require(sceKernelClose(surrogateDirectory) == 0);
        clearReparseTag(surrogate, 0x20000ABC);
    }
#endif
    std::error_code error;
    const auto link = (root / "link").string();
#ifdef _WIN32
    if (!CreateSymbolicLinkW(std::filesystem::path(link).c_str(), L"sub\\target.txt", SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        error = std::error_code(GetLastError(), std::system_category());
    }
#else
    std::filesystem::create_symlink("sub/target.txt", link, error);
#endif
    if (!error) {
        std::memset(buffer, '#', sizeof(buffer));
        Require(readlink_nid_postfix(link.c_str(), buffer, sizeof(buffer)) == 14);
        Require(std::memcmp(buffer, "sub/target.txt", 14) == 0 && buffer[14] == '#');
        std::memset(buffer, '#', sizeof(buffer));
        Require(readlink_nid_postfix(link.c_str(), buffer, 3) == 3);
        Require(std::memcmp(buffer, "sub", 3) == 0 && buffer[3] == '#');
        Require(readlink_nid_postfix(link.c_str(), nullptr, 0) == 0);
        Require(readlink_nid_postfix(link.c_str(), nullptr, sizeof(buffer)) == -1 && Error() == 14);
        auto* unmapped = reinterpret_cast<char*>(0x800000000000);
        Require(readlink_nid_postfix(link.c_str(), unmapped, sizeof(buffer)) == -1 && Error() == 14);
        Require(readlink_nid_postfix((root / "LINK").string().c_str(), buffer, sizeof(buffer)) == 14);
        const int linkDir = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
        Require(linkDir >= 0);
        std::memset(buffer, '#', sizeof(buffer));
        Require(readlinkat_nid_postfix(linkDir, "link", buffer, sizeof(buffer)) == 14);
        Require(std::memcmp(buffer, "sub/target.txt", 14) == 0 && buffer[14] == '#');
        Require(readlinkat_nid_postfix(linkDir, "link", buffer, 3) == 3 && std::memcmp(buffer, "sub", 3) == 0);
        Require(readlinkat_nid_postfix(linkDir, "link", nullptr, 0) == 0);
        Require(readlinkat_nid_postfix(linkDir, "link", nullptr, sizeof(buffer)) == -1 && Error() == 14);
        Require(readlinkat_nid_postfix(linkDir, "link", unmapped, sizeof(buffer)) == -1 && Error() == 14);
        const auto guestLink = "/" + root.filename().string() + "/link";
        Require(readlinkat_nid_postfix(-1, guestLink.c_str(), buffer, sizeof(buffer)) == 14 && std::memcmp(buffer, "sub/target.txt", 14) == 0);
        Require(readlinkat_nid_postfix(-100, link.c_str(), buffer, sizeof(buffer)) == 14 && std::memcmp(buffer, "sub/target.txt", 14) == 0);
        Require(readlinkat_nid_postfix(-100, link.c_str(), unmapped, sizeof(buffer)) == -1 && Error() == 14);
        Require(sceKernelClose(linkDir) == 0);
#ifndef _WIN32
        std::filesystem::create_symlink("loopB", root / "loopA");
        std::filesystem::create_symlink("loopA", root / "loopB");
        Require(readlink_nid_postfix((root / "loopA" / "inner").string().c_str(), buffer, sizeof(buffer)) == -1 && Error() == 62);
#endif
    } else {
        std::fprintf(stderr, "symbolic links unavailable: the link cases not tested\n");
    }
    const auto original = (root / "original.bin").string();
    const auto linked = (root / "linked.bin").string();
    std::ofstream(original) << "abc";
    Require(link_nid_postfix(original.c_str(), linked.c_str()) == 0);
    Require(std::filesystem::hard_link_count(original) == 2 && std::filesystem::file_size(linked) == 3);
    std::ofstream(linked, std::ios::trunc).close();
    Require(std::filesystem::file_size(original) == 0);
    Require(link_nid_postfix(original.c_str(), linked.c_str()) == -1 && Error() == 17);
    Require(link_nid_postfix((root / "missing").string().c_str(), (root / "other").string().c_str()) == -1 && Error() == 2);
    Require(link_nid_postfix(original.c_str(), (root / "missing" / "linked.bin").string().c_str()) == -1 && Error() == 2);
    Require(link_nid_postfix(root.string().c_str(), (root / "directory").string().c_str()) == -1 && Error() == 1);
    Require(link_nid_postfix(nullptr, linked.c_str()) == -1 && Error() == 14);
    Require(link_nid_postfix(original.c_str(), "") == -1 && Error() == 2);
    Require(std::filesystem::remove(linked) && std::filesystem::hard_link_count(original) == 1);
    CheckSettimeofday();
    CheckSceKernelSettimeofday();
    const int directory = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    const int fileDescriptor = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fileDescriptor >= 0);
    Require(fchdir_nid_postfix(-1) == -1 && Error() == 9);
    Require(fchdir_nid_postfix(fileDescriptor) == -1 && Error() == 20);
    int pipeEnds[2] = {-1, -1};
    Require(pipe_nid_postfix(pipeEnds) == 0);
    Require(fchdir_nid_postfix(pipeEnds[0]) == -1 && Error() == 22);
    Require(fchdir_nid_postfix(pipeEnds[1]) == -1 && Error() == 22);
    Require(close_nid_postfix(pipeEnds[0]) == 0 && close_nid_postfix(pipeEnds[1]) == 0);
    const int characterDevice = open_nid_postfix("/dev/random", 0, 0);
    Require(characterDevice >= 0);
    Require(fchdir_nid_postfix(characterDevice) == -1 && Error() == 20);
    Require(close_nid_postfix(characterDevice) == 0);
    const int socketDescriptor = socket_nid_postfix(2, 2, 0);
    Require(socketDescriptor >= 0);
    Require(fchdir_nid_postfix(socketDescriptor) == -1 && Error() == 22);
    Require(close_nid_postfix(socketDescriptor) == 0);
    const int fchdirKqueueDescriptor = kqueue_nid_postfix();
    Require(fchdirKqueueDescriptor >= 0);
    Require(fchdir_nid_postfix(fchdirKqueueDescriptor) == -1 && Error() == 22);
    Require(close_nid_postfix(fchdirKqueueDescriptor) == 0);
    Require(fchdir_nid_postfix(directory) == 0);
    char directoryPath[1024];
    Require(getcwd_nid_postfix(directoryPath, sizeof(directoryPath)) == directoryPath);
    Require(std::strcmp(directoryPath, ("/" + root.filename().string()).c_str()) == 0);
#ifndef _WIN32
    Require(chdir_nid_postfix("/") == 0);
    const auto originalPermissions = std::filesystem::status(root).permissions();
    std::filesystem::permissions(root, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    const bool searchDenied = ::access(root.c_str(), X_OK) == -1 && errno == EACCES;
    const int deniedResult = searchDenied ? fchdir_nid_postfix(directory) : 0;
    const int deniedError = Error();
    const bool cwdUnchanged = getcwd_nid_postfix(directoryPath, sizeof(directoryPath)) == directoryPath && std::strcmp(directoryPath, "/") == 0;
    std::filesystem::permissions(root, std::filesystem::perms::owner_exec);
    const int searchOnlyResult = fchdir_nid_postfix(directory);
    std::filesystem::permissions(root, originalPermissions);
    if (searchDenied) Require(deniedResult == -1 && deniedError == EACCES && cwdUnchanged);
    Require(searchOnlyResult == 0);
#endif
    Require(sceKernelClose(fileDescriptor) == 0);
    Require(sceKernelClose(directory) == 0);
    Require(fchdir_nid_postfix(directory) == -1 && Error() == 9);
    Require(chdir_nid_postfix("/") == 0);
    Require(chroot_nid_postfix(nullptr) == -1 && Error() == 14);
    Require(chroot_nid_postfix("") == -1 && Error() == 2);
    Require(chroot_nid_postfix((root / "missing").string().c_str()) == -1 && Error() == 2);
    Require(chroot_nid_postfix(file.c_str()) == -1 && Error() == 20);
    Require(chroot_nid_postfix((root / "file.txt" / "child").string().c_str()) == -1 && Error() == 20);
    Require(chroot_nid_postfix((file + "/").c_str()) == -1 && Error() == 20);
    Require(chroot_nid_postfix((root / "file.txt" / "..").string().c_str()) == -1 && Error() == 20);
    Require(chroot_nid_postfix((root / std::string(256, 'n')).string().c_str()) == -1 && Error() == 63);
    Require(chroot_nid_postfix(("/" + std::string(1024, 'p')).c_str()) == -1 && Error() == 63);
    constexpr int GuestEnosys = 78;
    *__error_nid_postfix() = 0;
    Require(kldfind_nid_postfix("kernel") == -1 && Error() == GuestEnosys);
    Require(kldload_nid_postfix(nullptr) == -1 && Error() == 14);
    Require(kldload_nid_postfix(reinterpret_cast<const char*>(0x10)) == -1 && Error() == 14);
    Require(kldload_nid_postfix(("/" + std::string(1024, 'p')).c_str()) == -1 && Error() == 63);
    const auto kldDirectory = "/" + root.filename().generic_string();
    const auto kldHeader = (root / "kld-header.ko").string();
    std::ofstream(kldHeader, std::ios::binary | std::ios::trunc) << "XELF";
    for (const std::string name : {std::string(), std::string("nomodule"), std::string("missing.ko"), kldDirectory + "/missing.ko",
                                   kldDirectory + "/file.txt", kldDirectory, kldDirectory + "/file.txt/child", kldDirectory + "/kld-header.ko"}) {
        *__error_nid_postfix() = 0;
        Require(kldload_nid_postfix(name.c_str()) == -1 && Error() == 1);
    }
    Require(std::filesystem::remove(kldHeader));
    *__error_nid_postfix() = 0;
    Require(kldnext_nid_postfix(0) == -1 && Error() == GuestEnosys);
    for (const int fileid : {1, 0x7fffffff}) {
        *__error_nid_postfix() = 0;
        Require(kldfirstmod_nid_postfix(fileid) == -1 && Error() == GuestEnosys);
    }
    Require(kldunload_nid_postfix(-1) == -1 && Error() == 1);
    Require(kldunload_nid_postfix(0) == -1 && Error() == 1);
    Require(kldunload_nid_postfix(1) == -1 && Error() == 1);
    for (const int flags : {0, 1, 0x80000, 0x8000000, -1}) {
        for (const char* path : {static_cast<const char*>(nullptr), reinterpret_cast<const char*>(0x10), "", "/", "/missing", "/dev"}) {
            *__error_nid_postfix() = 0;
            Require(unmount_nid_postfix(path, flags) == -1 && Error() == 1);
        }
    }
    Require(unmount_nid_postfix(("/" + std::string(1024, 'p')).c_str(), 0) == -1 && Error() == 1);
    Require(mount_nid_postfix(nullptr, "/mnt", 0, nullptr) == -1 && Error() == 14);
    Require(mount_nid_postfix(reinterpret_cast<const char*>(0x10), "/mnt", 0, nullptr) == -1 && Error() == 14);
    Require(mount_nid_postfix("", "/mnt", 0, nullptr) == -1 && Error() == 2);
    Require(mount_nid_postfix("", nullptr, -1, reinterpret_cast<void*>(0x10)) == -1 && Error() == 2);
    Require(mount_nid_postfix(std::string(16, 'f').c_str(), "/mnt", 0, nullptr) == -1 && Error() == 63);
    Require(mount_nid_postfix(("/" + std::string(1024, 'p')).c_str(), "/mnt", 0, nullptr) == -1 && Error() == 63);
    std::array<unsigned char, 2080> fileStatus{};
    const auto kldstatFails = [&](int fileid, std::int32_t version, int error) {
        fileStatus.fill(0xA5);
        std::memcpy(fileStatus.data(), &version, sizeof(version));
        const auto before = fileStatus;
        *__error_nid_postfix() = 0;
        return kldstat_nid_postfix(fileid, fileStatus.data()) == -1 && Error() == error && fileStatus == before;
    };
    for (const int fileid : {1, 0x7fffffff}) Require(kldstatFails(fileid, 2080, GuestEnosys));
    for (const std::int32_t version : {0, 4}) Require(kldstatFails(1, version, GuestEnosys));
    struct SymbolLookup {
        std::int32_t version;
        const char* name;
        std::uint64_t value;
        std::uint64_t size;
    };
    SymbolLookup lookup{32, "printf", 7, 9};
    *__error_nid_postfix() = 0;
    Require(kldsym_nid_postfix(0, 1, &lookup) == -1 && Error() == GuestEnosys);
    Require(lookup.value == 7 && lookup.size == 9);
    Require(swapon_nid_postfix(nullptr) == -1 && Error() == 14);
    Require(swapon_nid_postfix(reinterpret_cast<const char*>(0x10)) == -1 && Error() == 14);
    Require(swapon_nid_postfix("") == -1 && Error() == 2);
    Require(swapon_nid_postfix((root / "missing").string().c_str()) == -1 && Error() == 2);
    Require(swapon_nid_postfix((root / "file.txt" / "child").string().c_str()) == -1 && Error() == 20);
    Require(swapon_nid_postfix((root / std::string(256, 'n')).string().c_str()) == -1 && Error() == 63);
    Require(swapon_nid_postfix(("/" + std::string(1024, 'p')).c_str()) == -1 && Error() == 63);
    Require(swapon_nid_postfix(file.c_str()) == -1 && Error() == 15);
    Require(swapon_nid_postfix(root.string().c_str()) == -1 && Error() == 15);
    const auto swapFileLink = (root / "swap-file.link").string();
    const auto swapDirectoryLink = (root / "swap-directory.link").string();
    const auto swapDangling = (root / "swap-dangling.link").string();
    if (symlink_nid_postfix("file.txt", swapFileLink.c_str()) == 0) {
        Require(symlink_nid_postfix(".", swapDirectoryLink.c_str()) == 0);
        Require(symlink_nid_postfix("swap-missing", swapDangling.c_str()) == 0);
        Require(swapon_nid_postfix(swapFileLink.c_str()) == -1 && Error() == 15);
        Require(swapon_nid_postfix(swapDirectoryLink.c_str()) == -1 && Error() == 15);
        Require(swapon_nid_postfix(swapDangling.c_str()) == -1 && Error() == 2);
        Require(unlink_nid_postfix(swapFileLink.c_str()) == 0 && unlink_nid_postfix(swapDangling.c_str()) == 0);
        Require(std::filesystem::remove(swapDirectoryLink));
    }
    const std::string throughFile = (root / "file.txt" / "child").string();
    Require(pathconf_nid_postfix(throughFile.c_str(), 4) == -1 && Error() == 20);
    Require(fchmodat_nid_postfix(-100, throughFile.c_str(), 0600, 0) == -1 && Error() == 20);
    Require(symlink_nid_postfix("target", throughFile.c_str()) == -1 && Error() == 20);
    Require(link_nid_postfix(file.c_str(), throughFile.c_str()) == -1 && Error() == 20);
    Require(link_nid_postfix(throughFile.c_str(), (root / "linked").string().c_str()) == -1 && Error() == 20);
    Require(ChrootThrows(root.string()));
    Require(ChrootThrows("/" + root.filename().string() + "/."));
    const auto guestRoot = "/" + root.filename().string();
    const auto chrootFile = guestRoot + "/file.txt";
    const int top = sceKernelOpen("/", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(top >= 0);
    const std::string rootedRelative = root.filename().string() + "/file.txt";
    const int rooted = openat_nid_postfix(top, rootedRelative.c_str(), SCE_KERNEL_O_RDONLY);
    Require(rooted >= 0);
    char rootedByte = 0;
    Require(sceKernelRead(rooted, &rootedByte, 1) == 1 && rootedByte == 'x');
    Require(sceKernelClose(rooted) == 0);
    FileStat rootedStatus{};
    Require(fstatat_nid_postfix(top, rootedRelative.c_str(), &rootedStatus, 0) == 0 && rootedStatus.st_size == 1);
    Require(chdir_nid_postfix(guestRoot.c_str()) == 0);
    Require(fchdir_nid_postfix(top) == 0 && chroot_nid_postfix(".") == 0);
    Require(getcwd_nid_postfix(directoryPath, sizeof(directoryPath)) == directoryPath && std::strcmp(directoryPath, "/") == 0);
    Require(sceKernelClose(top) == 0);
    Require(chroot_nid_postfix("/") == 0 && chroot_nid_postfix("/..") == 0 && chroot_nid_postfix("//./") == 0);
    Require(chdir_nid_postfix(guestRoot.c_str()) == 0);
    Require(chroot_nid_postfix("..") == 0 && chroot_nid_postfix("../..") == 0);
    Require(getcwd_nid_postfix(directoryPath, sizeof(directoryPath)) == directoryPath && guestRoot == directoryPath);
    Require(ChrootThrows("."));
    for (const auto& path : {std::string("file.txt"), chrootFile, "/../../.." + chrootFile, "../.." + chrootFile}) {
        const int opened = sceKernelOpen(path.c_str(), SCE_KERNEL_O_RDONLY, 0);
        char byte = 0;
        Require(opened >= 0 && sceKernelRead(opened, &byte, 1) == 1 && byte == 'x');
        Require(sceKernelClose(opened) == 0);
    }
    Require(chdir_nid_postfix("/") == 0);
    Require(getcwd_nid_postfix(directoryPath, sizeof(directoryPath)) == directoryPath && std::strcmp(directoryPath, "/") == 0);
    Require(readlink_nid_postfix(file.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(lchflags_nid_postfix(file.c_str(), 0) == 0);
    Require(lchflags_nid_postfix(nullptr, 0) == -1 && Error() == 14);
    Require(lchflags_nid_postfix("", 0) == -1 && Error() == 2);
    Require(lchflags_nid_postfix((root / "missing.bin").string().c_str(), 0) == -1 && Error() == 2);
    Require(lchflags_nid_postfix((file + "/child").c_str(), 0) == -1 && Error() == 20);
    Require(lchflags_nid_postfix(file.c_str(), 0x20) == -1 && Error() == 45);
    Require(lchflags_nid_postfix(file.c_str(), 0x200000) == -1 && Error() == 1);
    Require(lchflags_nid_postfix(file.c_str(), 0x20000) == -1 && Error() == 1);
    Require(lchflags_nid_postfix(file.c_str(), 0x2 | 0x40000) == -1 && Error() == 1);
    Require(lchflags_nid_postfix(file.c_str(), 0x40000 | 0x20) == -1 && Error() == 45);
    const auto symbolic = (root / "symbolic").string();
    const int created = symlink_nid_postfix("original.bin", symbolic.c_str());
    if (created == 0) {
        const auto dangling = (root / "dangling").string();
#ifdef _WIN32
        Require((GetFileAttributesW(std::filesystem::path(symbolic).wstring().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        Require(symlink_nid_postfix("original.bin", symbolic.c_str()) == -1 && Error() == 17);
        Require(symlink_nid_postfix("missing.bin", dangling.c_str()) == 0);
        Require((GetFileAttributesW(std::filesystem::path(dangling).wstring().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
        Require(symlink_nid_postfix("missing.bin", dangling.c_str()) == -1 && Error() == 17);
        Require(readlink_nid_postfix(symbolic.c_str(), buffer, sizeof(buffer)) == 12 && std::memcmp(buffer, "original.bin", 12) == 0);
        Require(readlink_nid_postfix(dangling.c_str(), buffer, sizeof(buffer)) == 11 && std::memcmp(buffer, "missing.bin", 11) == 0);
        const auto nested = (root / "nested").string();
        Require(symlink_nid_postfix("sub/target.txt", nested.c_str()) == 0);
        std::memset(buffer, '#', sizeof(buffer));
        Require(readlink_nid_postfix(nested.c_str(), buffer, sizeof(buffer)) == 14);
        Require(std::memcmp(buffer, "sub/target.txt", 14) == 0 && buffer[14] == '#');
        Require(readlink_nid_postfix(nested.c_str(), buffer, 3) == 3 && std::memcmp(buffer, "sub", 3) == 0);
        Require(readlink_nid_postfix(nested.c_str(), nullptr, 0) == 0);
        Require(readlink_nid_postfix(nested.c_str(), nullptr, sizeof(buffer)) == -1 && Error() == 14);
        const auto accented = (root / "accented").string();
        Require(symlink_nid_postfix("a\xc3\xa7\xc3\xa3o.bin", accented.c_str()) == 0);
        Require(readlink_nid_postfix(accented.c_str(), buffer, sizeof(buffer)) == 10 && std::memcmp(buffer, "a\xc3\xa7\xc3\xa3o.bin", 10) == 0);
        Require(std::filesystem::create_directory(root / "sub"));
        const auto directoryLink = (root / "directory-link").string();
        Require(symlink_nid_postfix("sub", directoryLink.c_str()) == 0);
        Require(readlink_nid_postfix(directoryLink.c_str(), buffer, sizeof(buffer)) == 3 && std::memcmp(buffer, "sub", 3) == 0);
        const auto absolute = std::filesystem::absolute(root / "absolute");
        Require(CreateSymbolicLinkW(absolute.wstring().c_str(), std::filesystem::absolute(original).wstring().c_str(),
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0);
        char absoluteBuffer[512];
        std::memset(absoluteBuffer, '#', sizeof(absoluteBuffer));
        const auto absoluteLength = readlink_nid_postfix((root / "absolute").string().c_str(), absoluteBuffer, sizeof(absoluteBuffer));
        const bool absoluteFits = absoluteLength > 0 && static_cast<std::size_t>(absoluteLength) < sizeof(absoluteBuffer) &&
            absoluteBuffer[absoluteLength] == '#';
        const std::string absoluteTarget = absoluteFits ? std::string(absoluteBuffer, static_cast<std::size_t>(absoluteLength)) : std::string();
        std::error_code absoluteError;
        const bool absoluteMatches = absoluteFits && absoluteTarget.find('?') == std::string::npos &&
            std::filesystem::equivalent(absoluteTarget, original, absoluteError) && !absoluteError;
        if (!absoluteMatches)
            std::fprintf(stderr, "absolute link returned %lld bytes\n", static_cast<long long>(absoluteLength));
        Require(absoluteMatches);
#else
        Require(std::filesystem::is_symlink(std::filesystem::symlink_status(symbolic)));
        Require(readlink_nid_postfix(symbolic.c_str(), buffer, sizeof(buffer)) == 12 && std::memcmp(buffer, "original.bin", 12) == 0);
        Require(std::filesystem::file_size(symbolic) == std::filesystem::file_size(original));
        Require(symlink_nid_postfix("original.bin", symbolic.c_str()) == -1 && Error() == 17);
        Require(symlink_nid_postfix("missing.bin", dangling.c_str()) == 0);
        Require(readlink_nid_postfix(dangling.c_str(), buffer, sizeof(buffer)) == 11 && !std::filesystem::exists(dangling));
        Require(symlink_nid_postfix("missing.bin", dangling.c_str()) == -1 && Error() == 17);
#endif
        Require(lchflags_nid_postfix(dangling.c_str(), 0) == 0);
        Require(lchflags_nid_postfix(symbolic.c_str(), 0) == 0);
        Require(lchflags_nid_postfix(dangling.c_str(), 0x20) == -1 && Error() == 45);
        Require(lchflags_nid_postfix(dangling.c_str(), 0x200000) == -1 && Error() == 1);
    } else {
        Require(created == -1 && Error() == 1);
        std::fprintf(stderr, "symbolic links unavailable: the symlink success cases not tested\n");
    }
    Require(symlink_nid_postfix("original.bin", (root / "missing" / "symbolic").string().c_str()) == -1 && Error() == 2);
    Require(symlink_nid_postfix(nullptr, symbolic.c_str()) == -1 && Error() == 14);
    Require(symlink_nid_postfix("original.bin", "") == -1 && Error() == 2);
    CheckReservedNameInDirectoryDescriptor(root);
    CheckSymlinkTargetRestrictions(root);
    const int base = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(base >= 0);
    CheckUnreadablePaths(file, base);
    const int relative = openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_RDONLY);
    char byte = 0;
    Require(relative >= 0 && sceKernelRead(relative, &byte, 1) == 1 && byte == 'x');
    Require(sceKernelClose(relative) == 0);
    const int made = openat_nid_postfix(base, "made.bin", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0644);
    Require(made >= 0 && std::filesystem::is_regular_file(root / "made.bin"));
    Require(sceKernelClose(made) == 0);
    Require(openat_nid_postfix(base, "made.bin", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0644) == -1 && Error() == 17);
    Require(openat_nid_postfix(base, "missing.bin", SCE_KERNEL_O_RDONLY) == -1 && Error() == 2);
    Require(openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_ACCMODE) == -1 && Error() == 22);
    Require(openat_nid_postfix(base, "absent.bin", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_DIRECTORY, 0644) == -1 && Error() == 22);
    Require(openat_nid_postfix(base, "absent.bin", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_DIRECTORY, 0644) == -1 && Error() == 2);
    Require(!std::filesystem::exists(root / "absent.bin"));
    Require(openat_nid_postfix(base, nullptr, SCE_KERNEL_O_ACCMODE) == -1 && Error() == 22);
    Require(openat_nid_postfix(base, "", SCE_KERNEL_O_ACCMODE) == -1 && Error() == 22);
    Require(openat_nid_postfix(9999, "", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL | SCE_KERNEL_O_DIRECTORY, 0644) == -1 && Error() == 22);
    Require(openat_nid_postfix(-100, nullptr, SCE_KERNEL_O_ACCMODE) == -1 && Error() == 22);
    const auto guestFile = "/" + root.filename().string() + "/file.txt";
    const int absolute = openat_nid_postfix(-1, guestFile.c_str(), SCE_KERNEL_O_RDONLY);
    Require(absolute >= 0 && sceKernelClose(absolute) == 0);
    const int current = openat_nid_postfix(-100, file.c_str(), SCE_KERNEL_O_RDONLY);
    Require(current >= 0 && sceKernelClose(current) == 0);
    const int plain = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(plain >= 0);
    Require(openat_nid_postfix(plain, "file.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 20);
    const int aliased = _openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_RDONLY);
    byte = 0;
    Require(aliased >= 0 && sceKernelRead(aliased, &byte, 1) == 1 && byte == 'x');
    Require(sceKernelClose(aliased) == 0);
    constexpr int sharedNonblocking = SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_NONBLOCK;
    const int lockedAt = openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_EXLOCK);
    Require(lockedAt >= 0);
    Require(openat_nid_postfix(base, "file.txt", sharedNonblocking) == -1 && Error() == 35);
    Require(_openat_nid_postfix(base, "file.txt", sharedNonblocking) == -1 && Error() == 35);
    Require(sceKernelClose(lockedAt) == 0);
    const int sharedAt = openat_nid_postfix(base, "file.txt", sharedNonblocking);
    const int otherSharedAt = _openat_nid_postfix(base, "file.txt", sharedNonblocking);
    Require(sharedAt >= 0 && otherSharedAt >= 0);
    Require(openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_EXLOCK | SCE_KERNEL_O_NONBLOCK) == -1 && Error() == 35);
    Require(sceKernelClose(sharedAt) == 0 && sceKernelClose(otherSharedAt) == 0);
    const int aliasMade = _openat_nid_postfix(base, "alias.bin", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0600);
    Require(aliasMade >= 0 && sceKernelClose(aliasMade) == 0 && std::filesystem::is_regular_file(root / "alias.bin"));
#ifndef _WIN32
    Require((std::filesystem::status(root / "alias.bin").permissions() & std::filesystem::perms::all) ==
        (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
    const int aliasWritten = _openat_nid_postfix(base, "alias.bin", SCE_KERNEL_O_WRONLY);
    Require(aliasWritten >= 0 && sceKernelClose(aliasWritten) == 0);
    Require(_openat_nid_postfix(base, "alias.bin", SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0600) == -1 && Error() == 17);
    Require(_openat_nid_postfix(base, "file.txt", SCE_KERNEL_O_ACCMODE) == -1 && Error() == 22);
    Require(_openat_nid_postfix(-1, "file.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 9);
    Require(_openat_nid_postfix(plain, "file.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 20);
    Require(readlinkat_nid_postfix(base, "file.txt", buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(base, "missing.bin", buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(readlinkat_nid_postfix(base, "file.txt/child", buffer, sizeof(buffer)) == -1 && Error() == 20);
    Require(readlinkat_nid_postfix(plain, "file.txt", buffer, sizeof(buffer)) == -1 && Error() == 20);
    Require(readlinkat_nid_postfix(-1, "file.txt", buffer, sizeof(buffer)) == -1 && Error() == 9);
    Require(readlinkat_nid_postfix(base, nullptr, buffer, sizeof(buffer)) == -1 && Error() == 14);
    Require(readlinkat_nid_postfix(base, "", buffer, sizeof(buffer)) == -1 && Error() == 2);
    Require(readlinkat_nid_postfix(-1, guestFile.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(readlinkat_nid_postfix(-100, file.c_str(), buffer, sizeof(buffer)) == -1 && Error() == 22);
    Require(mkdirat_nid_postfix(base, "dir", 0700) == 0 && std::filesystem::is_directory(root / "dir"));
    Require(mkdirat_nid_postfix(base, "dir", 0700) == -1 && Error() == 17);
    Require(mkdirat_nid_postfix(base, "file.txt", 0700) == -1 && Error() == 17);
    Require(mkdirat_nid_postfix(base, "missing/child", 0700) == -1 && Error() == 2);
    Require(mkdirat_nid_postfix(base, "file.txt/child", 0700) == -1 && Error() == 20);
    Require(mkdirat_nid_postfix(base, "slash_dir/", 0700) == 0 && std::filesystem::is_directory(root / "slash_dir"));
    const auto guestSubdir = "/" + root.filename().string() + "/abs_dir";
    Require(mkdirat_nid_postfix(-1, guestSubdir.c_str(), 0700) == 0 && std::filesystem::is_directory(root / "abs_dir"));
    const auto cwdDir = (root / "cwd_dir").string();
    Require(mkdirat_nid_postfix(-100, cwdDir.c_str(), 0700) == 0 && std::filesystem::is_directory(root / "cwd_dir"));
    Require(mkdirat_nid_postfix(plain, "child", 0700) == -1 && Error() == 20);
    Require(mkdirat_nid_postfix(-1, "child", 0700) == -1 && Error() == 9);
    Require(mkdirat_nid_postfix(base, nullptr, 0700) == -1 && Error() == 14);
    Require(mkdirat_nid_postfix(base, "", 0700) == -1 && Error() == 2);
    const std::string longName(256, 'a');
    Require(mkdirat_nid_postfix(base, longName.c_str(), 0700) == -1 && Error() == 63);
    Require(mkdirat_nid_postfix(base, "dir/../dotdot_dir", 0700) == 0 && std::filesystem::is_directory(root / "dotdot_dir"));
#ifdef _WIN32
    for (const DWORD linkFlags : {DWORD(0), DWORD(SYMBOLIC_LINK_FLAG_DIRECTORY)}) {
        const auto loopLink = root / "mkdirat_loop";
        if (CreateSymbolicLinkW(loopLink.c_str(), L"mkdirat_loop", linkFlags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) == 0) {
            Require(GetLastError() == ERROR_PRIVILEGE_NOT_HELD);
            std::fprintf(stderr, "symbolic links unavailable: the mkdirat loop case not tested\n");
            break;
        }
        Require(mkdirat_nid_postfix(base, "mkdirat_loop/child", 0700) == -1 && Error() == 62);
        Require(mkdirat_nid_postfix(base, "mkdirat_loop", 0700) == -1 && Error() == 17);
        Require((linkFlags != 0 ? RemoveDirectoryW(loopLink.c_str()) : DeleteFileW(loopLink.c_str())) != 0);
    }
#endif
    Require(unlinkat_nid_postfix(plain, "file.txt", 0) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(-1, "file.txt", 0) == -1 && Error() == 9);
    Require(sceKernelClose(plain) == 0);
    Require(unlinkat_nid_postfix(base, "file.txt", 1) == -1 && Error() == 22);
    Require(unlinkat_nid_postfix(base, nullptr, 1) == -1 && Error() == 22);
    Require(unlinkat_nid_postfix(base, nullptr, 0) == -1 && Error() == 14);
    Require(unlinkat_nid_postfix(base, "", 0) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(base, "missing.bin", 0) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(base, "missing.bin", 0x800) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(base, "missing/child", 0) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(base, "file.txt/child", 0) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(base, "file.txt/child", 0x800) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(base, "file.txt/", 0) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(base, longName.c_str(), 0) == -1 && Error() == 63);
    Require(unlinkat_nid_postfix(base, "file.txt", 0x800) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(base, ".", 0x800) == -1 && Error() == 22);
    Require(unlinkat_nid_postfix(base, "..", 0x800) == -1 && Error() == 22);
    Require(unlinkat_nid_postfix(base, ".", 0) == -1 && Error() == 1);
    Require(unlinkat_nid_postfix(base, "..", 0) == -1 && Error() == 1);
    std::filesystem::create_directory(root / "usub");
    Require(unlinkat_nid_postfix(base, "usub/.", 0) == -1 && Error() == 1);
    Require(unlinkat_nid_postfix(base, "usub/..", 0) == -1 && Error() == 1);
    Require(unlinkat_nid_postfix(base, "usub/.", 0x800) == -1 && Error() == 22);
    Require(unlinkat_nid_postfix(base, "missing/.", 0) == -1 && Error() == 2);
    Require(unlinkat_nid_postfix(base, "file.txt/.", 0) == -1 && Error() == 20);
    Require(unlinkat_nid_postfix(base, "usub", 0) == -1 && Error() == 1);
    std::filesystem::create_directory(root / "nonempty");
    { std::ofstream out(root / "nonempty" / "f.bin"); out << 'x'; }
    Require(unlinkat_nid_postfix(base, "nonempty", 0x800) == -1 && Error() == 66);
#ifdef _WIN32
    const auto fullJunctionTarget = root / "junction-full-target";
    Require(std::filesystem::create_directory(fullJunctionTarget));
    { std::ofstream out(fullJunctionTarget / "inside.txt"); out << 'x'; }
    const auto fullJunctionCommand = L"cmd /c mklink /J \"" + (root / "junction-full").wstring() + L"\" \"" + std::filesystem::absolute(fullJunctionTarget).wstring() + L"\"";
    Require(_wsystem(fullJunctionCommand.c_str()) == 0);
    Require(unlinkat_nid_postfix(base, "junction-full", 0x800) == -1 && Error() == 20);
    Require(std::filesystem::is_regular_file(fullJunctionTarget / "inside.txt"));
    Require(unlinkat_nid_postfix(base, "junction-full", 0) == 0);
    Require(!std::filesystem::exists(std::filesystem::symlink_status(root / "junction-full")));
    Require(std::filesystem::is_regular_file(fullJunctionTarget / "inside.txt"));
    Require(std::filesystem::remove(fullJunctionTarget / "inside.txt") && std::filesystem::remove(fullJunctionTarget));
    { std::ofstream out(root / "symlink-target.bin"); out << 'x'; }
    const int madeLink = symlink_nid_postfix("symlink-target.bin", (root / "symlink-file").string().c_str());
    if (madeLink == 0) {
        Require(unlinkat_nid_postfix(base, "symlink-file", 0) == 0);
        Require(!std::filesystem::exists(std::filesystem::symlink_status(root / "symlink-file")));
        Require(std::filesystem::is_regular_file(root / "symlink-target.bin"));
        Require(std::filesystem::remove(root / "symlink-target.bin"));
    } else {
        Require(std::filesystem::remove(root / "symlink-target.bin"));
    }
#endif
    Require(unlinkat_nid_postfix(base, "nonempty/f.bin", 0) == 0 && !std::filesystem::exists(root / "nonempty" / "f.bin"));
    Require(unlinkat_nid_postfix(base, "nonempty", 0x800) == 0 && !std::filesystem::exists(root / "nonempty"));
    { std::ofstream out(root / "to_unlink.bin"); out << 'x'; }
    Require(unlinkat_nid_postfix(base, "to_unlink.bin", 0) == 0 && !std::filesystem::exists(root / "to_unlink.bin"));
    { std::ofstream out(root / "dotdot.bin"); out << 'x'; }
    Require(unlinkat_nid_postfix(base, "usub/../dotdot.bin", 0) == 0 && !std::filesystem::exists(root / "dotdot.bin"));
    std::filesystem::create_directory(root / "uslash_sub");
    Require(unlinkat_nid_postfix(base, "uslash_sub/", 0x800) == 0 && !std::filesystem::exists(root / "uslash_sub"));
    Require(unlinkat_nid_postfix(base, "usub", 0x800) == 0 && !std::filesystem::exists(root / "usub"));
    { std::ofstream out(root / "abs.bin"); out << 'x'; }
    const auto guestAbsFile = "/" + root.filename().string() + "/abs.bin";
    Require(unlinkat_nid_postfix(-1, guestAbsFile.c_str(), 0) == 0 && !std::filesystem::exists(root / "abs.bin"));
    std::filesystem::create_directory(root / "unlink_abs_dir");
    const auto guestAbsDir = "/" + root.filename().string() + "/unlink_abs_dir";
    Require(unlinkat_nid_postfix(-1, guestAbsDir.c_str(), 0x800) == 0 && !std::filesystem::exists(root / "unlink_abs_dir"));
    { std::ofstream out(root / "cwd.bin"); out << 'x'; }
    Require(unlinkat_nid_postfix(-100, (root / "cwd.bin").string().c_str(), 0) == 0 && !std::filesystem::exists(root / "cwd.bin"));
    std::filesystem::create_directory(root / "unlink_cwd_dir");
    Require(unlinkat_nid_postfix(-100, (root / "unlink_cwd_dir").string().c_str(), 0x800) == 0 && !std::filesystem::exists(root / "unlink_cwd_dir"));
    Require(openat_nid_postfix(-1, "file.txt", SCE_KERNEL_O_RDONLY) == -1 && Error() == 9);
    Require(openat_nid_postfix(base, nullptr, SCE_KERNEL_O_RDONLY) == -1 && Error() == 14);
    Require(openat_nid_postfix(base, "", SCE_KERNEL_O_RDONLY) == -1 && Error() == 2);
    Require(renameat_nid_postfix(base, nullptr, base, "renamed.txt") == -1 && Error() == 14);
    Require(renameat_nid_postfix(base, "made.bin", base, nullptr) == -1 && Error() == 14);
    Require(renameat_nid_postfix(base, "", base, "renamed.txt") == -1 && Error() == 2);
    Require(renameat_nid_postfix(base, "made.bin", base, "") == -1 && Error() == 2);
    const int bad = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(bad >= 0);
    Require(renameat_nid_postfix(-1, "made.bin", base, "renamed.txt") == -1 && Error() == 9);
    Require(renameat_nid_postfix(base, "made.bin", -1, "renamed.txt") == -1 && Error() == 9);
    Require(renameat_nid_postfix(bad, "made.bin", base, "renamed.txt") == -1 && Error() == 20);
    Require(renameat_nid_postfix(base, "made.bin", bad, "renamed.txt") == -1 && Error() == 20);
    Require(sceKernelClose(bad) == 0);
    const auto longPart = std::string(256, 'y');
    Require(renameat_nid_postfix(base, longPart.c_str(), base, "renamed.txt") == -1 && Error() == 63);
    Require(renameat_nid_postfix(base, "made.bin", base, longPart.c_str()) == -1 && Error() == 63);
    Require(renameat_nid_postfix(base, ".", base, "renamed.txt") == -1 && Error() == 22);
    Require(renameat_nid_postfix(base, "..", base, "renamed.txt") == -1 && Error() == 22);
    Require(renameat_nid_postfix(base, "made.bin", base, ".") == -1 && Error() == 22);
    Require(renameat_nid_postfix(base, "made.bin", base, "..") == -1 && Error() == 22);
    Require(renameat_nid_postfix(base, "missing.bin", base, "renamed.txt") == -1 && Error() == 2);
    Require(renameat_nid_postfix(base, "made.bin", base, "renamed.bin") == 0);
    Require(!std::filesystem::exists(root / "made.bin"));
    Require(std::filesystem::is_regular_file(root / "renamed.bin"));
    Require(renameat_nid_postfix(base, "renamed.bin", base, "renamed.bin") == 0);
    const auto subPath = root / "sub_dir";
    std::filesystem::create_directory(subPath);
    Require(renameat_nid_postfix(base, "renamed.bin", base, "sub_dir") == -1 && Error() == 21);
    Require(renameat_nid_postfix(base, "sub_dir", base, "renamed.bin") == -1 && Error() == 20);
    Require(renameat_nid_postfix(base, "sub_dir", base, "sub_renamed") == 0);
    Require(!std::filesystem::exists(subPath));
    Require(std::filesystem::is_directory(root / "sub_renamed"));
    const int subFd = sceKernelOpen((root / "sub_renamed").string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(subFd >= 0);
    Require(renameat_nid_postfix(base, "renamed.bin", subFd, "nested.bin") == 0);
    Require(!std::filesystem::exists(root / "renamed.bin"));
    Require(std::filesystem::is_regular_file(root / "sub_renamed" / "nested.bin"));
    Require(renameat_nid_postfix(base, "sub_renamed", subFd, "child") == -1 && Error() == 22);
    const auto otherDir = root / "other_dir";
    std::filesystem::create_directory(otherDir);
    { std::ofstream stream(otherDir / "item.txt"); }
    Require(renameat_nid_postfix(base, "sub_renamed", base, "other_dir") == -1 && Error() == 66);
    Require(renameat_nid_postfix(subFd, "nested.bin/", base, "back.bin") == -1 && Error() == 20);
    Require(renameat_nid_postfix(subFd, "nested.bin", base, "nonexistent/") == -1 && Error() == 20);
    Require(renameat_nid_postfix(subFd, "nested.bin", base, "made.bin") == 0);
    Require(std::filesystem::is_regular_file(root / "made.bin"));
    Require(sceKernelClose(subFd) == 0);
    Require(renameat_nid_postfix(-100, (root / "made.bin").string().c_str(), -100, (root / "final.bin").string().c_str()) == 0);
    Require(std::filesystem::is_regular_file(root / "final.bin"));
    Require(fchmodat_nid_postfix(base, "file.txt", 0600, 0x0200) == 0);
    Require(fchmodat_nid_postfix(-100, (root / "file.txt").string().c_str(), 0644, 0) == 0);
#ifndef _WIN32
    Require((std::filesystem::status(root / "file.txt").permissions() & std::filesystem::perms::all) ==
        (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write | std::filesystem::perms::group_read | std::filesystem::perms::others_read));
    Require(fchmodat_nid_postfix(-100, (root / "file.txt").string().c_str(), 07777, 0) == 0);
    Require((std::filesystem::status(root / "file.txt").permissions() &
        (std::filesystem::perms::set_uid | std::filesystem::perms::set_gid | std::filesystem::perms::sticky_bit)) == std::filesystem::perms::none);
#endif
    Require(fchmodat_nid_postfix(base, "missing.bin", 0600, 0) == -1 && Error() == 2);
    Require(fchmodat_nid_postfix(base, nullptr, 0600, 0) == -1 && Error() == 14);
    Require(fchmodat_nid_postfix(base, "", 0600, 0) == -1 && Error() == 2);
    Require(fchmodat_nid_postfix(base, "file.txt", 0600, 0x4000) == -1 && Error() == 22);
    Require(fchmodat_nid_postfix(-1, "file.txt", 0600, 0) == -1 && Error() == 9);
#ifndef _WIN32
    Require(symlink_nid_postfix("loop", (root / "loop").string().c_str()) == 0);
    Require(fchmodat_nid_postfix(base, "loop/x", 0600, 0) == -1 && Error() == 62);
    Require(fchmodat_nid_postfix(base, longName.c_str(), 0600, 0) == -1 && Error() == 63);
#endif
    const auto modeFile = (root / "file.txt").string();
#ifndef _WIN32
    const auto ownerOnly = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;
    const auto readable = ownerOnly | std::filesystem::perms::group_read | std::filesystem::perms::others_read;
#endif
    Require(lchmod_nid_postfix(modeFile.c_str(), 0600) == 0);
#ifndef _WIN32
    Require((std::filesystem::status(modeFile).permissions() & std::filesystem::perms::all) == ownerOnly);
#endif
    Require(lchmod_nid_postfix(guestFile.c_str(), 0100644) == 0);
#ifndef _WIN32
    Require((std::filesystem::status(modeFile).permissions() & std::filesystem::perms::all) == readable);
#endif
    Require(lchmod_nid_postfix((root / "missing.bin").string().c_str(), 0600) == -1 && Error() == 2);
    Require(lchmod_nid_postfix(nullptr, 0600) == -1 && Error() == 14);
    Require(lchmod_nid_postfix("", 0600) == -1 && Error() == 2);
#ifndef _WIN32
    Require(lchmod_nid_postfix((root / "loop" / "x").string().c_str(), 0600) == -1 && Error() == 62);
    Require(lchmod_nid_postfix((root / longName).string().c_str(), 0600) == -1 && Error() == 63);
    const auto modeLink = (root / "mode-link.txt").string();
    Require(symlink_nid_postfix("file.txt", modeLink.c_str()) == 0);
    Require(lchmod_nid_postfix(modeLink.c_str(), 0600) == 0);
    Require((std::filesystem::status(modeFile).permissions() & std::filesystem::perms::all) == readable);
    Require(RemoveSymlink(modeLink));
#endif
    const auto ownLink = (root / "own-mode-link.txt").string();
    const auto movedLink = (root / "moved-mode-link.txt").string();
    if (symlink_nid_postfix("file.txt", ownLink.c_str()) == 0) {
        const auto linkMode = [](const std::string& path) {
            FileStat status{};
            Require(lstat_nid_postfix(path.c_str(), &status) == 0);
            return static_cast<unsigned>(status.st_mode);
        };
        FileStat target{};
        Require(stat_nid_postfix(modeFile.c_str(), &target) == 0);
        const auto initial = linkMode(ownLink);
        Require(lchmod_nid_postfix(ownLink.c_str(), 07640) == 0 && linkMode(ownLink) == 0120640);
        Require(fchmodat_nid_postfix(base, "own-mode-link.txt", 0400, 0x0200) == 0 && linkMode(ownLink) == 0120400);
        FileStat listed{};
        Require(fstatat_nid_postfix(base, "own-mode-link.txt", &listed, 0x0200) == 0 && listed.st_mode == 0120400);
        FileStat followed{};
        Require(stat_nid_postfix(ownLink.c_str(), &followed) == 0 && followed.st_mode == target.st_mode);
        std::filesystem::rename(ownLink, movedLink);
        Require(linkMode(movedLink) == 0120400);
        const KernelTimeval past[2]{{1000000000, 0}, {1000000000, 0}};
        Require(lutimes_nid_postfix(movedLink.c_str(), past) == 0 && linkMode(movedLink) == 0120400);
        Require(RemoveSymlink(movedLink));
        Require(symlink_nid_postfix("file.txt", ownLink.c_str()) == 0 && linkMode(ownLink) == initial);
        Require(lutimes_nid_postfix(ownLink.c_str(), past) == 0 && linkMode(ownLink) == initial);
        Require(RemoveSymlink(ownLink));
    }
    const auto chmodTarget = (root / "chmod-target.txt").string();
    { std::ofstream file(chmodTarget); file << "x"; }
    const auto chmodLink = (root / "chmod-link.txt").string();
    const auto chmodDangling = (root / "chmod-dangling.txt").string();
    const auto chmodLoopA = (root / "chmod-loop-a").string();
    const auto chmodLoopB = (root / "chmod-loop-b").string();
    if (symlink_nid_postfix("chmod-target.txt", chmodLink.c_str()) == 0) {
        Require(symlink_nid_postfix("chmod-missing.txt", chmodDangling.c_str()) == 0);
        Require(symlink_nid_postfix("chmod-loop-b", chmodLoopA.c_str()) == 0 && symlink_nid_postfix("chmod-loop-a", chmodLoopB.c_str()) == 0);
        const auto writable = [&] {
            FileStat linked{};
            Require(stat_nid_postfix(chmodTarget.c_str(), &linked) == 0);
            return (linked.st_mode & 0222) != 0;
        };
        Require(writable());
        Require(fchmodat_nid_postfix(base, "chmod-link.txt", 0400, 0) == 0 && !writable());
        Require(fchmodat_nid_postfix(-100, chmodLink.c_str(), 0600, 0) == 0 && writable());
        Require(fchmodat_nid_postfix(base, "chmod-dangling.txt", 0600, 0) == -1 && Error() == 2);
        Require(fchmodat_nid_postfix(-100, chmodDangling.c_str(), 0600, 0) == -1 && Error() == 2);
        Require(fchmodat_nid_postfix(base, "chmod-loop-a", 0600, 0) == -1 && Error() == 62);
        Require(fchmodat_nid_postfix(base, "chmod-link.txt/child", 0600, 0) == -1 && Error() == 20);
        Require(RemoveSymlink(chmodLink) && RemoveSymlink(chmodDangling) && RemoveSymlink(chmodLoopA) && RemoveSymlink(chmodLoopB));
    }
    const auto prefixDangling = (root / "prefix-dangling").string();
    const auto prefixLoopA = (root / "prefix-loop-a").string();
    const auto prefixLoopB = (root / "prefix-loop-b").string();
    if (symlink_nid_postfix("prefix-missing", prefixDangling.c_str()) == 0) {
        Require(symlink_nid_postfix("prefix-loop-b", prefixLoopA.c_str()) == 0 && symlink_nid_postfix("prefix-loop-a", prefixLoopB.c_str()) == 0);
        FileStat prefixStatus{};
        char prefixBuffer[16]{};
        const auto belowDangling = prefixDangling + "/child";
        const auto belowLoop = prefixLoopA + "/child";
        Require(stat_nid_postfix(belowDangling.c_str(), &prefixStatus) == -1 && Error() == 2);
        Require(lstat_nid_postfix(belowDangling.c_str(), &prefixStatus) == -1 && Error() == 2);
        Require(chmod_nid_postfix(belowDangling.c_str(), 0600) == -1 && Error() == 2);
        Require(utimes_nid_postfix(belowDangling.c_str(), nullptr) == -1 && Error() == 2);
        Require(unlink_nid_postfix(belowDangling.c_str()) == -1 && Error() == 2);
        Require(open_nid_postfix(belowDangling.c_str(), 0, 0) == -1 && Error() == 2);
        Require(fchmodat_nid_postfix(base, "prefix-dangling/child", 0600, 0) == -1 && Error() == 2);
        Require(readlink_nid_postfix(belowDangling.c_str(), prefixBuffer, sizeof(prefixBuffer)) == -1 && Error() == 2);
        Require(linkat_nid_postfix(-100, belowDangling.c_str(), -100, (root / "prefix-linked").string().c_str(), 0x400) == -1 && Error() == 2);
        Require(stat_nid_postfix(belowLoop.c_str(), &prefixStatus) == -1 && Error() == 62);
        const auto prefixThroughFile = (root / "prefix-through-file").string();
        Require(symlink_nid_postfix("file.txt/x", prefixThroughFile.c_str()) == 0);
        const auto belowThroughFile = prefixThroughFile + "/child";
        Require(stat_nid_postfix(belowThroughFile.c_str(), &prefixStatus) == -1 && Error() == 20);
        Require(chmod_nid_postfix(belowThroughFile.c_str(), 0600) == -1 && Error() == 20);
        Require(fchmodat_nid_postfix(base, "prefix-through-file/child", 0600, 0) == -1 && Error() == 20);
#ifdef _WIN32
        std::filesystem::create_directories(root / "prefix-up" / "deep");
        { std::ofstream file(root / "prefix-up" / "f2"); file << "x"; }
        const auto upDirectory = (root / "prefix-up-link").string();
        const auto upFile = (root / "prefix-up" / "deep" / "pa").string();
        const auto createHostLink = [](const std::string& link, const wchar_t* target, DWORD flags) {
            return CreateSymbolicLinkW(std::filesystem::path(link).c_str(), target, flags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
        };
        Require(createHostLink(upDirectory, L"prefix-up\\deep", SYMBOLIC_LINK_FLAG_DIRECTORY) && createHostLink(upFile, L"..\\f2\\x", 0));
        const auto belowUp = upDirectory + "/pa/child";
        Require(stat_nid_postfix(belowUp.c_str(), &prefixStatus) == -1 && Error() == 20);
        const std::array<std::tuple<const char*, const wchar_t*, DWORD, int>, 7> directoryPrefixes{{
            {"prefix-directory-file", L"file.txt", SYMBOLIC_LINK_FLAG_DIRECTORY, 20},
            {"prefix-directory-through-file", L"file.txt\\sub", SYMBOLIC_LINK_FLAG_DIRECTORY, 20},
            {"prefix-directory-chain", L"prefix-directory-file", SYMBOLIC_LINK_FLAG_DIRECTORY, 20},
            {"prefix-directory-chain-through-file", L"prefix-directory-through-file", SYMBOLIC_LINK_FLAG_DIRECTORY, 20},
            {"prefix-directory-missing", L"prefix-missing", SYMBOLIC_LINK_FLAG_DIRECTORY, 2},
            {"prefix-file-control", L"file.txt", 0, 20},
            {"prefix-directory-control", L"prefix-up\\deep", SYMBOLIC_LINK_FLAG_DIRECTORY, 2}
        }};
        for (const auto& [name, target, flags, expected] : directoryPrefixes) {
            Require(createHostLink((root / name).string(), target, flags));
        }
        Require(access_nid_postfix((root / "prefix-file-control").string().c_str(), 0) == 0);
        Require(access_nid_postfix((root / "prefix-directory-control").string().c_str(), 0) == 0);
        for (const auto& [name, target, flags, expected] : directoryPrefixes) {
            Require(access_nid_postfix((root / name / "child").string().c_str(), 0) == -1 && Error() == expected);
        }
        for (const auto& [name, target, flags, expected] : directoryPrefixes) {
            Require(RemoveSymlink((root / name).string()));
        }
        Require(RemoveSymlink(upFile) && RemoveSymlink(upDirectory));
#endif
        const auto prefixChainEnd = (root / "prefix-chain-end").string();
        const auto prefixChainStart = (root / "prefix-chain-start").string();
        Require(symlink_nid_postfix("file.txt/x", prefixChainEnd.c_str()) == 0);
        Require(symlink_nid_postfix("prefix-chain-end", prefixChainStart.c_str()) == 0);
        const auto belowChain = prefixChainStart + "/child";
        Require(stat_nid_postfix(belowChain.c_str(), &prefixStatus) == -1 && Error() == 20);
        Require(RemoveSymlink(prefixChainStart) && RemoveSymlink(prefixChainEnd));
        Require(RemoveSymlink(prefixThroughFile));
        Require(RemoveSymlink(prefixDangling) && RemoveSymlink(prefixLoopA) && RemoveSymlink(prefixLoopB));
    }
    Require(fchown_nid_postfix(base, 0, 0) == 0);
    Require(fchown_nid_postfix(base, 0xFFFFFFFFu, 0xFFFFFFFFu) == 0);
    Require(fchown_nid_postfix(base, 0, 0xFFFFFFFFu) == 0);
    Require(fchown_nid_postfix(base, 0xFFFFFFFFu, 0) == 0);
    Require(fchown_nid_postfix(-1, 0, 0) == -1 && Error() == 9);
    Require(fchown_nid_postfix(-1, 1, 0) == -1 && Error() == 9);
    Require(fchown_nid_postfix(-1, 0, 1) == -1 && Error() == 9);
    Require(fchown_nid_postfix(-1, 1, 1) == -1 && Error() == 9);
    const int fchownKqueueDescriptor = kqueue_nid_postfix();
    Require(fchownKqueueDescriptor >= 0);
    Require(fchown_nid_postfix(fchownKqueueDescriptor, 0, 0) == -1 && Error() == 22);
    Require(close_nid_postfix(fchownKqueueDescriptor) == 0);
    bool fchownThrew = false;
    try { fchown_nid_postfix(base, 1, 0); } catch (const std::exception&) { fchownThrew = true; }
    Require(fchownThrew);
    fchownThrew = false;
    try { fchown_nid_postfix(base, 0, 1); } catch (const std::exception&) { fchownThrew = true; }
    Require(fchownThrew);
    const int owned = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(owned >= 0);
    FileStat owner{};
    Require(fstat_nid_postfix(owned, &owner) == 0);
    Require(owner.st_uid == static_cast<std::uint32_t>(geteuid_nid_postfix()) && owner.st_gid == static_cast<std::uint32_t>(getegid_nid_postfix()));
    Require(fchown_nid_postfix(owned, owner.st_uid, owner.st_gid) == 0);
    Require(stat_nid_postfix(file.c_str(), &owner) == 0 && owner.st_uid == 0 && owner.st_gid == 0);
    Require(fstat_nid_postfix(base, &owner) == 0 && owner.st_uid == 0 && owner.st_gid == 0);
    Require(sceKernelClose(owned) == 0);
    FileStat stat{};
    Require(fstatat_nid_postfix(base, "file.txt", &stat, 0) == 0 && (stat.st_mode & 0170000) == 0100000 && stat.st_size == 1);
    Require(fstatat_nid_postfix(base, "other_dir", &stat, 0) == 0 && (stat.st_mode & 0170000) == 0040000);
    Require(fstatat_nid_postfix(base, "other_dir/", &stat, 0) == 0 && (stat.st_mode & 0170000) == 0040000);
    Require(fstatat_nid_postfix(base, "file.txt/", &stat, 0) == -1 && Error() == 20);
    Require(fstatat_nid_postfix(base, "file.txt", &stat, 0x0200) == 0 && (stat.st_mode & 0170000) == 0100000);
    Require(fstatat_nid_postfix(-100, file.c_str(), &stat, 0) == 0 && stat.st_size == 1);
    Require(fstatat_nid_postfix(-1, guestFile.c_str(), &stat, 0) == 0 && stat.st_size == 1);
    Require(fstatat_nid_postfix(base, "missing.bin", &stat, 0) == -1 && Error() == 2);
    Require(fstatat_nid_postfix(base, "missing.bin", &stat, 0x0200) == -1 && Error() == 2);
    Require(fstatat_nid_postfix(base, nullptr, &stat, 0) == -1 && Error() == 14);
    Require(fstatat_nid_postfix(base, "", &stat, 0) == -1 && Error() == 2);
    Require(fstatat_nid_postfix(base, "file.txt", nullptr, 0) == -1 && Error() == 14);
    Require(fstatat_nid_postfix(base, "file.txt", nullptr, 0x0200) == -1 && Error() == 14);
    Require(fstatat_nid_postfix(base, "missing.bin", nullptr, 0x0200) == -1 && Error() == 2);
    Require(fstatat_nid_postfix(base, "file.txt", reinterpret_cast<FileStat*>(0x800000000000), 0) == -1 && Error() == 14);
    Require(fstatat_nid_postfix(base, "file.txt", reinterpret_cast<FileStat*>(0x800000000000), 0x0200) == -1 && Error() == 14);
    Require(fstatat_nid_postfix(base, "file.txt", &stat, 0x4000) == -1 && Error() == 22);
    Require(fstatat_nid_postfix(-1, "file.txt", &stat, 0) == -1 && Error() == 9);
    const int notDirectory = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(notDirectory >= 0);
    Require(fstatat_nid_postfix(notDirectory, "file.txt", &stat, 0) == -1 && Error() == 20);
    Require(sceKernelClose(notDirectory) == 0);
    CheckDirectoryDescriptorRootClamp();
    CheckDirectoryDescriptorApp0Alias();
    CheckDirectoryDescriptorTrailingAlias();
#ifndef _WIN32
    CheckDirectoryDescriptorSymlinkParent();
#endif
    CheckDirectoryDescriptorResolveErrors();
    CheckDirectoryDescriptorShadowedRoot();
    CheckDirectoryDescriptorReverseAlias();
    CheckDirectoryDescriptorChildAlias();
    CheckDirectoryDescriptorAliasRemap();
    CheckSupersededMountGrantDenied();
#ifndef _WIN32
    CheckDirectoryDescriptorAmbiguousCase();
    CheckDirectoryDescriptorSearchPermission();
    CheckGuestRootDescriptorSearchPermission();
    CheckGuestRootDescriptorDiscardedSearchPermission();
    CheckDirectoryDescriptorAnchoredSearchPermission();
#endif
#ifdef _WIN32
    CheckDirectoryDescriptorAnchoredFileParent();
    CheckDirectoryDescriptorCaseFoldedAlias();
#endif
#ifndef _WIN32
    CheckDirectoryDescriptorSymlinkAnchoredParent();
    CheckDirectoryDescriptorAnchoredSymlinkParent();
    CheckOrdinarySymlinkParent();
#endif
#ifndef _WIN32
    Require(symlink_nid_postfix("file.txt", (root / "link.txt").string().c_str()) == 0);
    Require(fstatat_nid_postfix(base, "link.txt", &stat, 0) == 0 && (stat.st_mode & 0170000) == 0100000 && stat.st_size == 1);
    Require(fstatat_nid_postfix(base, "link.txt", &stat, 0x0200) == 0 && (stat.st_mode & 0170000) == 0120000);
#endif
    Require(sceKernelClose(base) == 0);
#ifdef _WIN32
    const auto junctionTarget = root / "junction-target";
    const auto junction = root / "junction";
    Require(std::filesystem::create_directory(junctionTarget));
    const auto junctionCommand = L"cmd /c mklink /J \"" + junction.wstring() + L"\" \"" + std::filesystem::absolute(junctionTarget).wstring() + L"\"";
    Require(_wsystem(junctionCommand.c_str()) == 0);
    char junctionBuffer[512];
    std::memset(junctionBuffer, '#', sizeof(junctionBuffer));
    const auto junctionLength = readlink_nid_postfix(junction.string().c_str(), junctionBuffer, sizeof(junctionBuffer));
    Require(junctionLength > 0 && static_cast<std::size_t>(junctionLength) < sizeof(junctionBuffer) && junctionBuffer[junctionLength] == '#');
    const std::string junctionText(junctionBuffer, static_cast<std::size_t>(junctionLength));
    std::error_code junctionError;
    Require(junctionText.find('?') == std::string::npos && std::filesystem::equivalent(junctionText, junctionTarget, junctionError) && !junctionError);
    Require(std::filesystem::remove(junction) && std::filesystem::remove(junctionTarget));
#endif
    if (created == 0) {
        const auto throughLink = (root / "through-link.bin").string();
        Require(link_nid_postfix(symbolic.c_str(), throughLink.c_str()) == 0);
#ifdef _WIN32
        Require((GetFileAttributesW(std::filesystem::path(throughLink).c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) == 0);
#else
        Require(!std::filesystem::is_symlink(std::filesystem::symlink_status(throughLink)));
#endif
        Require(std::filesystem::equivalent(throughLink, original) && std::filesystem::hard_link_count(original) == 2);
        Require(std::filesystem::remove(throughLink) && std::filesystem::hard_link_count(original) == 1);
        Require(link_nid_postfix((root / "dangling").string().c_str(), throughLink.c_str()) == -1 && Error() == 2);
        const auto dotLink = (root / "dot-link").string();
        Require(symlink_nid_postfix(".", dotLink.c_str()) == 0);
        Require(link_nid_postfix(dotLink.c_str(), throughLink.c_str()) == -1 && Error() == 1);
#ifdef _WIN32
        Require(symlink_nid_postfix("loop-b", (root / "loop-a").string().c_str()) == 0);
        Require(symlink_nid_postfix("loop-a", (root / "loop-b").string().c_str()) == 0);
        Require(link_nid_postfix((root / "loop-a").string().c_str(), throughLink.c_str()) == -1 && Error() == 62);
#endif
        Require(!std::filesystem::exists(std::filesystem::symlink_status(throughLink)));
    }
    RemoveTree(root);
    std::error_code teardownError;
    std::filesystem::current_path(fixture.parent_path(), teardownError);
    Require(!teardownError);
    Require(std::filesystem::remove_all(fixture) != 0);
    return 0;
}
