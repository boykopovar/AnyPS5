#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/WrittenBufferIndex.hpp"
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::DriverDetail::WrittenBuffer;
using AgcDriver::DriverDetail::WrittenBufferIndex;

constexpr std::uint64_t Base = std::uint64_t{1} << 32;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

WrittenBuffer Make(std::uint64_t begin, std::uint64_t end, std::uint64_t serial) {
    return WrittenBuffer{1, begin, end, serial, 0, false};
}

std::optional<WrittenBuffer> Scan(const WrittenBufferIndex& index, std::uint64_t begin, std::uint64_t end) {
    for (auto it = index.Entries().rbegin(); it != index.Entries().rend(); ++it) {
        if (begin < it->end && it->begin < end) return *it;
    }
    return std::nullopt;
}

void RequireSame(const WrittenBufferIndex& index, std::uint64_t begin, std::uint64_t end) {
    const auto expected = Scan(index, begin, end);
    const auto found = index.Newest(begin, end);
    if (expected.has_value() == found.has_value() && (!found || found->serial == expected->serial)) return;
    std::ostringstream text;
    text << std::hex << "query 0x" << begin << "..0x" << end << " differs from the linear scan";
    throw std::runtime_error(text.str());
}

std::uint64_t Length(std::mt19937_64& random) {
    const auto kind = random() % 100;
    if (kind < 3) return 0;
    if (kind < 70) return 4 * (1 + random() % 1024);
    if (kind < 95) return 4 * (1 + random() % 65536);
    return 0x200000 + random() % 0x600000;
}

void NewestOverlapWins() {
    WrittenBufferIndex index(8);
    index.Push(Make(Base, Base + 16, 1));
    index.Push(Make(Base + 8, Base + 32, 2));
    Require(index.Newest(Base + 8, Base + 12)->serial == 2, "the newer of two overlapping writers was not returned");
    Require(index.Newest(Base, Base + 4)->serial == 1, "the only writer of a range was not returned");
    Require(!index.Newest(Base + 32, Base + 36), "a range nothing wrote returned a writer");
}

void OldestEvicted() {
    WrittenBufferIndex index(2);
    index.Push(Make(Base, Base + 4, 1));
    index.Push(Make(Base + 0x100000, Base + 0x100004, 2));
    index.Push(Make(Base + 0x200000, Base + 0x200004, 3));
    Require(index.Entries().size() == 2, "the ring kept more entries than its capacity");
    Require(!index.Newest(Base, Base + 4), "an evicted writer was returned");
    Require(index.Newest(Base + 0x200000, Base + 0x200004)->serial == 3, "the newest writer was not returned after an eviction");
}

void CoveringWritersKeepHistory() {
    constexpr std::uint64_t granule = 65536;
    WrittenBufferIndex index(5);
    const auto push = [&](std::uint64_t begin, std::uint64_t end, std::uint32_t writer) {
        auto value = std::make_shared<const std::vector<std::byte>>();
        index.Push(WrittenBuffer{100 + writer, begin, end, 7, writer, bool(writer % 2), value, 200 + writer});
        return value;
    };
    const auto first = push(Base + granule, Base + 20 * granule, 1);
    const auto second = push(Base, Base + 24 * granule, 2);
    const auto local = push(Base + 3 * granule, Base + 3 * granule + 8, 3);
    const auto requireWriter = [&](std::uint64_t begin, std::uint64_t end, std::uint32_t writer, const auto& value) {
        const auto found = index.Newest(begin, end);
        Require(found && found->program == 100 + writer && found->serial == 7 && found->queue == writer &&
                found->atomic == bool(writer % 2) && found->generation == 200 + writer && found->value == value,
                "the newest writer's payload was not preserved");
    };
    requireWriter(Base + 3 * granule, Base + 3 * granule + 1, 3, local);
    requireWriter(Base + 10 * granule, Base + 10 * granule + 1, 2, second);
    Require(index.Entries().front().value == first, "a covered write disappeared from the history");
    const auto partial = push(Base + 2 * granule, Base + 19 * granule, 4);
    requireWriter(Base + 3 * granule - 4, Base + 3 * granule + 4, 4, partial);
    requireWriter(Base, Base + 4, 2, second);
    requireWriter(Base, Base + 24 * granule, 4, partial);
    for (std::uint32_t writer = 5; writer <= 6; ++writer) {
        const auto begin = Base + (80 + writer) * granule;
        push(begin, begin + 4, writer);
    }
    Require(index.Entries().size() == 5 && index.Entries().front().value == second, "eviction changed the order of retained writes");
    requireWriter(Base, Base + 4, 2, second);
    push(Base + 87 * granule, Base + 87 * granule + 4, 7);
    Require(!index.Newest(Base, Base + 4), "a covered write survived the eviction of its covering writer");
    requireWriter(Base + 3 * granule, Base + 3 * granule + 1, 4, partial);
    push(Base + 88 * granule, Base + 88 * granule + 4, 8);
    push(Base + 89 * granule, Base + 89 * granule + 4, 9);
    Require(!index.Newest(Base + 3 * granule, Base + 3 * granule + 1), "an evicted wide writer still overlaps a local query");
}

void MatchesLinearScan() {
    std::mt19937_64 random(0x5eed);
    WrittenBufferIndex index(64);
    for (std::uint64_t serial = 1; serial <= 20000; ++serial) {
        const auto begin = Base + 4 * (random() % (0x800000 / 4));
        index.Push(Make(begin, begin + Length(random), serial));
        Require(index.Entries().size() <= 64, "the ring kept more entries than its capacity");
        for (int query = 0; query < 8; ++query) {
            const auto at = Base + 4 * (random() % (0xa00000 / 4));
            RequireSame(index, at, at + Length(random));
        }
    }
}

}

int main() {
    try {
        NewestOverlapWins();
        OldestEvicted();
        CoveringWritersKeepHistory();
        MatchesLinearScan();
    } catch (const std::exception& error) {
        std::cerr << "written buffer index tests failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "written buffer index tests passed\n";
    return 0;
}
