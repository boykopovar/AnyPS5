#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#endif

extern "C" {
extern FileStream* __stdoutp_nid_postfix;
}

namespace {

constexpr int GuestEacces = 13;
constexpr int GuestEnotdir = 20;
constexpr int GuestEwouldblock = 35;
constexpr int GuestEexist = 17;
constexpr int GuestEfault = 14;
constexpr char NullDevice[] = "/dev/null";

void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "null device check failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::exit(1);
}
#define Check(value) Require((value), __LINE__)

bool IsCharacterDevice(int descriptor) {
    constexpr std::uint32_t TypeMask = 0170000;
    constexpr std::uint32_t CharacterDevice = 0020000;
    FileStat status{};
    return sceKernelFstat(descriptor, &status) == 0 && (status.st_mode & TypeMask) == CharacterDevice;
}

void Discards(FileStream* stream) {
    Check(stream != nullptr && IsCharacterDevice(fileno_nid_postfix(stream)));
    Check(fputs_nid_postfix("discarded", stream) >= 0 && fflush_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0);
}

void Reads(FileStream* stream) {
    Check(stream != nullptr && IsCharacterDevice(fileno_nid_postfix(stream)));
    char byte = 0;
    Check(fread_nid_postfix(&byte, 1, 1, stream) == 0 && feof_nid_postfix(stream) != 0 && ferror_nid_postfix(stream) == 0);
}

void Open() {
    for (const char* mode : {"r", "rb", "r+"}) {
        FileStream* const stream = fopen_nid_postfix(NullDevice, mode);
        Reads(stream);
        Check(fclose_nid_postfix(stream) == 0);
    }
    for (const char* mode : {"w", "wb", "w+", "a", "a+", "r+"}) {
        FileStream* const stream = fopen_nid_postfix(NullDevice, mode);
        Discards(stream);
        Check(fclose_nid_postfix(stream) == 0);
    }
    *__error_nid_postfix() = 0;
    Check(fopen_nid_postfix(NullDevice, "wx") == nullptr && *__error_nid_postfix() == GuestEexist);
}

void PathStatus() {
    for (const char* path : {NullDevice, "/dev/random", "/dev/urandom"}) {
        const int descriptor = sceKernelOpen(path, 0, 0);
        FileStat opened{};
        Check(descriptor >= 0 && sceKernelFstat(descriptor, &opened) == 0 && sceKernelClose(descriptor) == 0);
        for (const auto status : {sceKernelStat, stat_nid_postfix, lstat_nid_postfix}) {
            FileStat named{};
            Check(status(path, &named) == 0 && named.st_mode == opened.st_mode && named.st_ino == opened.st_ino && named.st_size == 0);
        }
        Check(sceKernelStat(path, nullptr) == static_cast<int>(0x80020000u | GuestEfault));
        Check(sceKernelCheckReachability(path) == 0);
        Check(access_nid_postfix(path, 0) == 0 && access_nid_postfix(path, 4) == 0);
        *__error_nid_postfix() = 0;
        Check(access_nid_postfix(path, 1) == -1 && *__error_nid_postfix() == GuestEacces);
    }
    Check(access_nid_postfix(NullDevice, 6) == 0);
    for (const char* path : {"/dev/random", "/dev/urandom"}) {
        for (const int mode : {2, 3, 6}) {
            *__error_nid_postfix() = 0;
            Check(access_nid_postfix(path, mode) == -1 && *__error_nid_postfix() == GuestEacces);
        }
    }
}

void Reopen() {
    for (const char* mode : {"r", "w", "a"}) {
        FileStream* const stream = fopen_nid_postfix("log.txt", "w");
        Check(stream != nullptr && fputs_nid_postfix("kept", stream) >= 0);
        Check(freopen_nid_postfix(NullDevice, mode, stream) == stream);
        if (*mode == 'r') Reads(stream);
        else Discards(stream);
        Check(fclose_nid_postfix(stream) == 0 && std::filesystem::file_size("log.txt") == 4);
    }
    FileStream* const stream = fopen_nid_postfix(NullDevice, "w");
    Check(stream != nullptr && freopen_nid_postfix("log.txt", "w", stream) == stream);
    Check(fputs_nid_postfix("file", stream) >= 0 && fclose_nid_postfix(stream) == 0 && std::filesystem::file_size("log.txt") == 4);
    *__error_nid_postfix() = 0;
    Check(freopen_nid_postfix(NullDevice, "wx", fopen_nid_postfix("log.txt", "r")) == nullptr && *__error_nid_postfix() == GuestEexist);
    Check(freopen_nid_postfix(NullDevice, "w", __stdoutp_nid_postfix) == __stdoutp_nid_postfix);
    Discards(__stdoutp_nid_postfix);
}

bool HostClosesOnExec(int descriptor) {
#ifdef _WIN32
    DWORD flags = 0;
    Check(GetHandleInformation(reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor)), &flags) != 0);
    return (flags & HANDLE_FLAG_INHERIT) == 0;
#else
    const int flags = ::fcntl(descriptor, F_GETFD);
    Check(flags >= 0);
    return (flags & FD_CLOEXEC) != 0;
#endif
}

void Fails(const char* path, int flags, int error) {
    *__error_nid_postfix() = 0;
    Check(sceKernelOpen(path, flags, 0644) == static_cast<int>(0x80020000u | error) && *__error_nid_postfix() == error);
    *__error_nid_postfix() = 0;
    Check(open_nid_postfix(path, flags, 0644) == -1 && *__error_nid_postfix() == error);
}

void OpenFlags() {
    constexpr int GetDescriptorFlags = 1;
    constexpr int UntouchedErrno = 77;
    for (const char* path : {NullDevice, "/dev/random", "/dev/urandom"}) {
        for (const int flag : {0, SCE_KERNEL_O_CLOEXEC}) {
            *__error_nid_postfix() = UntouchedErrno;
            const int descriptor = sceKernelOpen(path, SCE_KERNEL_O_RDONLY | flag, 0);
            Check(descriptor >= 0 && *__error_nid_postfix() == UntouchedErrno);
            Check(fcntl_nid_postfix(descriptor, GetDescriptorFlags) == (flag != 0 ? 1 : 0));
            Check(HostClosesOnExec(descriptor) == (flag != 0));
            Check(sceKernelClose(descriptor) == 0);
        }
        const int existing = sceKernelOpen(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_CREAT, 0644);
        Check(existing >= 0 && IsCharacterDevice(existing) && sceKernelClose(existing) == 0);
        Fails(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, GuestEexist);
        Fails(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, GuestEnotdir);
        Fails(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY | SCE_KERNEL_O_CREAT, GuestEnotdir);
    }
    for (const int access : {SCE_KERNEL_O_WRONLY, SCE_KERNEL_O_RDWR}) {
        const int descriptor = sceKernelOpen(NullDevice, access | SCE_KERNEL_O_CLOEXEC, 0);
        Check(descriptor >= 0 && HostClosesOnExec(descriptor) && sceKernelWrite(descriptor, "x", 1) == 1 && sceKernelClose(descriptor) == 0);
    }
}

void Locks() {
    constexpr int Shared = SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_NONBLOCK;
    constexpr int Exclusive = SCE_KERNEL_O_EXLOCK | SCE_KERNEL_O_NONBLOCK;
    constexpr int Unlock = 8;
    const int holder = sceKernelOpen(NullDevice, SCE_KERNEL_O_RDWR | SCE_KERNEL_O_EXLOCK, 0);
    Check(holder >= 0);
    Fails(NullDevice, SCE_KERNEL_O_RDONLY | Shared, GuestEwouldblock);
    Fails(NullDevice, SCE_KERNEL_O_RDONLY | Exclusive, GuestEwouldblock);
    const int random = sceKernelOpen("/dev/random", SCE_KERNEL_O_RDONLY | Exclusive, 0);
    Check(random >= 0 && sceKernelClose(random) == 0);
    const int duplicate = dup_nid_postfix(holder);
    Check(duplicate >= 0 && sceKernelClose(holder) == 0);
    Fails(NullDevice, SCE_KERNEL_O_RDONLY | Shared, GuestEwouldblock);
    Check(sceKernelClose(duplicate) == 0);
    const int first = sceKernelOpen(NullDevice, SCE_KERNEL_O_RDONLY | Shared, 0);
    const int second = sceKernelOpen(NullDevice, SCE_KERNEL_O_RDONLY | Shared, 0);
    Check(first >= 0 && second >= 0);
    Fails(NullDevice, SCE_KERNEL_O_RDONLY | Exclusive, GuestEwouldblock);
    Check(flock_nid_postfix(first, Unlock) == 0 && sceKernelClose(second) == 0);
    const int last = sceKernelOpen(NullDevice, SCE_KERNEL_O_RDONLY | Exclusive, 0);
    Check(last >= 0 && sceKernelClose(last) == 0 && sceKernelClose(first) == 0);
}

}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-null-device-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    Open();
    PathStatus();
    OpenFlags();
    Locks();
    Reopen();
    Check(!std::filesystem::exists("dev"));
    std::filesystem::current_path(root.parent_path());
    std::filesystem::remove_all(root);
    return 0;
}
