#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "GuardedBuffer.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

constexpr auto Align = _ZNSt3__15alignEmmRPvRm_nid_postfix;
constexpr auto SortLong = _ZNSt3__16__sortIRNS_6__lessImmEEPmEEvT0_S5_T__nid_postfix;
constexpr auto SortCharacter = _ZNSt3__16__sortIRNS_6__lessIccEEPcEEvT0_S5_T__nid_postfix;
constexpr auto FromTime = _ZNSt3__16chrono12system_clock11from_time_tEl_nid_postfix;
constexpr auto ToTime = _ZNSt3__16chrono12system_clock9to_time_tERKNS0_10time_pointIS1_NS0_8durationIxNS_5ratioILl1ELl1000000EEEEEEE_nid_postfix;

void Require(bool condition, const char* failure) {
    if (condition) return;
    std::fprintf(stderr, "libc++ align and sort: %s\n", failure);
    std::abort();
}

void CheckAlign() {
    alignas(64) std::array<unsigned char, 256> storage{};
    for (std::uint64_t offset = 0; offset < 70; ++offset) {
        for (const std::uint64_t alignment : {1, 2, 8, 64}) {
            for (const std::uint64_t size : {0, 1, 40, 100}) {
                for (const std::uint64_t space : {0, 1, 39, 40, 47, 63, 100, 163, 180}) {
                    void* pointer = storage.data() + offset;
                    std::uint64_t available = space;
                    void* expectedPointer = pointer;
                    std::size_t expectedSpace = space;
                    void* const expected = std::align(alignment, size, expectedPointer, expectedSpace);
                    Require(Align(alignment, size, &pointer, &available) == expected && pointer == expectedPointer && available == expectedSpace,
                            "align differs from the native function");
                }
            }
        }
    }
}

void CheckAlignFaults() {
    const auto faults = [](void** pointer, std::uint64_t* space) {
        errno = 71;
        try {
            Align(16, 8, pointer, space);
        } catch (const GuestFaultError&) {
            return errno == 71;
        }
        return false;
    };
    alignas(16) std::array<unsigned char, 64> storage{};
    void* const start = storage.data() + 1;
    void* pointer = start;
    std::uint64_t space = 63;

    GuardedBuffer unreadable;
    auto* const unreadableSpace = unreadable.At<std::uint64_t>(1);
    unreadable.NoAccess();
    Require(faults(&pointer, unreadableSpace) && pointer == start, "align must fault on an unreadable space");

    GuardedBuffer pointerPage;
    auto* const readOnlyPointer = pointerPage.At<void*>(1);
    *readOnlyPointer = start;
    pointerPage.ReadOnly();
    Require(faults(readOnlyPointer, &space) && space == 63, "align must fault on a read-only pointer");

    GuardedBuffer spacePage;
    auto* const readOnlySpace = spacePage.At<std::uint64_t>(1);
    *readOnlySpace = 63;
    spacePage.ReadOnly();
    Require(faults(&pointer, readOnlySpace), "align must fault on a read-only space");
}

template <typename Value, typename Function, typename Less>
void CheckSort(Function sort, Less less) {
    std::mt19937_64 random(7);
    for (const std::size_t count : {0, 1, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 30, 31, 5000}) {
        std::vector<Value> values(count + 2);
        for (auto& value : values) value = static_cast<Value>(random());
        auto expected = values;
        std::sort(expected.begin() + 1, expected.end() - 1, less);
        sort(values.data() + 1, values.data() + 1 + count, nullptr);
        Require(values == expected, "wrong order");
    }
    std::array<Value, 2> values{};
    bool rejected = false;
    try {
        sort(values.data() + 1, values.data(), nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "a reversed range must be rejected");
}

}

int main() {
    CheckAlign();
    CheckAlignFaults();
    CheckSort<std::uint64_t>(SortLong, [](std::uint64_t left, std::uint64_t right) { return left < right; });
    CheckSort<char>(SortCharacter, [](char left, char right) { return static_cast<signed char>(left) < static_cast<signed char>(right); });
    for (const std::int64_t seconds : {std::int64_t{0}, std::int64_t{-1}, std::int64_t{1766620800}, std::int64_t{-9223372036854}, std::int64_t{9223372036854}}) {
        const std::int64_t point = FromTime(seconds);
        Require(point == seconds * 1000000 && ToTime(&point) == seconds, "from_time_t is not the inverse of to_time_t");
    }
    std::puts("libc++ align and sort checks passed");
    return 0;
}
