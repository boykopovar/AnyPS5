#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#ifdef _WIN32
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#include <io.h>
#else
#include <cstdlib>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

static void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(std::string(message) + " (guest errno=" + std::to_string(*__error_nid_postfix()) + ")");
}

static void RequireError(int result, int error, const char* message) {
    Require(result == -1, message);
    Require(*__error_nid_postfix() == error, message);
}

#ifndef _WIN32
static int InheritedChild(int descriptor, bool expectedAnonymous) {
    if (!File::IsPhysicalSharedMemoryDescriptor_nid_no_patch(descriptor)) return 10;
    if (File::IsAnonymousPhysicalSharedMemoryDescriptor_nid_no_patch(descriptor) != expectedAnonymous) return 11;
    int value = -1;
    if (ioctl_nid_postfix(descriptor, 0x4004a200, &value) != 0 || value != (expectedAnonymous ? 1 : 0)) return 12;
    FileStat info{};
    if (fstat_nid_disambig1_nid_postfix(descriptor, &info) != 0) return 13;
    if ((info.st_mode & 0x9000) != 0x9000) return 14;
    char buffer[8]{};
    if (read_nid_postfix(descriptor, buffer, sizeof(buffer)) != -1 || *__error_nid_postfix() != 45) return 15;
    if (write_nid_postfix(descriptor, buffer, sizeof(buffer)) != -1 || *__error_nid_postfix() != 45) return 16;
    if (pread_nid_postfix(descriptor, buffer, sizeof(buffer), 0) != -1 || *__error_nid_postfix() != 45) return 17;
    return 0;
}
#endif

static const char* const anonymous = reinterpret_cast<const char*>(1);

static bool HostStoresPermissions(int descriptor) {
#ifdef _WIN32
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    return handle != INVALID_HANDLE_VALUE && File::WindowsPermissions::HoldsExtendedAttributes(handle);
#else
    (void)descriptor;
    return true;
#endif
}

static void CheckStat(int descriptor, std::int64_t size, std::int64_t blocks) {
    FileStat info{};
    Require(fstat_nid_disambig1_nid_postfix(descriptor, &info) == 0, "fstat failed");
    Require(info.st_size == size, "unexpected size");
    Require(info.st_blocks == blocks, "unexpected block count");
    Require(info.st_blksize == 0x4000, "unexpected blksize");
    Require((info.st_mode & 0x9000) == 0x9000, "unexpected mode type");
    Require(info.st_nlink == 0, "unexpected link count");
}

static void RunAnonymous() {
    *__error_nid_postfix() = 73;
    const int descriptor = physhm_open_nid_postfix(anonymous, 0x202, 0600, 0);
    Require(descriptor >= 0, "anonymous open failed");
    Require(*__error_nid_postfix() == 73, "successful open changed guest errno");
    Require((fcntl_nid_postfix(descriptor, 1) & 1) != 0, "descriptor is not close-on-exec");
    Require(ioctl_nid_postfix(descriptor, 0x20006602, nullptr) == 0, "FIONCLEX failed");
    Require((fcntl_nid_postfix(descriptor, 1) & 1) == 0, "FIONCLEX did not clear close-on-exec");
    Require(ioctl_nid_postfix(descriptor, 0x20006601, nullptr) == 0, "FIOCLEX failed");
    Require((fcntl_nid_postfix(descriptor, 1) & 1) != 0, "FIOCLEX did not set close-on-exec");
    CheckStat(descriptor, 0, 0);
    FileStat initial{};
    Require(fstat_nid_disambig1_nid_postfix(descriptor, &initial) == 0, "anonymous mode fstat failed");
    if (HostStoresPermissions(descriptor)) Require((initial.st_mode & 0777) == 0600, "anonymous mode did not apply");
    int value = -1;
    Require(ioctl_nid_postfix(descriptor, 0x4004a200, &value) == 0 && value == 1, "anonymous ioctl query failed");
    RequireError(ioctl_nid_postfix(descriptor, 0x8004667e, &value), 25, "unknown ioctl did not fail with ENOTTY");
    RequireError(ioctl_nid_postfix(descriptor, 0x8004667e, nullptr), 14, "ioctl null input did not fault");
    RequireError(ioctl_nid_postfix(descriptor, 0x4004a200, nullptr), 14, "ioctl null output did not fault");
    RequireError(fchmod_nid_postfix(descriptor, 0600), 45, "fchmod was not refused");
    char buffer[8]{};
    RequireError(static_cast<int>(read_nid_postfix(descriptor, buffer, sizeof(buffer))), 45, "read was not refused");
    RequireError(static_cast<int>(write_nid_postfix(descriptor, buffer, sizeof(buffer))), 45, "write was not refused");
    RequireError(static_cast<int>(pread_nid_postfix(descriptor, buffer, sizeof(buffer), 0)), 45, "pread was not refused");
    RequireError(static_cast<int>(pwrite_nid_disambig1_nid_postfix(descriptor, buffer, sizeof(buffer), 0)), 45, "pwrite was not refused");
    KernelIovec vector{buffer, sizeof(buffer)};
    RequireError(static_cast<int>(readv_nid_postfix(descriptor, &vector, 1)), 45, "readv was not refused");
    RequireError(static_cast<int>(writev_nid_postfix(descriptor, &vector, 1)), 45, "writev was not refused");
    RequireError(static_cast<int>(lseek_nid_postfix(descriptor, 0, 0)), 29, "lseek was not refused with ESPIPE");
    Require(ftruncate_nid_postfix(descriptor, 0x2000) == 0, "growth to one page failed");
    CheckStat(descriptor, 0x4000, 1);
    Require(ftruncate_nid_postfix(descriptor, 0x4000) == 0, "same-size truncate failed");
    Require(ftruncate_nid_postfix(descriptor, 0x10001) == 0, "page-rounded growth failed");
    CheckStat(descriptor, 0x14000, 5);
    RequireError(ftruncate_nid_postfix(descriptor, 0x4000), 45, "shrink was not refused with EOPNOTSUPP");
    CheckStat(descriptor, 0x14000, 5);
    Require(ftruncate_nid_postfix(descriptor, 0x40000) == 0, "growth to sixteen pages failed");
    CheckStat(descriptor, 0x40000, 16);
    RequireError(ftruncate_nid_postfix(descriptor, -1), 22, "negative truncate did not fail with EINVAL");
    RequireError(ftruncate_nid_postfix(descriptor, std::numeric_limits<std::int64_t>::max()), 12, "oversized truncate did not fail with ENOMEM");
    CheckStat(descriptor, 0x40000, 16);
    void* mapped = mmap_nid_postfix(nullptr, 0x4000, 3, 1, descriptor, 0);
    Require(mapped != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)), "mmap failed");
    auto* view = static_cast<volatile char*>(mapped);
    view[0] = 0x5a;
    void* second = mmap_nid_postfix(nullptr, 0x4000, 3, 1, descriptor, 0);
    Require(second != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)), "second mmap failed");
    auto* secondView = static_cast<volatile char*>(second);
    Require(secondView[0] == 0x5a, "shared mapping did not see the write");
    Require(munmap_nid_postfix(const_cast<char*>(view), 0x4000) == 0, "first munmap failed");
    Require(munmap_nid_postfix(const_cast<char*>(secondView), 0x4000) == 0, "second munmap failed");
    Require(close_nid_postfix(descriptor) == 0, "close failed");
    RequireError(physhm_open_nid_postfix(anonymous, 0, 0600, 0), 22, "anonymous read-only open was not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 1, 0600, 0), 22, "write-only flags were not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 3, 0600, 0), 22, "read-write-or-write-only flags were not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2 | 0x8, 0600, 0), 22, "append flags were not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2 | 0x4, 0600, 0), 22, "nonblocking flags were not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2 | 0x100000, 0600, 0), 22, "close-on-exec flag was not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2 | 0x20000, 0600, 0), 22, "directory flags were not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x200, 0600, 0), 22, "anonymous create read-only was not refused");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2, 0600, 10), 22, "rejected type 10 was accepted");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2, 0600, 21), 22, "type above 20 was accepted");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2, 0600, -1), 22, "negative type was accepted");
    RequireError(physhm_open_nid_postfix(anonymous, 0x2, 0600, 0x1000), 22, "large type was accepted");
    for (const int type : {0, 3, 9, 11, 20}) {
        const int extra = physhm_open_nid_postfix(anonymous, 0x2, 0600, type);
        Require(extra >= 0, "valid type was refused");
        Require(close_nid_postfix(extra) == 0, "closing typed descriptor failed");
    }
    RequireError(physhm_open_nid_postfix(nullptr, 0x202, 0600, 0), 14, "null path did not fault");
    RequireError(physhm_open_nid_postfix("", 0x202, 0600, 0), 22, "empty path was not refused");
    RequireError(physhm_open_nid_postfix("relative", 0x202, 0600, 0), 22, "relative path was not refused");
    const std::string tooLong(1024, '/');
    RequireError(physhm_open_nid_postfix(tooLong.c_str(), 0x202, 0600, 0), 63, "long path did not fail with ENAMETOOLONG");
}

static void RunNamed(const std::string& name) {
    RequireError(physhm_open_nid_postfix(name.c_str(), 2, 0600, 0), 2, "missing object did not fail with ENOENT");
    *__error_nid_postfix() = 73;
    const int first = physhm_open_nid_postfix(name.c_str(), 0x202, 0600, 0);
    Require(first >= 0, "named create failed");
    Require(*__error_nid_postfix() == 73, "named create changed guest errno");
    Require((fcntl_nid_postfix(first, 1) & 1) != 0, "named descriptor is not close-on-exec");
    CheckStat(first, 0, 0);
    int value = 7;
    Require(ioctl_nid_postfix(first, 0x4004a200, &value) == 0 && value == 0, "named ioctl query did not report named object");
    RequireError(physhm_open_nid_postfix(name.c_str(), 0x202 | 0x800, 0600, 0), 17, "exclusive create did not fail with EEXIST");
    RequireError(physhm_open_nid_postfix(name.c_str(), 0x202 | 0x400 | 0x800, 0600, 0), 17, "exclusive truncate create did not fail with EEXIST");
    RequireError(physhm_open_nid_postfix(name.c_str(), 2 | 0x400, 0600, 0), 45, "truncation of an existing object was not refused");
    const int second = physhm_open_nid_postfix(name.c_str(), 2, 0, 10);
    Require(second >= 0, "reopen failed or rejected the ignored type");
    Require(ftruncate_nid_postfix(second, 0x8000) == 0, "named growth failed");
    CheckStat(second, 0x8000, 2);
    const int reader = physhm_open_nid_postfix(name.c_str(), 0, 0, 0);
    Require(reader >= 0, "read-only reopen failed");
    CheckStat(reader, 0x8000, 2);
    RequireError(ftruncate_nid_postfix(reader, 0x10000), 22, "read-only truncate did not fail with EINVAL");
    void* mapped = mmap_nid_postfix(nullptr, 0x8000, 1, 1, reader, 0);
    Require(mapped != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)), "read-only mapping failed");
    Require(munmap_nid_postfix(mapped, 0x8000) == 0, "read-only munmap failed");
    Require(physhm_unlink_nid_postfix(name.c_str()) == 0, "unlink failed");
    RequireError(physhm_unlink_nid_postfix(name.c_str()), 2, "second unlink did not fail with ENOENT");
    RequireError(physhm_open_nid_postfix(name.c_str(), 2, 0, 0), 2, "unlinked object was reopened");
    Require(ioctl_nid_postfix(first, 0x4004a200, &value) == 0 && value == 0, "unlinked descriptor changed ioctl result");
    Require(close_nid_postfix(first) == 0 && close_nid_postfix(second) == 0 && close_nid_postfix(reader) == 0, "closing named descriptors failed");
    const std::string readOnlyName = name + "-readonly";
    const int readOnly = physhm_open_nid_postfix(readOnlyName.c_str(), 0x202, 0400, 0);
    Require(readOnly >= 0, "read-only creation failed");
    Require(close_nid_postfix(readOnly) == 0, "read-only close failed");
    const int reopened = physhm_open_nid_postfix(readOnlyName.c_str(), 0x200, 0600, 0);
    Require(reopened >= 0, "read-only create reopen failed");
    FileStat readOnlyInfo{};
    Require(fstat_nid_disambig1_nid_postfix(reopened, &readOnlyInfo) == 0, "read-only reopen fstat failed");
    if (HostStoresPermissions(reopened)) Require((readOnlyInfo.st_mode & 0777) == 0400, "read-only create reopen changed the mode");
#ifdef _WIN32
    Require(File::SetSharedMemoryMode_nid_no_patch(reopened, 0600) == 0, "restoring read-only permissions failed");
#else
    Require(::fchmod(reopened, 0600) == 0, "restoring read-only permissions failed");
#endif
    Require(close_nid_postfix(reopened) == 0, "read-only reopen close failed");
    Require(physhm_unlink_nid_postfix(readOnlyName.c_str()) == 0, "read-only unlink failed");
    const std::string rejectedName = name + "-rejected";
    RequireError(physhm_open_nid_postfix(rejectedName.c_str(), 0x202, 0600, 10), 22, "invalid type created an object");
    RequireError(physhm_open_nid_postfix(rejectedName.c_str(), 2, 0, 0), 2, "rejected creation left an object behind");
    RequireError(physhm_open_nid_postfix(rejectedName.c_str(), 0x202, 0600, 21), 22, "large type created an object");
    RequireError(physhm_open_nid_postfix(rejectedName.c_str(), 2, 0, 0), 2, "large type creation left an object behind");
    const std::string permissionName = name + "-permissions";
#ifndef _WIN32
    const auto previousMask = umask(0077);
#endif
    const int permissionDescriptor = physhm_open_nid_postfix(permissionName.c_str(), 0x202, 07777, 0);
#ifndef _WIN32
    umask(previousMask);
#endif
    Require(permissionDescriptor >= 0, "mode test creation failed");
    FileStat info{};
    Require(fstat_nid_disambig1_nid_postfix(permissionDescriptor, &info) == 0, "mode test fstat failed");
    if (HostStoresPermissions(permissionDescriptor)) Require((info.st_mode & 0777) == 0755, "creation mode did not apply the guest umask");
    Require(close_nid_postfix(permissionDescriptor) == 0, "mode test close failed");
    Require(physhm_unlink_nid_postfix(permissionName.c_str()) == 0, "mode test unlink failed");
}

static void RunNamespace(const std::string& name) {
    const int physical = physhm_open_nid_postfix(name.c_str(), 0x202, 0600, 0);
    Require(physical >= 0, "namespace physhm creation failed");
    RequireError(shm_unlink_nid_postfix(name.c_str()), 2, "shm_unlink removed a physhm object");
    Require(physhm_unlink_nid_postfix(name.c_str()) == 0, "namespace physhm unlink failed");
    Require(close_nid_postfix(physical) == 0, "namespace physhm close failed");
    const int shared = shm_open_nid_postfix(name.c_str(), 0x202, 0600);
    Require(shared >= 0, "namespace shm creation failed");
    RequireError(physhm_unlink_nid_postfix(name.c_str()), 2, "physhm_unlink removed a shm object");
    Require(shm_unlink_nid_postfix(name.c_str()) == 0, "namespace shm unlink failed");
    Require(close_nid_postfix(shared) == 0, "namespace shm close failed");
}

static void RunPathErrors() {
    RequireError(physhm_unlink_nid_postfix(nullptr), 14, "unlink null path did not fault");
    RequireError(physhm_unlink_nid_postfix(""), 2, "unlink empty path did not fail with ENOENT");
    RequireError(physhm_unlink_nid_postfix("relative"), 2, "unlink relative path did not fail with ENOENT");
    const std::string tooLong(1024, '/');
    RequireError(physhm_unlink_nid_postfix(tooLong.c_str()), 63, "unlink long path did not fail with ENAMETOOLONG");
}

#ifndef _WIN32
static void RunInherited(const std::string& name, const std::string& executable) {
    for (const bool expectedAnonymous : {false, true}) {
        const int descriptor = physhm_open_nid_postfix(expectedAnonymous ? anonymous : name.c_str(), 0x202, 0600, 0);
        Require(descriptor >= 0, "inherited physical open failed");
        int target = 80;
        if (target == descriptor) ++target;
        posix_spawn_file_actions_t actions;
        Require(posix_spawn_file_actions_init(&actions) == 0, "inherited file actions failed");
        Require(posix_spawn_file_actions_adddup2(&actions, descriptor, target) == 0, "inherited dup2 action failed");
        std::string self = executable;
        std::string option = "--inherited-child";
        std::string descriptorText = std::to_string(target);
        std::string anonymousText = expectedAnonymous ? "1" : "0";
        char* arguments[] = {self.data(), option.data(), descriptorText.data(), anonymousText.data(), nullptr};
        pid_t child = 0;
        Require(posix_spawn(&child, executable.c_str(), &actions, nullptr, arguments, environ) == 0, "inherited spawn failed");
        posix_spawn_file_actions_destroy(&actions);
        int status = 0;
        Require(::waitpid(child, &status, 0) == child, "inherited wait failed");
        Require(WIFEXITED(status) && WEXITSTATUS(status) == 0, "inherited physical descriptor lost its behavior");
        Require(close_nid_postfix(descriptor) == 0, "inherited close failed");
    }
    Require(physhm_unlink_nid_postfix(name.c_str()) == 0, "inherited unlink failed");
}
#endif

int main(int argc, char** argv) {
#ifndef _WIN32
    if (argc == 4 && std::strcmp(argv[1], "--inherited-child") == 0)
        return InheritedChild(std::atoi(argv[2]), argv[3][0] == '1');
#endif
    try {
#ifdef _WIN32
        (void)argc;
        (void)argv;
        const auto process = static_cast<unsigned long long>(::GetCurrentProcessId());
#else
        const auto process = static_cast<unsigned long long>(::getpid());
#endif
        const std::string name = "/anyps5-physhm-test-" + std::to_string(process) + "-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        RunAnonymous();
        RunNamed(name);
        RunNamespace(name + "-namespace");
        RunPathErrors();
#ifndef _WIN32
        RunInherited(name + "-inherited", argv[0]);
#endif
        std::puts("physhm open checks passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
