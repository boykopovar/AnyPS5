#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

unsigned long ProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

class ScopedWorkDir {
public:
    ScopedWorkDir() : originalPath(std::filesystem::current_path()) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string name = "anyps5-getcwd-guards-" + std::to_string(ProcessId()) + "-" + std::to_string(stamp);
        tempRoot = std::filesystem::temp_directory_path() / name;
        std::filesystem::create_directories(tempRoot / "sub");
        std::filesystem::current_path(tempRoot);
    }

    ~ScopedWorkDir() {
        chdir_nid_postfix("/");
        std::error_code error;
        std::filesystem::current_path(originalPath, error);
        std::filesystem::remove_all(tempRoot, error);
    }

private:
    std::filesystem::path originalPath;
    std::filesystem::path tempRoot;
};

class GuardedPages {
public:
    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        memory = static_cast<char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * pageSize);
#endif
    }

    void ProtectFirstReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, pageSize, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, pageSize, PROT_READ) == 0);
#endif
    }

    void ProtectFirstReadWrite() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, pageSize, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    }

    char* FirstPage() const { return memory; }
    char* GuardPage() const { return memory + pageSize; }

private:
    char* memory = nullptr;
    std::size_t pageSize = 0;
};

}

int main() {
    ScopedWorkDir workDir;
    GuardedPages pages;

    Require(chdir_nid_postfix("sub") == 0);

    char buffer[256];
    std::memset(buffer, 'X', sizeof(buffer));
    *__error_nid_postfix() = 71;
    Require(getcwd_nid_postfix(buffer, sizeof(buffer)) == buffer);
    Require(std::strcmp(buffer, "/sub") == 0);
    Require(*__error_nid_postfix() == 71);
    const std::size_t required = std::strlen(buffer) + 1;
    Require(required == 5);

    char untouched[16];
    std::memset(untouched, '#', sizeof(untouched));
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        throw std::runtime_error("host write hook failure");
    });
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(untouched, required - 1) == nullptr && *__error_nid_postfix() == 34);
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(untouched, sizeof(untouched)) == nullptr && *__error_nid_postfix() == 14);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        throw std::filesystem::filesystem_error("host write hook failure", std::make_error_code(std::errc::permission_denied));
    });
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(untouched, sizeof(untouched)) == nullptr && *__error_nid_postfix() == 14);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t, std::size_t) {
        throw std::bad_alloc();
    });
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(untouched, sizeof(untouched)) == nullptr && *__error_nid_postfix() == 12);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    for (char ch : untouched) Require(ch == '#');

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(reinterpret_cast<char*>(0x10), 0) == nullptr && *__error_nid_postfix() == 22);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(reinterpret_cast<char*>(0x10), 1) == nullptr && *__error_nid_postfix() == 34);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(reinterpret_cast<char*>(0x10), required - 1) == nullptr && *__error_nid_postfix() == 34);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(pages.GuardPage(), required - 1) == nullptr && *__error_nid_postfix() == 34);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(reinterpret_cast<char*>(0x10), 256) == nullptr && *__error_nid_postfix() == 14);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(reinterpret_cast<char*>(UINTPTR_MAX), required) == nullptr && *__error_nid_postfix() == 14);

    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(pages.GuardPage(), 256) == nullptr && *__error_nid_postfix() == 14);

    pages.ProtectFirstReadOnly();
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(pages.FirstPage(), 256) == nullptr && *__error_nid_postfix() == 14);
    pages.ProtectFirstReadWrite();

    char* const exactFit = pages.GuardPage() - required;
    std::memset(exactFit, 'X', required);
    *__error_nid_postfix() = 71;
    Require(getcwd_nid_postfix(exactFit, required) == exactFit);
    Require(std::strcmp(exactFit, "/sub") == 0);
    Require(*__error_nid_postfix() == 71);

    std::memset(exactFit, 'Y', required);
    *__error_nid_postfix() = 71;
    Require(getcwd_nid_postfix(exactFit, 256) == exactFit);
    Require(std::strcmp(exactFit, "/sub") == 0);
    Require(*__error_nid_postfix() == 71);

    char* const crossingGuard = pages.GuardPage() - (required - 1);
    *__error_nid_postfix() = 0;
    Require(getcwd_nid_postfix(crossingGuard, required) == nullptr && *__error_nid_postfix() == 14);

    return 0;
}
