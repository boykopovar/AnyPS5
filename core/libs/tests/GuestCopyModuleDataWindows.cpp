#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t ModuleBytes = std::size_t{96} << 20u;
alignas(Page) unsigned char moduleData[ModuleBytes];
alignas(Page) const unsigned char moduleConstants[2 * Page] = {1, 2, 3, 4, 5, 6, 7, 8};
int hostWriteHits = 0;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "guest copy of module data check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

void CountHostWrite(std::uintptr_t, std::size_t) {
    ++hostWriteHits;
}

template <typename TCall>
double Microseconds(int calls, TCall call) {
    auto best = std::chrono::steady_clock::duration::max();
    for (int round = 0; round < 5; ++round) {
        const auto began = std::chrono::steady_clock::now();
        for (int index = 0; index < calls; ++index) call();
        best = std::min(best, std::chrono::steady_clock::now() - began);
    }
    return std::chrono::duration<double, std::micro>(best).count() / calls;
}

}

int main() {
    std::array<unsigned char, 256> source{};
    for (std::size_t index = 0; index < source.size(); ++index) source[index] = static_cast<unsigned char>(index * 31 + 7);
    std::array<unsigned char, 256> loaded{};
    for (std::size_t at = 0; at < ModuleBytes; at += Page) moduleData[at] = 1;
    auto* edge = moduleData + 9 * Page;
    errno = 71;
    for (std::size_t length = 1; length < 80; ++length) {
        std::memset(edge - 100, 0, 200);
        Require(GuestCopyOut_nid_no_patch(edge - length / 2, source.data(), length));
        Require(std::memcmp(edge - length / 2, source.data(), length) == 0);
        Require(edge[-static_cast<std::ptrdiff_t>(length / 2) - 1] == 0 && edge[length - length / 2] == 0);
        loaded.fill(0);
        Require(GuestCopyIn_nid_no_patch(loaded.data(), edge - length / 2, length));
        Require(std::memcmp(loaded.data(), source.data(), length) == 0 && loaded[length] == 0);
    }
    auto* constants = const_cast<unsigned char*>(moduleConstants);
    Require(!GuestCopyOut_nid_no_patch(constants, source.data(), 8) && moduleConstants[0] == 1 && moduleConstants[7] == 8);
    Require(GuestCopyIn_nid_no_patch(loaded.data(), constants, 8) && std::memcmp(loaded.data(), constants, 8) == 0);
    DWORD previous = 0;
    Require(VirtualProtect(edge + Page, Page, PAGE_READONLY, &previous));
    Require(!GuestCopyOut_nid_no_patch(edge + 2 * Page - 8, source.data(), 16));
    Require(!GuestCopyOut_nid_no_patch(edge + Page - 8, source.data(), 16));
    Require(GuestCopyIn_nid_no_patch(loaded.data(), edge + Page - 8, 16));
    Require(VirtualProtect(edge + Page, Page, PAGE_NOACCESS, &previous));
    Require(!GuestCopyIn_nid_no_patch(loaded.data(), edge + Page - 8, 16));
    Require(!GuestCopyOut_nid_no_patch(edge + Page, source.data(), 1));
    Require(VirtualProtect(edge + Page, Page, PAGE_READWRITE, &previous));
    Require(GuestCopyOut_nid_no_patch(edge + Page - 8, source.data(), 16) && std::memcmp(edge + Page - 8, source.data(), 16) == 0);
    Require(errno == 71);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(CountHostWrite);
    Require(GuestCopyOut_nid_no_patch(edge, source.data(), 16) && hostWriteHits == 1);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);

    MEMORY_BASIC_INFORMATION memory{};
    const auto query = Microseconds(200, [&] { Require(VirtualQuery(moduleData + 32 * Page, &memory, sizeof(memory)) == sizeof(memory)); });
    const auto out = Microseconds(200, [&] { Require(GuestCopyOut_nid_no_patch(moduleData + 32 * Page + 40, source.data(), 16)); });
    const auto in = Microseconds(200, [&] { Require(GuestCopyIn_nid_no_patch(loaded.data(), moduleData + 32 * Page + 40, 16)); });
    std::printf("guest copy of module data: region of %zu MiB, one query %.2f us, 16 bytes out %.3f us, 16 bytes in %.3f us\n", static_cast<std::size_t>(memory.RegionSize >> 20u), query, out, in);
    std::fflush(stdout);
    Require(memory.RegionSize >= ModuleBytes / 2);
    Require(out < query / 8);
    std::puts("guest copy of module data tests passed");
    return 0;
}
