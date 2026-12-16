#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STAGEDRESIDENCY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STAGEDRESIDENCY_HPP

#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Recorder;
struct ResidentShadow;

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

struct StagedCopyBack {
    const std::shared_ptr<Buffer>& buffer;
    const std::shared_ptr<Buffer>& snapshot;
    VkBuffer copySource;
    std::uint64_t copySourceBase;
    VkDeviceAddress copySourceAddress;
    std::uint64_t begin;
    std::uint64_t end;
};

enum class ResidentLand : std::uint8_t { Access, Label, Refused, Evicted, Retired, Unstaged };
bool ResidentShadowsOverlap(std::uint64_t address, std::size_t bytes);
bool ResidentTrapsShareBlocks(std::uint64_t address, std::size_t bytes);
bool LandResidentShadows(std::uint64_t address, std::size_t bytes, ResidentLand cause, bool wait = false, VkDevice device = VK_NULL_HANDLE);
void SettleResidentShadowsAtLabel(bool (*trap)(std::uint64_t address, std::size_t bytes), VkDevice device = VK_NULL_HANDLE);
void SetResidentShadowCapForTests(std::size_t entries);

class ResidentJoinScope {
public:
    explicit ResidentJoinScope(std::vector<std::pair<std::uint64_t, std::uint64_t>> keys);
    ~ResidentJoinScope();
    ResidentJoinScope(const ResidentJoinScope&) = delete;
    ResidentJoinScope& operator=(const ResidentJoinScope&) = delete;

private:
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keys;
    const std::vector<std::pair<std::uint64_t, std::uint64_t>>* previous;
};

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

class AliasFence {
public:
    AliasFence(std::uint64_t base, std::uint64_t bytes);
    ~AliasFence();
    AliasFence(const AliasFence&) = delete;
    AliasFence& operator=(const AliasFence&) = delete;
    bool Held() const { return held; }

private:
    std::pair<std::uint64_t, std::uint64_t> span{};
    bool registered = false;
    bool held = true;
};

bool AnyOwed();
void ClearShared(VkDevice device);
bool OwedOn(VkDevice device, VkBuffer buffer);
void LandForRetire(VkDevice device, VkBuffer buffer, const std::function<bool(std::uint64_t, std::uint64_t)>& registered);
bool LandOver(std::uint64_t begin, std::uint64_t end, ResidentLand cause, bool wait = false);
std::vector<ShadowBdaOverlay> BdaOverlays(const Context& context, std::uint64_t begin, std::uint64_t end, std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::vector<std::pair<std::uint64_t, std::uint64_t>>& keys);
std::shared_ptr<Buffer> SharedShadow(const Context& context, std::uint64_t begin, std::uint64_t end, VkBufferUsageFlags usage);
std::shared_ptr<ResidentShadow> Joinable(const Context& context, const Recorder& recorder, std::uint64_t begin, std::uint64_t end, const Buffer& buffer, VkBuffer copySource, std::uint64_t copySourceBase);
std::uint64_t AliasGeneration(const ResidentShadow& shadow);
void CountJoined(std::size_t uses);
void Forget(std::uint64_t begin, std::uint64_t end);
std::shared_ptr<ResidentShadow> Keep(const Context& context, Recorder& recorder, const StagedCopyBack& kept);
void Owe(ResidentShadow& shadow, std::uint64_t from, std::uint64_t to);
void SettleUse(Recorder& recorder, const Context& context, const std::shared_ptr<ResidentShadow>& shadow, bool resident);
void NoteUse(ResidentShadow& shadow, const Context& context, const Recorder& recorder, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const std::pair<std::uint64_t, std::uint64_t>> reach, std::optional<std::uint64_t> carriedAliasGeneration);

}

}

#endif
