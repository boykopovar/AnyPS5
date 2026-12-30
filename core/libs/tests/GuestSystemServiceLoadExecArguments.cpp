#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceSystemService/SystemService.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

class PageBeforeHole {
public:
    PageBeforeHole() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long nativePageSize = sysconf(_SC_PAGESIZE);
        Require(nativePageSize > 0);
        pageSize = static_cast<std::size_t>(nativePageSize);
        void* allocation = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(allocation != MAP_FAILED);
        memory = static_cast<char*>(allocation);
        Require(mprotect(memory + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    PageBeforeHole(const PageBeforeHole&) = delete;
    PageBeforeHole& operator=(const PageBeforeHole&) = delete;

    ~PageBeforeHole() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, pageSize * 2);
#endif
    }

    char* Tail(std::size_t length) const {
        Require(length <= pageSize);
        return memory + pageSize - length;
    }

    char* Hole() const { return memory + pageSize; }

private:
    char* memory = nullptr;
    std::size_t pageSize = 0;
};

bool RejectsPath(const char* path, const char* const* arguments) {
    try {
        static_cast<void>(sceSystemServiceLoadExec(path, arguments));
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), path) != nullptr;
    }
    return false;
}

bool RejectsLncPath(const char* path, const char* const* arguments) {
    try {
        static_cast<void>(sceLncUtilLoadExec(path, arguments));
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), path) != nullptr;
    }
    return false;
}

}

int main() {
    const char* const valid[] = {"first", nullptr};
    Require(RejectsPath("/app0/another.bin", nullptr));
    Require(RejectsPath("/app0/another.bin", valid));
    Require(RejectsLncPath("/app0/another.bin", valid));

    Require(sceSystemServiceLoadExec("/app0/eboot.bin", reinterpret_cast<const char* const*>(static_cast<std::uintptr_t>(0x10))) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceLncUtilLoadExec("/app0/eboot.bin", reinterpret_cast<const char* const*>(static_cast<std::uintptr_t>(0x10))) == SYSTEM_SERVICE_ERROR_PARAMETER);

    PageBeforeHole hole;
    Require(sceSystemServiceLoadExec("/app0/eboot.bin", reinterpret_cast<const char* const*>(hole.Hole())) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceLncUtilLoadExec("/app0/eboot.bin", reinterpret_cast<const char* const*>(hole.Hole())) == SYSTEM_SERVICE_ERROR_PARAMETER);

    auto* straddlingList = reinterpret_cast<const char**>(hole.Tail(sizeof(const char*) / 2));
    Require(sceSystemServiceLoadExec("/app0/eboot.bin", straddlingList) == SYSTEM_SERVICE_ERROR_PARAMETER);

    auto* unreadableArgument = reinterpret_cast<const char**>(hole.Tail(sizeof(const char*) * 2));
    unreadableArgument[0] = hole.Hole();
    unreadableArgument[1] = nullptr;
    Require(sceSystemServiceLoadExec("/app0/eboot.bin", unreadableArgument) == SYSTEM_SERVICE_ERROR_PARAMETER);
    Require(sceLncUtilLoadExec("/app0/eboot.bin", unreadableArgument) == SYSTEM_SERVICE_ERROR_PARAMETER);

    auto* unterminated = reinterpret_cast<const char**>(hole.Tail(sizeof(const char*)));
    unterminated[0] = "first";
    Require(sceSystemServiceLoadExec("/app0/eboot.bin", unterminated) == SYSTEM_SERVICE_ERROR_PARAMETER);

    std::puts("libSceSystemService LoadExec argument tests passed");
}
