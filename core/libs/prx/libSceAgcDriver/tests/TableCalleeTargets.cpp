#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/TableCalleeTargets.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckLargeTable() {
    constexpr std::size_t entryCount = 65536u;
    constexpr std::size_t entryStride = 16u;
    std::vector<std::uint8_t> table(entryCount * entryStride);
    for (std::size_t index = 0; index < entryCount; ++index) {
        const auto target = 0x100000000ull + index * 0x1000ull;
        std::memcpy(table.data() + index * entryStride, &target, sizeof(target));
    }

    AgcDriver::DriverDetail::TableCalleeTargets targets(64u);
    for (std::size_t offset = 0; offset + sizeof(std::uint64_t) <= table.size(); offset += entryStride) {
        std::uint64_t target = 0;
        std::memcpy(&target, table.data() + offset, sizeof(target));
        targets.Add(target, static_cast<std::uint32_t>(offset));
    }
    Check(targets.TooManyTargets(), "a 1 MiB table with 65,536 distinct targets was not rejected");
    Check(targets.Targets().size() == 65u, "large-table target collection retained more than the limit plus one");
    for (std::size_t index = 0; index < targets.Targets().size(); ++index) {
        Check(targets.Targets()[index].first == 0x100000000ull + index * 0x1000ull,
            "large-table target collection changed first-seen target order");
        Check(targets.Targets()[index].second == index * entryStride,
            "large-table target collection changed the first entry offset");
    }
}

void CheckDuplicates() {
    AgcDriver::DriverDetail::TableCalleeTargets targets(3u);
    targets.Add(0x2000u, 16u);
    targets.Add(0x1000u, 32u);
    targets.Add(0x2000u, 48u);
    targets.Add(0u, 64u);
    targets.Add(0x3000u, 80u);
    Check(!targets.TooManyTargets() && targets.Targets().size() == 3u,
        "zero or duplicate table entries consumed the distinct-target limit");
    Check(targets.Targets()[0] == AgcDriver::DriverDetail::TableCalleeTargets::Target{0x2000u, 16u},
        "duplicate table entries did not preserve the first offset and order");
    targets.Add(0x4000u, 96u);
    targets.Add(0x5000u, 112u);
    Check(targets.TooManyTargets() && targets.Targets().size() == 4u,
        "target collection did not stop at the limit plus one distinct target");
}

}

int main() {
    try {
        CheckLargeTable();
        CheckDuplicates();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "table callee targets: %s\n", error.what());
        return 1;
    }
    std::puts("table callee target tests passed");
    return 0;
}
