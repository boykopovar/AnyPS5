#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    Require(info.dwPageSize >= sizeof(int));
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long value = sysconf(_SC_PAGESIZE);
    Require(value >= static_cast<long>(sizeof(int)));
    return static_cast<std::size_t>(value);
#endif
}

static bool Faults(int* mode, int* submode) {
    errno = 71;
    try {
        sceKernelGetOperationMode(mode, submode);
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return errno == 71 &&
            std::strstr(message, "sceKernelGetOperationMode") != nullptr &&
            std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

static unsigned char* AllocateReadOnlyTail(std::size_t pageSize) {
#ifdef _WIN32
    auto* base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
#else
    auto* base = static_cast<unsigned char*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
#endif
    return base;
}

static void ReleaseReadOnlyTail(unsigned char* base, std::size_t pageSize) {
#ifdef _WIN32
    Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(base, pageSize * 2) == 0);
#endif
}

int main() {
    constexpr int sentinel = 0x55555555;
    int out[4] = {sentinel, sentinel, sentinel, sentinel};
    errno = 71;
    sceKernelGetOperationMode(&out[0], &out[2]);
    Require(errno == 71);
    Require(out[0] == 2 && out[1] == sentinel);
    Require(out[2] == 0 && out[3] == sentinel);
    int value = sentinel;
    Require(Faults(nullptr, &value) && value == sentinel);
    value = sentinel;
    Require(Faults(&value, nullptr) && value == -1);
    Require(Faults(nullptr, nullptr));
    auto* const inaccessible = reinterpret_cast<int*>(1);
    value = sentinel;
    Require(Faults(inaccessible, &value) && value == sentinel);
    value = sentinel;
    Require(Faults(&value, inaccessible) && value == -1);
    const std::size_t pageSize = HostPageSize();
    auto* const pages = AllocateReadOnlyTail(pageSize);
    std::memset(pages + pageSize - sizeof(int), 0xA5, sizeof(int));
    auto* const straddling = reinterpret_cast<int*>(pages + pageSize - 2);
    auto* const readOnly = reinterpret_cast<int*>(pages + pageSize);
    value = sentinel;
    Require(Faults(readOnly, &value) && value == sentinel);
    value = sentinel;
    Require(Faults(&value, readOnly) && value == -1);
    value = sentinel;
    Require(Faults(straddling, &value) && value == sentinel);
    Require(pages[pageSize - 2] == 0xA5 && pages[pageSize - 1] == 0xA5);
    value = sentinel;
    Require(Faults(&value, straddling) && value == -1);
    Require(pages[pageSize - 2] == 0xA5 && pages[pageSize - 1] == 0xA5);
    ReleaseReadOnlyTail(pages, pageSize);
    Require(sceKernelIsTrinityMode() == 0);
    Require(sceKernelHasTrinityMode() == 0);
}
