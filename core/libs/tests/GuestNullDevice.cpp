#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

extern "C" {
extern FileStream* __stdoutp_nid_postfix;
}

namespace {

constexpr int GuestEacces = 13;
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

}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-null-device-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    std::filesystem::current_path(root);
    Open();
    PathStatus();
    Reopen();
    Check(!std::filesystem::exists("dev"));
    std::filesystem::current_path(root.parent_path());
    std::filesystem::remove_all(root);
    return 0;
}
