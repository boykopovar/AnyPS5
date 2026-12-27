#include "prx/libc/include/Api.hpp"

#include <algorithm>
#include <array>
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
    CheckSort<std::uint64_t>(SortLong, [](std::uint64_t left, std::uint64_t right) { return left < right; });
    CheckSort<char>(SortCharacter, [](char left, char right) { return static_cast<signed char>(left) < static_cast<signed char>(right); });
    for (const std::int64_t seconds : {std::int64_t{0}, std::int64_t{-1}, std::int64_t{1766620800}, std::int64_t{-9223372036854}, std::int64_t{9223372036854}}) {
        const std::int64_t point = FromTime(seconds);
        Require(point == seconds * 1000000 && ToTime(&point) == seconds, "from_time_t is not the inverse of to_time_t");
    }
    std::puts("libc++ align and sort checks passed");
    return 0;
}
