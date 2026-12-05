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

bool PassHazards::overlapsAny(const GuestRangeSet& set, GuestRangeList ranges) const {
    if (set.Empty()) return false;
    return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return set.Overlaps(range.first, range.second); });
}

PassHazard PassHazards::Check(const PassAccess& access, bool samePass) const {
    const auto touchesMemory = [](const PassAccess& use) {
        const auto nonEmpty = [](GuestRangeList ranges) { return std::any_of(ranges.begin(), ranges.end(), [](const auto& range) { return range.first < range.second; }); };
        return use.anyReads || use.anyWrites || nonEmpty(use.reads) || nonEmpty(use.writes) || nonEmpty(use.writeOnly);
    };
    const bool earlierTouches = anyReads || anyWrites || !reads.Empty() || !writes.Empty() || !writeOnly.Empty();
    if ((access.anyWrites && earlierTouches) || (anyWrites && touchesMemory(access))) return PassHazard::UnknownWrite;
    const auto nonEmpty = [](GuestRangeList ranges) { return std::any_of(ranges.begin(), ranges.end(), [](const auto& range) { return range.first < range.second; }); };
    const bool writesRanges = nonEmpty(access.writes) || nonEmpty(access.writeOnly);
    if ((access.anyReads && (!writes.Empty() || !writeOnly.Empty())) || (anyReads && writesRanges)) return PassHazard::UnknownRead;
    if (overlapsAny(writes, access.reads) || overlapsAny(writeOnly, access.reads)) return PassHazard::ReadAfterWrite;
    if (overlapsAny(writes, access.writes) || overlapsAny(writeOnly, access.writes) || overlapsAny(writes, access.writeOnly)) return PassHazard::WriteAfterWrite;
    if (overlapsAny(reads, access.writes) || overlapsAny(reads, access.writeOnly)) return PassHazard::WriteAfterRead;
    const auto conflicts = [](bool earlier, bool later) { return earlier || later; };
    const auto attachmentsOverlap = [](const Attachment& seen, const PassAttachment& incoming) {
        if (seen.image != incoming.image) return false;
        if (seen.sliceCount == 0 || incoming.sliceCount == 0) return true;
        return seen.mip == incoming.mip && seen.firstSlice < incoming.firstSlice + incoming.sliceCount && incoming.firstSlice < seen.firstSlice + seen.sliceCount;
    };
    for (const auto& [image, written] : access.images) {
        if (image == VK_NULL_HANDLE) continue;
        if (bindlessImageReads && written) return PassHazard::Image;
        if (std::any_of(images.begin(), images.end(), [&](const auto& seen) { return seen.first == image && conflicts(seen.second, written); })) return PassHazard::Image;
        if (std::any_of(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return seen.image == image && conflicts(seen.written, written); })) return PassHazard::Image;
    }
    for (const auto& incoming : access.attachments) {
        if (incoming.image == VK_NULL_HANDLE) continue;
        if (bindlessImageReads && incoming.written) return PassHazard::Image;
        if (std::any_of(images.begin(), images.end(), [&](const auto& seen) { return seen.first == incoming.image && conflicts(seen.second, incoming.written); })) return PassHazard::Image;
        if (std::any_of(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return attachmentsOverlap(seen, incoming) && !(samePass && seen.pass == pass) && conflicts(seen.written, incoming.written); })) return PassHazard::Image;
    }
    return PassHazard::None;
}

void PassHazards::Add(const PassAccess& access) {
    for (const auto& [begin, end] : access.reads) reads.Insert(begin, end);
    for (const auto& [begin, end] : access.writes) writes.Insert(begin, end);
    for (const auto& [begin, end] : access.writeOnly) writeOnly.Insert(begin, end);
    for (const auto& [image, written] : access.images) {
        if (image == VK_NULL_HANDLE) continue;
        const auto it = std::find_if(images.begin(), images.end(), [&](const auto& seen) { return seen.first == image; });
        if (it == images.end()) images.emplace_back(image, written);
        else it->second = it->second || written;
    }
    for (const auto& incoming : access.attachments) {
        if (incoming.image == VK_NULL_HANDLE) continue;
        const auto it = std::find_if(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return seen.image == incoming.image && seen.pass == pass && seen.mip == incoming.mip && seen.firstSlice == incoming.firstSlice && seen.sliceCount == incoming.sliceCount; });
        if (it == attachments.end()) attachments.push_back({incoming.image, incoming.written, pass, incoming.mip, incoming.firstSlice, incoming.sliceCount});
        else it->written = it->written || incoming.written;
    }
    anyReads = anyReads || access.anyReads;
    anyWrites = anyWrites || access.anyWrites;
    bindlessImageReads = bindlessImageReads || access.bindlessImageReads;
}

void PassHazards::SealWriteOnly() {
    for (const auto& [begin, end] : writeOnly.Ranges()) writes.Insert(begin, end);
    writeOnly.Clear();
}

void PassHazards::Clear() {
    reads.Clear();
    writes.Clear();
    writeOnly.Clear();
    images.clear();
    attachments.clear();
    anyReads = anyWrites = bindlessImageReads = false;
}

bool PassHazards::Empty() const {
    return reads.Empty() && writes.Empty() && writeOnly.Empty() && images.empty() && attachments.empty() && !anyReads && !anyWrites && !bindlessImageReads;
}

}
