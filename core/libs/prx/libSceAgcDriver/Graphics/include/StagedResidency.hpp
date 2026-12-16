#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STAGEDRESIDENCY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STAGEDRESIDENCY_HPP

#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Recorder;

using GuestViews = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

enum class ViewListing : std::uint8_t { Listed, Unwatched, Refused, Capped };

struct GuestTopology {
    ViewListing listing = ViewListing::Refused;
    std::uint64_t stamp = 0;
    GuestViews views;
    std::uint64_t serial = 0;

    bool operator==(const GuestTopology& other) const {
        return listing == other.listing && stamp == other.stamp && views == other.views;
    }
};

inline bool SingleGuestView(const GuestTopology& topology, std::uint64_t begin, std::uint64_t end) {
    if (topology.listing == ViewListing::Unwatched) return true;
    return topology.listing == ViewListing::Listed && topology.views.size() == 1 && topology.views.front() == std::pair{begin, end};
}

void ClearResidentRanges(VkDevice device);
struct ResidentStatistics {
    std::size_t resident = 0;
    std::uint64_t promoted = 0, bound = 0, skipped = 0, copied = 0, invalidated = 0;
};
ResidentStatistics ResidentCounts();
using ResidentCopyHook = void (*)(std::uint64_t begin, std::uint64_t end, bool copied);
void SetResidentCopyHookForTests(ResidentCopyHook hook);

namespace StagedResidency {

constexpr std::uint64_t MinBytes = 65536;

bool Used(const Context& context, std::uint64_t begin, std::uint64_t end, bool count);
bool Holds(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer);
void Refuse(std::uint64_t begin, std::uint64_t end);
std::shared_ptr<Buffer> PromotedShadow(const Context& context, std::uint64_t begin, std::uint64_t end, bool only);
bool CopyInCurrent(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, const Recorder& recorder, bool pendingWriter);
void NoteCopiedIn(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer);
void NoteStagedWrite(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t generation);
bool KeepsHostCopy(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer);
void NoteCopiedBack(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t from, Buffer& readback);

struct DirectWriteMark {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const Buffer* buffer = nullptr;
    bool current = false;
    std::uint64_t marked = 0;
};
bool ProbeDirectWrite(DirectWriteMark& mark);
void SettleDirectWrites(std::span<const DirectWriteMark> marks, const Recorder& recorder);

}

}

#endif
