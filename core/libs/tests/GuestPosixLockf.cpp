#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <process.h>
#endif

namespace {

constexpr int FunctionUnlock = 0;
constexpr int FunctionLock = 1;
constexpr int FunctionTryLock = 2;
constexpr int FunctionTest = 3;
constexpr int GuestEinval = 22;
constexpr int GuestEbadf = 9;
constexpr int GuestEagain = 35;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "lockf check failed at line %u (guest errno %d)\n", location.line(), *__error_nid_postfix());
        std::abort();
    }
}

int HoldLock(const std::filesystem::path& directory, const std::filesystem::path& ready, const std::filesystem::path& release) {
    AddPathAlias_nid_no_patch("/anyps5-lockf-test", directory.string().c_str());
    const int descriptor = open_nid_postfix("/anyps5-lockf-test/file.bin", SCE_KERNEL_O_RDWR, 0600);
    if (descriptor < 0) return 10;
    if (lockf_nid_postfix(descriptor, FunctionLock, 0) != 0) return 11;
    {
        std::ofstream marker(ready, std::ios::binary);
        marker << "held";
        if (!marker) return 12;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!std::filesystem::exists(release)) {
        if (std::chrono::steady_clock::now() >= deadline) return 13;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (lockf_nid_postfix(descriptor, FunctionUnlock, 0) != 0) return 14;
    if (close_nid_postfix(descriptor) != 0) return 15;
    RemovePathAlias_nid_no_patch("/anyps5-lockf-test");
    return 0;
}

int RunHolder(const char* program, const std::filesystem::path& directory, const std::filesystem::path& ready,
              const std::filesystem::path& release) {
#ifdef _WIN32
    const std::wstring programPath = std::filesystem::path(program).native();
    const std::vector<std::wstring> arguments{programPath, L"--lockf-holder", directory.native(), ready.native(), release.native()};
    std::vector<const wchar_t*> argv;
    argv.reserve(arguments.size() + 1);
    for (const auto& argument : arguments) argv.push_back(argument.c_str());
    argv.push_back(nullptr);
    return static_cast<int>(_wspawnv(_P_WAIT, programPath.c_str(), argv.data()));
#else
    const auto quote = [](const std::string& text) {
        std::string quoted = "'";
        for (const char c : text) {
            if (c == '\'') quoted += "'\\''";
            else quoted += c;
        }
        quoted += "'";
        return quoted;
    };
    const std::string command = quote(program) + " --lockf-holder " + quote(directory.string()) + " "
        + quote(ready.string()) + " " + quote(release.string());
    return std::system(command.c_str());
#endif
}

void CheckCrossProcessLock(const char* program, int descriptor, const std::filesystem::path& root) {
    const auto ready = root / "ready";
    const auto release = root / "release";
    std::error_code error;
    std::filesystem::remove(ready, error);
    std::filesystem::remove(release, error);
    int childStatus = -1;
    std::thread child([&] { childStatus = RunHolder(program, root, ready, release); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!std::filesystem::exists(ready) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Require(std::filesystem::exists(ready));
    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(descriptor, FunctionTest, 0) == -1);
    Require(*__error_nid_postfix() == GuestEagain);
    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(descriptor, FunctionTryLock, 0) == -1);
    Require(*__error_nid_postfix() == GuestEagain);
    std::atomic<bool> entered{false};
    std::atomic<bool> finished{false};
    int lockResult = -1;
    int lockErrno = 0;
    std::thread waiter([&] {
        entered.store(true, std::memory_order_release);
        lockResult = lockf_nid_postfix(descriptor, FunctionLock, 0);
        lockErrno = *__error_nid_postfix();
        finished.store(true, std::memory_order_release);
    });
    const auto enteredDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < enteredDeadline) {
        std::this_thread::yield();
    }
    Require(entered.load(std::memory_order_acquire));
    const auto blockedDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    while (!finished.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < blockedDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Require(!finished.load(std::memory_order_acquire));
    {
        std::ofstream marker(release, std::ios::binary);
        marker << "release";
        Require(static_cast<bool>(marker));
    }
    waiter.join();
    *__error_nid_postfix() = lockErrno;
    Require(lockResult == 0);
    child.join();
    Require(childStatus == 0);
    Require(lockf_nid_postfix(descriptor, FunctionUnlock, 0) == 0);
}

}

int main(int argc, char** argv) {
#ifndef _WIN32
    if (argc == 5 && std::string_view(argv[1]) == "--lockf-holder") return HoldLock(argv[2], argv[3], argv[4]);
#endif
    std::random_device random;
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-lockf-test-" + std::to_string(random()));
    std::filesystem::create_directory(root);
    AddPathAlias_nid_no_patch("/anyps5-lockf-test", root.string().c_str());
    const int descriptor = open_nid_postfix("/anyps5-lockf-test/file.bin", SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT, 0600);
    Require(descriptor >= 0);

    Require(lockf_nid_postfix(descriptor, FunctionTest, 0) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionTryLock, 10) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionTest, 0) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionUnlock, 10) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionLock, 0) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionUnlock, 0) == 0);

    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(descriptor, 7, 0) == -1);
    Require(*__error_nid_postfix() == GuestEinval);

    Require(lseek_nid_postfix(descriptor, 10, 0) == 10);
    Require(lockf_nid_postfix(descriptor, FunctionTryLock, -5) == 0);
    Require(lockf_nid_postfix(descriptor, FunctionUnlock, -5) == 0);
    Require(lseek_nid_postfix(descriptor, 0, 0) == 0);
    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(descriptor, FunctionTryLock, -5) == -1);
    Require(*__error_nid_postfix() == GuestEinval);

    const int readOnly = open_nid_postfix("/anyps5-lockf-test/file.bin", SCE_KERNEL_O_RDONLY, 0600);
    Require(readOnly >= 0);
    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(readOnly, FunctionTryLock, 0) == -1);
    Require(*__error_nid_postfix() == GuestEbadf);
    *__error_nid_postfix() = 0;
    Require(lockf_nid_postfix(readOnly, FunctionLock, 0) == -1);
    Require(*__error_nid_postfix() == GuestEbadf);
    Require(lockf_nid_postfix(readOnly, FunctionUnlock, 0) == 0);
    Require(lockf_nid_postfix(readOnly, FunctionTest, 0) == 0);
    Require(close_nid_postfix(readOnly) == 0);

#ifndef _WIN32
    CheckCrossProcessLock(argv[0], descriptor, root);
#endif
    Require(close_nid_postfix(descriptor) == 0);
    RemovePathAlias_nid_no_patch("/anyps5-lockf-test");
    std::filesystem::remove_all(root);
    return 0;
}
