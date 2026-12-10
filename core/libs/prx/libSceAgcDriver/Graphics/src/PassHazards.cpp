#include "prx/libSceAgcDriver/Graphics/include/PassHazards.hpp"
#include <algorithm>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint64_t BlockShift = 16;
constexpr std::uint64_t MaskBits = 256;

std::uint64_t imageBit(VkImage image) {
    auto value = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(image));
    value ^= value >> 16;
    value *= 0x9e3779b97f4a7c15ull;
    return std::uint64_t{1} << (value >> 58);
}

void markMask(std::array<std::uint64_t, 4>& mask, bool& full, std::uint64_t begin, std::uint64_t end) {
    if (full || begin >= end) return;
    const auto first = begin >> BlockShift;
    const auto last = (end - 1) >> BlockShift;
    if (last - first + 1 >= MaskBits) {
        full = true;
        mask = {~std::uint64_t{0}, ~std::uint64_t{0}, ~std::uint64_t{0}, ~std::uint64_t{0}};
        return;
    }
    for (auto block = first; block <= last; ++block) {
        const auto bit = block & (MaskBits - 1);
        mask[bit >> 6] |= std::uint64_t{1} << (bit & 63);
    }
}

bool maskMayOverlap(const std::array<std::uint64_t, 4>& mask, bool full, std::uint64_t begin, std::uint64_t end) {
    if (full) return true;
    const auto first = begin >> BlockShift;
    const auto last = (end - 1) >> BlockShift;
    if (last - first + 1 >= MaskBits) return true;
    for (auto block = first; block <= last; ++block) {
        const auto bit = block & (MaskBits - 1);
        if ((mask[bit >> 6] & (std::uint64_t{1} << (bit & 63))) != 0) return true;
    }
    return false;
}

}

void GuestRangeSet::Insert(std::uint64_t begin, std::uint64_t end) {
    if (begin >= end) return;
    if (!ranges.empty()) {
        auto& back = ranges.back();
        if (begin >= back.first && end <= back.second) return;
        if (begin > back.second) {
            markMask(mask, full, begin, end);
            ranges.emplace_back(begin, end);
            return;
        }
        if (begin >= back.first && begin <= back.second) {
            markMask(mask, full, back.second, end);
            back.second = end;
            return;
        }
    }
    markMask(mask, full, begin, end);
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
    if (begin >= end || ranges.empty()) return false;
    if (!maskMayOverlap(mask, full, begin, end)) return false;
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
        const auto bit = imageBit(image);
        if ((imageMask & bit) != 0 && std::any_of(images.begin(), images.end(), [&](const auto& seen) { return seen.first == image && conflicts(seen.second, written); })) return PassHazard::Image;
        if ((attachmentMask & bit) != 0 && std::any_of(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return seen.image == image && conflicts(seen.written, written); })) return PassHazard::Image;
    }
    for (const auto& incoming : access.attachments) {
        if (incoming.image == VK_NULL_HANDLE) continue;
        const auto bit = imageBit(incoming.image);
        if ((imageMask & bit) != 0 && std::any_of(images.begin(), images.end(), [&](const auto& seen) { return seen.first == incoming.image && conflicts(seen.second, incoming.written); })) return PassHazard::Image;
        if ((attachmentMask & bit) != 0 && std::any_of(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return attachmentsOverlap(seen, incoming) && !(samePass && seen.pass == pass) && conflicts(seen.written, incoming.written); })) return PassHazard::Image;
    }
    return PassHazard::None;
}

void PassHazards::Add(const PassAccess& access) {
    for (const auto& [begin, end] : access.reads) reads.Insert(begin, end);
    for (const auto& [begin, end] : access.writes) writes.Insert(begin, end);
    for (const auto& [begin, end] : access.writeOnly) writeOnly.Insert(begin, end);
    for (const auto& [image, written] : access.images) {
        if (image == VK_NULL_HANDLE) continue;
        const auto bit = imageBit(image);
        if ((imageMask & bit) == 0) {
            images.emplace_back(image, written);
            imageMask |= bit;
            continue;
        }
        const auto it = std::find_if(images.begin(), images.end(), [&](const auto& seen) { return seen.first == image; });
        if (it == images.end()) images.emplace_back(image, written);
        else it->second = it->second || written;
    }
    for (std::size_t idx = 0; idx < access.attachments.size(); ++idx) {
        const auto& incoming = access.attachments[idx];
        if (incoming.image == VK_NULL_HANDLE) continue;
        if (idx < attachments.size()) {
            auto& same = attachments[idx];
            if (same.image == incoming.image && same.pass == pass && same.mip == incoming.mip && same.firstSlice == incoming.firstSlice && same.sliceCount == incoming.sliceCount) {
                same.written = same.written || incoming.written;
                continue;
            }
        }
        const auto bit = imageBit(incoming.image);
        if ((attachmentMask & bit) == 0) {
            attachments.push_back({incoming.image, incoming.written, pass, incoming.mip, incoming.firstSlice, incoming.sliceCount});
            attachmentMask |= bit;
            continue;
        }
        const auto it = std::find_if(attachments.begin(), attachments.end(), [&](const Attachment& seen) { return seen.image == incoming.image && seen.pass == pass && seen.mip == incoming.mip && seen.firstSlice == incoming.firstSlice && seen.sliceCount == incoming.sliceCount; });
        if (it == attachments.end()) attachments.push_back({incoming.image, incoming.written, pass, incoming.mip, incoming.firstSlice, incoming.sliceCount});
        else it->written = it->written || incoming.written;
    }
    anyReads = anyReads || access.anyReads;
    anyWrites = anyWrites || access.anyWrites;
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
    imageMask = 0;
    attachmentMask = 0;
    anyReads = anyWrites = false;
}

bool PassHazards::Empty() const {
    return reads.Empty() && writes.Empty() && writeOnly.Empty() && images.empty() && attachments.empty() && !anyReads && !anyWrites;
}

}
