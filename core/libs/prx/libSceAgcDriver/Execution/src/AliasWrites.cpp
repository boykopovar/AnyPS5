#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace AgcDriver::GuestMemory {

namespace {

constexpr std::size_t WriteBlockBytes = 65536;

}

bool AliasTracking() {
    static const bool enabled = std::getenv("APS5_NO_ALIAS_WRITES") == nullptr;
    return enabled;
}

void AliasWrittenRanges(std::uint64_t address, std::size_t bytes, std::uint64_t generation, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    if (!AliasTracking() || generation == 0 || bytes == 0) return;
    std::vector<DirectMemoryAlias> aliases(64);
    auto count = DirectMemoryAliases_nid_postfix(static_cast<std::uintptr_t>(address), bytes, aliases.data(), aliases.size());
    while (count > aliases.size()) {
        aliases.resize(count);
        count = DirectMemoryAliases_nid_postfix(static_cast<std::uintptr_t>(address), bytes, aliases.data(), aliases.size());
    }
    aliases.resize(count);
    for (const auto& alias : aliases) {
        for (std::size_t offset = 0; offset < alias.bytes;) {
            const auto at = alias.alias + offset;
            const auto length = std::min<std::size_t>(alias.bytes - offset, WriteBlockBytes - at % WriteBlockBytes);
            if (WrittenBesidesImageSavesSince(at, length, generation)) {
                const auto begin = static_cast<std::uint64_t>(alias.address) + offset;
                if (!ranges.empty() && ranges.back().second == begin) ranges.back().second = begin + length;
                else ranges.emplace_back(begin, begin + length);
            }
            offset += length;
        }
    }
}

}
