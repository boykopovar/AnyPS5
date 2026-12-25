#include "prx/libSceSaveData.native/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

constexpr int SaveDataErrorParameter = -2137063424;
constexpr std::size_t PageSize = 4096;

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "savedata PS4 mount bounds check failed at line %d\n", line);
    std::abort();
}

#define REQUIRE(condition) Require((condition), __LINE__)

std::uint8_t* AllocateWritableThenUnreadablePages() {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, 2 * PageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    DWORD previous = 0;
    if (pages != nullptr && !VirtualProtect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PAGE_NOACCESS, &previous)) {
        VirtualFree(pages, 0, MEM_RELEASE);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(pages);
#else
    void* pages = mmap(nullptr, 2 * PageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pages == MAP_FAILED) return nullptr;
    if (mprotect(static_cast<std::uint8_t*>(pages) + PageSize, PageSize, PROT_NONE) != 0) {
        munmap(pages, 2 * PageSize);
        return nullptr;
    }
    return static_cast<std::uint8_t*>(pages);
#endif
}

void FreePages(std::uint8_t* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, 2 * PageSize);
#endif
}

}

int main() {
    SaveDataMountResult result{};
    REQUIRE(sceSaveDataMount(nullptr, &result) == SaveDataErrorParameter);

    std::uint8_t* pages = AllocateWritableThenUnreadablePages();
    REQUIRE(pages != nullptr);
    const auto* unreadable = reinterpret_cast<const SaveDataMountPs4*>(pages + PageSize);
    REQUIRE(sceSaveDataMount(unreadable, &result) == SaveDataErrorParameter);

    const auto* acrossBoundary = reinterpret_cast<const SaveDataMountPs4*>(pages + PageSize - 8);
    REQUIRE(sceSaveDataMount(acrossBoundary, &result) == SaveDataErrorParameter);
    FreePages(pages);

    std::puts("savedata PS4 mount bounds tests passed");
    return 0;
}
