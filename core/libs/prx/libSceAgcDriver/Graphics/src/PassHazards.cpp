#include "prx/libSceAgcDriver/Graphics/include/PassHazards.hpp"
#include <algorithm>

namespace AgcDriver::Graphics {

void GuestRangeSet::Insert(std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) return;
    auto first = std::lower_bound(ranges.begin(), ranges.end(), begin, [](const auto& range, std::uint64_t value) { return range.second < value; });
    auto last = first;
    while (last != ranges.end() && last->first <= end) {
        begin = std::min(begin, last->first);
        end = std::max(end, last->second);
        ++last;
    }
    if (first == last) {
        ranges.insert(first, {begin, end});
        return;
    }
    *first = {begin, end};
    ranges.erase(first + 1, last);
}

bool GuestRangeSet::Overlaps(std::uint64_t begin, std::uint64_t end) const {
    if (begin >= end) return false;
    const auto it = std::upper_bound(ranges.begin(), ranges.end(), begin, [](std::uint64_t value, const auto& range) { return value < range.second; });
    return it != ranges.end() && it->first < end;
}

void DispatchRunAccess::Add(std::span<const Access> accesses) {
    for (const auto& access : accesses) {
        auto& kind = kinds[kindOf(access)];
        ((access[2] & Written) != 0 ? kind.writes : kind.reads).Insert(access[0], access[1]);
    }
}

bool DispatchRunAccess::Conflicts(std::span<const Access> accesses) const {
    return std::any_of(accesses.begin(), accesses.end(), [&](const Access& access) {
        const auto& kind = kinds[kindOf(access)];
        if (kind.writes.Overlaps(access[0], access[1])) return true;
        return (access[2] & Written) != 0 && kind.reads.Overlaps(access[0], access[1]);
    });
}

void DispatchRunAccess::Clear() {
    for (auto& kind : kinds) {
        kind.reads.Clear();
        kind.writes.Clear();
    }
}

bool PassHazards::overlapsAny(const GuestRangeSet& set, GuestRangeList ranges) const {
    if (set.Empty()) return false;
    return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return set.Overlaps(range.first, range.second); });
}

PassHazard PassHazards::Check(const PassAccess& access, bool samePass) const {
    const auto touchesMemory = [](const PassAccess& use) {
        const auto nonEmpty = [](GuestRangeList ranges) { return std::any_of(ranges.begin(), ranges.end(), [](const auto& range) { return range.first < range.second; }); };
        return use.anyReads || use.anyWrites || nonEmpty(use.reads) || nonEmpty(use.writes) || nonEmpty(use.writeOnly) || nonEmpty(use.atomics);
    };
    const bool earlierTouches = anyReads || anyWrites || !reads.Empty() || !writes.Empty() || !writeOnly.Empty() || !atomics.Empty();
    if ((access.anyWrites && earlierTouches) || (anyWrites && touchesMemory(access))) return PassHazard::UnknownWrite;
    const auto nonEmpty = [](GuestRangeList ranges) { return std::any_of(ranges.begin(), ranges.end(), [](const auto& range) { return range.first < range.second; }); };
    const bool writesRanges = nonEmpty(access.writes) || nonEmpty(access.writeOnly) || nonEmpty(access.atomics);
    if ((access.anyReads && (!writes.Empty() || !writeOnly.Empty() || !atomics.Empty())) || (anyReads && writesRanges)) return PassHazard::UnknownRead;
    if (overlapsAny(atomics, access.reads)) return PassHazard::ReadAfterWrite;
    if (overlapsAny(atomics, access.writes) || overlapsAny(atomics, access.writeOnly) || overlapsAny(writes, access.atomics) || overlapsAny(writeOnly, access.atomics)) return PassHazard::WriteAfterWrite;
    if (overlapsAny(reads, access.atomics)) return PassHazard::WriteAfterRead;
    if (overlapsAny(writes, access.reads) || overlapsAny(writeOnly, access.reads)) return PassHazard::ReadAfterWrite;
    if (overlapsAny(writes, access.writes) || overlapsAny(writeOnly, access.writes) || overlapsAny(writes, access.writeOnly)) return PassHazard::WriteAfterWrite;
    if (overlapsAny(reads, access.writes) || overlapsAny(reads, access.writeOnly)) return PassHazard::WriteAfterRead;
    const auto conflicts = [](bool earlier, bool later) { return earlier || later; };
    const auto attachmentsOverlap = [](const Attachment& seen, const PassAttachment& incoming) {
        if (seen.image != incoming.image) return false;
        if (seen.sliceCount == 0 || incoming.sliceCount == 0) return true;
        return seen.mip == incoming.mip && seen.firstSlice < incoming.firstSlice + incoming.sliceCount && incoming.firstSlice < seen.firstSlice + seen.sliceCount;
    };
    const auto seenImage = [&](VkImage image, bool written) {
        const auto it = images.find(image);
        return it != images.end() && conflicts(it->second, written);
    };
    for (const auto& [image, written] : access.images) {
        if (image == VK_NULL_HANDLE) continue;
        if (seenImage(image, written)) return PassHazard::Image;
        const auto it = attachments.find(image);
        if (it != attachments.end() && std::any_of(it->second.begin(), it->second.end(), [&](const Attachment& seen) { return conflicts(seen.written, written); })) return PassHazard::Image;
    }
    for (const auto& incoming : access.attachments) {
        if (incoming.image == VK_NULL_HANDLE) continue;
        if (seenImage(incoming.image, incoming.written)) return PassHazard::Image;
        const auto it = attachments.find(incoming.image);
        if (it != attachments.end() && std::any_of(it->second.begin(), it->second.end(), [&](const Attachment& seen) { return attachmentsOverlap(seen, incoming) && !(samePass && seen.pass == pass) && conflicts(seen.written, incoming.written); })) return PassHazard::Image;
    }
    return PassHazard::None;
}

void PassHazards::Add(const PassAccess& access) {
    for (const auto& [begin, end] : access.reads) reads.Insert(begin, end);
    for (const auto& [begin, end] : access.writes) writes.Insert(begin, end);
    for (const auto& [begin, end] : access.writeOnly) writeOnly.Insert(begin, end);
    for (const auto& [begin, end] : access.atomics) atomics.Insert(begin, end);
    for (const auto& [image, written] : access.images) {
        if (image == VK_NULL_HANDLE) continue;
        auto& seen = images.try_emplace(image, false).first->second;
        seen = seen || written;
    }
    for (const auto& incoming : access.attachments) {
        if (incoming.image == VK_NULL_HANDLE) continue;
        auto& seen = attachments[incoming.image];
        const auto it = std::find_if(seen.begin(), seen.end(), [&](const Attachment& known) { return known.pass == pass && known.mip == incoming.mip && known.firstSlice == incoming.firstSlice && known.sliceCount == incoming.sliceCount; });
        if (it == seen.end()) seen.push_back({incoming.image, incoming.written, pass, incoming.mip, incoming.firstSlice, incoming.sliceCount});
        else it->written = it->written || incoming.written;
    }
    anyReads = anyReads || access.anyReads;
    anyWrites = anyWrites || access.anyWrites;
}

void PassHazards::SealWriteOnly() {
    for (const auto& [begin, end] : writeOnly.Ranges()) writes.Insert(begin, end);
    for (const auto& [begin, end] : atomics.Ranges()) writes.Insert(begin, end);
    writeOnly.Clear();
    atomics.Clear();
}

void PassHazards::Clear() {
    reads.Clear();
    writes.Clear();
    writeOnly.Clear();
    atomics.Clear();
    images.clear();
    attachments.clear();
    anyReads = anyWrites = false;
}

bool PassHazards::Empty() const {
    return reads.Empty() && writes.Empty() && writeOnly.Empty() && atomics.Empty() && images.empty() && attachments.empty() && !anyReads && !anyWrites;
}

}
