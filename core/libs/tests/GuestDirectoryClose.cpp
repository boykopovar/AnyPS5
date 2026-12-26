#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Directory close check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static constexpr int ErrorEinval = static_cast<int>(0x80020016u);

static void VerifyCloseReuse(const std::filesystem::path& root, const char* scenario,
                             bool useUnderscoreClose) {
    const auto directoryPath = root / scenario;
    Require(std::filesystem::create_directory(directoryPath));
    const auto filePath = directoryPath / "entry.txt";
    {
        std::ofstream file(filePath, std::ios::binary);
        Require(file.is_open());
        file << "entry";
        Require(static_cast<bool>(file));
    }

    const int directory = sceKernelOpen(directoryPath.string().c_str(),
        SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(directory >= 0);
    Require((useUnderscoreClose ? _close_nid_postfix(directory) : close_nid_postfix(directory)) == 0);
    Require((useUnderscoreClose ? _close_nid_postfix(directory) : close_nid_postfix(directory)) == -1);

    const int file = sceKernelOpen(filePath.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(file >= 0);
    Require(file == directory);

    std::array<char, 256> entries{};
    Require(sceKernelGetdents(file, entries.data(), static_cast<int>(entries.size())) == ErrorEinval);
    Require((useUnderscoreClose ? _close_nid_postfix(file) : close_nid_postfix(file)) == 0);
}

#ifdef _WIN32
static void VerifyReadOnlyAppendFlock(const std::filesystem::path& root) {
    constexpr int LockShared = 1;
    constexpr int LockExclusive = 2;
    constexpr int LockNonblocking = 4;
    constexpr int LockUnlock = 8;
    constexpr int GuestEwouldblock = 35;

    const auto filePath = root / "flock-readonly.txt";
    const auto nativePath = filePath.wstring();

    const int appendDescriptor = open_nid_postfix(filePath.string().c_str(), 0x0209, 0644);
    Require(appendDescriptor >= 0);
    const int readDescriptor = open_nid_postfix(filePath.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(readDescriptor >= 0);

    Require(::SetFileAttributesW(nativePath.c_str(), FILE_ATTRIBUTE_READONLY) != 0);

    Require(flock_nid_postfix(appendDescriptor, LockExclusive | LockNonblocking) == 0);
    *__error_nid_postfix() = 0;
    Require(flock_nid_postfix(readDescriptor, LockExclusive | LockNonblocking) == -1);
    Require(*__error_nid_postfix() == GuestEwouldblock);
    Require(flock_nid_postfix(appendDescriptor, LockShared | LockNonblocking) == 0);
    Require(flock_nid_postfix(appendDescriptor, LockUnlock) == 0);
    Require(flock_nid_postfix(readDescriptor, LockExclusive | LockNonblocking) == 0);
    Require(flock_nid_postfix(readDescriptor, LockUnlock) == 0);

    Require(close_nid_postfix(readDescriptor) == 0);
    Require(close_nid_postfix(appendDescriptor) == 0);
    Require(::SetFileAttributesW(nativePath.c_str(), FILE_ATTRIBUTE_NORMAL) != 0);
    Require(std::filesystem::remove(filePath));
}
#endif

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("anyps5-directory-close-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));

    VerifyCloseReuse(root, "close", false);
    VerifyCloseReuse(root, "underscore-close", true);
#ifdef _WIN32
    VerifyReadOnlyAppendFlock(root);
#endif

    std::filesystem::remove_all(root);
}
