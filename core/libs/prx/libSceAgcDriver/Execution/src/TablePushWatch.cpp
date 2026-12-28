#include "prx/libSceAgcDriver/Execution/include/TablePushWatch.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"

namespace AgcDriver {

namespace {

constexpr std::size_t MaxBlocks = std::size_t{1} << 20u;

}

TablePushWatch::TablePushWatch(PushPages& pages) : pages(pages), seenLayout(GuestAllocations::GuestAllocationsGeneration_nid_postfix()) {}

std::uint64_t TablePushWatch::Watch(std::uint64_t address, std::uint64_t bytes) {
    if (pages.ArmingHeld(address, static_cast<std::size_t>(bytes))) return Deferred;
    const std::lock_guard lock(mutex);
    drain();
    const auto end = address + bytes;
    const auto refused = [&] { return pages.ArmingHeld(address, static_cast<std::size_t>(bytes)) ? Deferred : 0u; };
    const bool armed = subscription.Cover(pages, address, end) == PushCoverage::Trapped;
    static_cast<void>(subscription.HoldAndArm(pages, address, end));
    if (subscription.Cover(pages, address, end) != PushCoverage::Trapped) return refused();
    if (!armed) {
        const auto first = address & ~(PushSubscription::BlockBytes - 1u);
        const auto last = (end + PushSubscription::BlockBytes - 1u) & ~(PushSubscription::BlockBytes - 1u);
        static_cast<void>(GuestMemory::CollectWritesUncached(first, static_cast<std::size_t>(last - first)));
        drain();
        if (subscription.Cover(pages, address, end) != PushCoverage::Trapped) return refused();
    }
    return ++epoch;
}

bool TablePushWatch::Unchanged(std::uint64_t address, std::uint64_t bytes, std::uint64_t token) {
    if (token == Deferred) return false;
    const std::lock_guard lock(mutex);
    if (!subscription.Live()) return false;
    drain();
    if (token <= floor) return false;
    const auto end = address + bytes;
    for (auto block = address / PushSubscription::BlockBytes; block <= (end - 1u) / PushSubscription::BlockBytes; ++block) {
        const auto found = blocks.find(block);
        if (found == blocks.end() || found->second.epoch < token) continue;
        const auto blockBegin = block * PushSubscription::BlockBytes;
        for (std::uint32_t page = 0; page < PushSubscription::BlockBytes / PushSubscription::PageBytes; ++page) {
            if ((found->second.pages & (1u << page)) == 0u) continue;
            const auto pageBegin = blockBegin + page * PushSubscription::PageBytes;
            if (pageBegin < end && address < pageBegin + PushSubscription::PageBytes) return false;
        }
    }
    return true;
}

void TablePushWatch::drain() {
    const auto layout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (layout != seenLayout) {
        seenLayout = layout;
        floor = epoch;
        blocks.clear();
    }
    const auto dirty = [&](std::uint64_t block, std::uint16_t written) {
        if (blocks.size() >= MaxBlocks) {
            floor = epoch;
            blocks.clear();
        }
        auto& marked = blocks[block];
        marked.epoch = ++epoch;
        marked.pages |= written;
    };
    for (const auto& [block, written] : subscription.TakeDirtyPages()) dirty(block, written);
    for (const auto& write : subscription.TakeProducerWrites()) {
        for (auto block = write.begin / PushSubscription::BlockBytes; block <= (write.end - 1u) / PushSubscription::BlockBytes; ++block) {
            const auto blockBegin = block * PushSubscription::BlockBytes;
            std::uint16_t written = 0;
            for (std::uint32_t page = 0; page < PushSubscription::BlockBytes / PushSubscription::PageBytes; ++page) {
                const auto pageBegin = blockBegin + page * PushSubscription::PageBytes;
                if (pageBegin < write.end && write.begin < pageBegin + PushSubscription::PageBytes) written = static_cast<std::uint16_t>(written | (1u << page));
            }
            dirty(block, written);
        }
    }
}

}
