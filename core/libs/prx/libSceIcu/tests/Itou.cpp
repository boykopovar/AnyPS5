#include "prx/libSceIcu/libSceIcu.hpp"
#include "ustrfmt.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(std::is_same_v<decltype(&uprv_itou_nid_postfix),
    std::int32_t (APS5_VABI*)(char16_t*, std::int32_t, std::uint32_t, std::uint32_t, std::int32_t)>);

namespace {

constexpr char16_t Sentinel = 0xa5a5;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU integer formatting check failed at line %u\n", location.line());
    std::abort();
}

template <class Action>
void Rejects(Action action) {
    errno = 73;
    try {
        action();
    } catch (const std::exception&) {
        Require(errno == 73);
        return;
    }
    Require(false);
}

void Differential(std::uint32_t value, std::uint32_t radix, std::int32_t capacity, std::int32_t width) {
    std::array<char16_t, 128> expected;
    std::array<char16_t, 128> actual;
    expected.fill(Sentinel);
    actual.fill(Sentinel);
    const auto length = uprv_itou(expected.data() + 1, capacity, value, radix, width);
    errno = 73;
    Require(uprv_itou_nid_postfix(actual.data() + 1, capacity, value, radix, width) == length);
    Require(errno == 73);
    Require(actual == expected);
}

}

int main() {
    for (std::uint32_t radix = 2; radix <= 36; ++radix) {
        for (auto value : {0u, 1u, 9u, 35u, 255u, 65535u, 123456789u, (std::numeric_limits<std::uint32_t>::max)()}) {
            for (std::int32_t capacity : {-2, 0, 1, 2, 3, 7, 32, 64}) {
                for (std::int32_t width : {-1, 0, 1, 4, capacity, capacity + 2})
                    Differential(value, radix, capacity, width);
            }
        }
    }
    std::array<char16_t, 16> output;
    output.fill(Sentinel);
    for (std::uint32_t radix : {0u, 1u, 37u, (std::numeric_limits<std::uint32_t>::max)()}) {
        Rejects([&] { uprv_itou_nid_postfix(output.data(), 16, 123, radix, 0); });
        for (char16_t unit : output) Require(unit == Sentinel);
    }
    Rejects([] { uprv_itou_nid_postfix(nullptr, 16, 123, 10, 0); });
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    auto* memory = static_cast<char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous));
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    auto* end = reinterpret_cast<char16_t*>(memory + page);
    end[-1] = Sentinel;
    Rejects([&] { uprv_itou_nid_postfix(end - 1, 8, 1234, 10, 0); });
    Require(end[-1] == Sentinel);
    Rejects([&] { uprv_itou_nid_postfix(end, 8, 1234, 10, 0); });
    errno = 73;
    Require(uprv_itou_nid_postfix(end - 1, 1, 35, 36, 0) == 1);
    Require(end[-1] == u'Z' && errno == 73);
    Rejects([&] { uprv_itou_nid_postfix(end - 1, 2, 35, 36, 0); });
    Require(end[-1] == u'Z');
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE));
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}
