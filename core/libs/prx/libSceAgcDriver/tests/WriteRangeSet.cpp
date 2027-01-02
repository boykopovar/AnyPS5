#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/WriteRangeSet.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>
#include <vector>

namespace {

using AgcDriver::DriverDetail::WriteRangeSet;
using Range = std::pair<std::uint64_t, std::uint64_t>;

bool Naive(const std::vector<Range>& ranges, std::uint64_t begin, std::uint64_t end) {
    for (const auto& [first, last] : ranges) {
        if (first < end && begin < last) return true;
    }
    return false;
}

void Require(bool condition, const char* message, std::uint64_t round, std::uint64_t begin, std::uint64_t end) {
    if (condition) return;
    std::fprintf(stderr, "FAIL round %llu query [0x%llx, 0x%llx): %s\n", static_cast<unsigned long long>(round), static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end), message);
    std::exit(1);
}

void CheckFixed() {
    WriteRangeSet set;
    set.Add(0x100, 0x200);
    set.Add(0x200, 0x300);
    Require(!set.Overlaps(0x200, 0x200), "an empty query at the seam of two touching writes overlapped", 0, 0x200, 0x200);
    Require(set.Overlaps(0x1ff, 0x201), "a query across the seam did not overlap", 0, 0x1ff, 0x201);
    set.Add(0x150, 0x250);
    Require(set.Overlaps(0x200, 0x200), "an empty query inside a write did not overlap", 0, 0x200, 0x200);
    set.Add(0x500, 0x500);
    Require(set.Overlaps(0x4ff, 0x501), "a query around an empty write did not overlap", 0, 0x4ff, 0x501);
    Require(!set.Overlaps(0x500, 0x501), "a query starting at an empty write overlapped", 0, 0x500, 0x501);
    Require(!set.Overlaps(0x300, 0x400), "a query after the writes overlapped", 0, 0x300, 0x400);
    Require(set.Overlaps(0x300, 0x200), "a reversed query was not treated conservatively", 0, 0x300, 0x200);
}

void CheckRandom() {
    std::mt19937_64 random(0x5eedu);
    for (std::uint64_t round = 0; round < 3000; ++round) {
        const std::uint64_t space = round % 3 == 0 ? 64 : round % 3 == 1 ? 4096 : 1u << 20;
        WriteRangeSet set;
        std::vector<Range> naive;
        const auto adds = 1 + random() % 200;
        for (std::uint64_t i = 0; i < adds; ++i) {
            const auto begin = random() % space;
            const auto length = random() % 7 == 0 ? 0 : random() % (space / 8 + 1);
            set.Add(begin, begin + length);
            naive.emplace_back(begin, begin + length);
            for (int query = 0; query < 8; ++query) {
                const auto first = random() % (space + 16);
                const auto last = first + (random() % 5 == 0 ? 0 : random() % (space / 4 + 1));
                Require(set.Overlaps(first, last) == Naive(naive, first, last), "the set and the linear scan disagree", round, first, last);
            }
        }
    }
}

void CheckDescending() {
    WriteRangeSet set;
    constexpr std::uint64_t Count = 1u << 16;
    for (std::uint64_t i = Count; i > 0; --i) {
        const auto begin = 0x100000u + (i - 1) * 0x100u;
        set.Add(begin, begin + 0x20u);
    }
    for (std::uint64_t i = 0; i < Count; ++i) {
        const auto begin = 0x100000u + i * 0x100u;
        Require(set.Overlaps(begin, begin + 0x20u), "a descending disjoint write was not found", i, begin, begin + 0x20u);
        Require(!set.Overlaps(begin + 0x20u, begin + 0x100u), "a gap between descending writes overlapped", i, begin + 0x20u, begin + 0x100u);
    }
}

}

int main() {
    CheckFixed();
    CheckRandom();
    CheckDescending();
    std::puts("the write range set answers overlap queries like a linear scan of every write");
    return 0;
}
