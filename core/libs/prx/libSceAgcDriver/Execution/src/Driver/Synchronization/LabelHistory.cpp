#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelWriters.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace AgcDriver::DriverDetail {

void Driver::noteLabelStore(std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t stamp, std::uint32_t queue, bool ordered) {
    if (address % sizeof(std::uint32_t) == 0 && !bytes.empty() && bytes.size() % sizeof(std::uint32_t) == 0) {
        if (auto* writers = TracedLabelWriters()) writers->Note(address, bytes, queue);
        if (LabelLedgerEnabled()) LedgerStored(queue, address, bytes);
    }
    if (!KeepsLabelStore(address, bytes.size())) return;
    const auto generation = GuestMemory::TrackerGeneration();
    std::lock_guard lock(labelStoresMutex);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 4) {
        auto& history = labelStores[address + offset];
        std::shift_right(history.begin(), history.end(), 1);
        history[0].stamp = stamp;
        history[0].queue = queue;
        history[0].generation = generation;
        history[0].ordered = ordered;
        std::memcpy(&history[0].value, bytes.data() + offset, 4);
    }
}

void Driver::noteLabelPass(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    if ((opcode != 0x3c && opcode != 0x93) || packet.size() < 7 || ((packet[1] >> 4u) & 3u) != 1u) return;
    const auto bytes = Pm4::WaitAwaitedBytes(packet);
    const std::uint64_t address = (packet[2] & (bytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
    const auto passed = eventSerial.load(std::memory_order_acquire);
    std::lock_guard lock(labelStoresMutex);
    for (std::size_t offset = 0; offset < bytes; offset += 4) labelTakes.Pass(queue, address + offset, passed);
}

void Driver::retireLabelTakes(std::uint32_t queue, std::uint64_t received) {
    std::lock_guard lock(labelStoresMutex);
    labelTakes.Retire(queue, received);
}

void Driver::noteLabelIssue(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    const auto mayTake = [&](std::uint64_t address, std::uint64_t bytes) {
        for (std::uint64_t offset = 0; offset < bytes; offset += 4) {
            if (labelTakes.MayHavePass(queue, address + offset)) return true;
        }
        return false;
    };
    const auto take = [&](std::uint64_t address, std::uint64_t bytes) {
        for (std::uint64_t offset = 0; offset < bytes; offset += 4) labelTakes.Take(queue, address + offset);
    };
    switch ((packet[0] >> 8u) & 0xffu) {
        case 0x37: case 0x49: {
            const auto label = Pm4::DecodeLabelWrite(packet);
            if (!label.has_value() || !KeepsLabelStore(label->address, label->Bytes().size()) || !mayTake(label->address, label->Bytes().size())) return;
            std::lock_guard lock(labelStoresMutex);
            take(label->address, label->Bytes().size());
            return;
        }
        case 0x40: case 0x50: case 0x83: break;
        default: return;
    }
    auto stores = Pm4::DecodeStores(packet);
    std::erase_if(stores, [&](const Pm4::PacketStore& store) { return store.conditional || !KeepsLabelStore(store.address, static_cast<std::size_t>(store.bytes)) || !mayTake(store.address, store.bytes); });
    if (stores.empty()) return;
    std::lock_guard lock(labelStoresMutex);
    for (const auto& store : stores) take(store.address, store.bytes);
}

bool Driver::findWaitProducer(std::uint64_t address, std::size_t bytes, std::uint64_t& token) {
    std::lock_guard lock(mutex);
    token = 0;
    std::vector<std::uint64_t> frontier{address};
    std::unordered_set<std::uint32_t> visited;
    bool found = false;
    for (std::size_t depth = 0; depth < 8 && !frontier.empty(); ++depth) {
        const std::size_t span = depth == 0 ? bytes : 8;
        std::vector<std::uint64_t> next;
        for (const auto current : frontier) {
            for (const auto& [queue, worker] : workers) {
                bool holds = false;
                for (std::size_t offset = 0; offset < span; offset += 4) {
                    if (worker.unfinishedWrites.contains(current + offset)) {
                        holds = true;
                        break;
                    }
                }
                if (!holds || !visited.insert(queue).second) continue;
                found = true;
                std::uint64_t motion = worker.executingPacket.load(std::memory_order_relaxed) & 0xffffffffull;
                motion |= static_cast<std::uint64_t>(worker.pending.size() & 0xffu) << 32;
                motion |= static_cast<std::uint64_t>(queue & 0xffu) << 40;
                motion *= 0x9e3779b97f4a7c15ull + 2ull * queue;
                const auto shift = depth * 8;
                token ^= shift == 0 ? motion : ((motion << shift) | (motion >> (64 - shift)));
                if (queue != 0 && (queue < 0x20 || queue > SubmissionQueueEnd)) continue;
                const auto slot = queue == 0 ? 0 : queue - 0x20 + 1;
                if (const auto awaited = awaitedSlots[slot].address.load(std::memory_order_acquire); awaited != 0) next.push_back(awaited);
            }
        }
        std::sort(next.begin(), next.end());
        next.erase(std::unique(next.begin(), next.end()), next.end());
        frontier = std::move(next);
    }
    return found;
}

std::uint64_t Driver::storeOrderingSince(std::span<const std::uint32_t> packet, std::uint64_t address, std::size_t bytes, std::uint64_t received, std::uint32_t queue) {
    if (!GuestMemory::CollectWalksShared()) return 0;
    std::uint32_t writer = queue;
    std::uint64_t generation = 0;
    {
        std::lock_guard lock(labelStoresMutex);
        const auto low = labelStores.find(address);
        if (low == labelStores.end()) return 0;
        const auto high = bytes == 8 ? labelStores.find(address + 4) : labelStores.end();
        if (bytes == 8 && high == labelStores.end()) return 0;
        const LabelStore* matched = nullptr;
        for (std::size_t index = 0; index < low->second.size(); ++index) {
            const auto& store = low->second[index];
            if (store.stamp <= received || !store.ordered || store.generation == 0) return 0;
            if (bytes == 8 && high->second[index].stamp != store.stamp) return 0;
            const std::uint64_t value = store.value | (bytes == 8 ? static_cast<std::uint64_t>(high->second[index].value) << 32u : 0u);
            if (Pm4::WaitComparesValue(packet, value)) {
                matched = &store;
                break;
            }
        }
        if (matched == nullptr) return 0;
        writer = matched->queue;
        generation = matched->generation;
    }
    if (!GuestMemory::UnchangedSinceCollected(address, bytes, generation)) return 0;
    return writer == queue ? GuestMemory::CollectSince() : queueEpochSince(writer);
}

bool Driver::storedSince(std::span<const std::uint32_t> packet, std::uint64_t address, std::size_t bytes, std::uint64_t received, std::uint32_t queue, std::uint32_t* writer) {
    std::lock_guard lock(labelStoresMutex);
    const auto low = labelStores.find(address);
    if (low == labelStores.end()) return false;
    const auto high = bytes == 8 ? labelStores.find(address + 4) : labelStores.end();
    if (bytes == 8 && high == labelStores.end()) return false;
    std::uint64_t taken = 0;
    for (std::size_t offset = 0; offset < bytes; offset += 4) taken = std::max(taken, labelTakes.Taken(queue, address + offset));
    for (const auto& store : low->second) {
        if (store.stamp <= received || (store.queue != queue && store.stamp <= taken)) continue;
        std::uint64_t value = store.value;
        if (bytes == 8) {
            const auto upper = std::find_if(high->second.begin(), high->second.end(), [&](const LabelStore& other) { return other.stamp == store.stamp; });
            if (upper == high->second.end()) continue;
            value |= static_cast<std::uint64_t>(upper->value) << 32u;
        }
        if (Pm4::WaitComparesValue(packet, value)) {
            if (writer != nullptr) *writer = store.queue;
            return true;
        }
    }
    return false;
}

void Driver::passSatisfiedWait(std::span<const std::uint32_t> packet, std::uint64_t address, std::size_t bytes, std::uint64_t received, std::uint32_t queue) {
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    const bool recordPass = (opcode == 0x3c || opcode == 0x93) && packet.size() >= 7 && ((packet[1] >> 4u) & 3u) == 1u;
    const auto passed = recordPass ? eventSerial.load(std::memory_order_acquire) : 0ull;
    bool sameQueueStored = false;
    bool hasOrdered = false;
    std::uint32_t orderedWriter = queue;
    std::uint64_t orderedGeneration = 0;
    const bool walksShared = GuestMemory::CollectWalksShared();
    {
        std::lock_guard lock(labelStoresMutex);
        const auto low = labelStores.find(address);
        const auto high = bytes == 8 && low != labelStores.end() ? labelStores.find(address + 4) : labelStores.end();
        if (low != labelStores.end() && (bytes != 8 || high != labelStores.end())) {
            std::uint64_t taken = 0;
            for (std::size_t offset = 0; offset < bytes; offset += 4) taken = std::max(taken, labelTakes.Taken(queue, address + offset));
            for (const auto& store : low->second) {
                if (store.stamp <= received || (store.queue != queue && store.stamp <= taken)) continue;
                std::uint64_t value = store.value;
                if (bytes == 8) {
                    const auto upper = std::find_if(high->second.begin(), high->second.end(), [&](const LabelStore& other) { return other.stamp == store.stamp; });
                    if (upper == high->second.end()) continue;
                    value |= static_cast<std::uint64_t>(upper->value) << 32u;
                }
                if (Pm4::WaitComparesValue(packet, value)) {
                    sameQueueStored = store.queue == queue;
                    break;
                }
            }
            if (!sameQueueStored && walksShared) {
                for (std::size_t index = 0; index < low->second.size(); ++index) {
                    const auto& store = low->second[index];
                    if (store.stamp <= received || !store.ordered || store.generation == 0) break;
                    if (bytes == 8 && high->second[index].stamp != store.stamp) break;
                    const std::uint64_t value = store.value | (bytes == 8 ? static_cast<std::uint64_t>(high->second[index].value) << 32u : 0u);
                    if (Pm4::WaitComparesValue(packet, value)) {
                        hasOrdered = true;
                        orderedWriter = store.queue;
                        orderedGeneration = store.generation;
                        break;
                    }
                }
            }
        }
        if (recordPass) {
            for (std::size_t offset = 0; offset < bytes; offset += 4) labelTakes.Pass(queue, address + offset, passed);
        }
    }
    if (!sameQueueStored) {
        std::uint64_t since = 0;
        if (hasOrdered && GuestMemory::UnchangedSinceCollected(address, bytes, orderedGeneration)) {
            since = orderedWriter == queue ? GuestMemory::CollectSince() : queueEpochSince(orderedWriter);
        }
        bumpWaitEpoch(address, bytes, since);
    }
}

void Driver::traceLabel(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    static const std::uint64_t watched = [] {
        const char* value = std::getenv("APS5_TRACE_LABEL");
        return value ? std::strtoull(value, nullptr, 16) : 0ull;
    }();
    const auto opcode = (packet[0] >> 8u) & 0xffu;
    std::uint64_t target = 0;
    const char* kind = nullptr;
    if (opcode == 0x49 && packet.size() >= 7) { target = packet[3] | (static_cast<std::uint64_t>(packet[4]) << 32u); kind = "RELEASE_MEM"; }
    else if (opcode == 0x37 && packet.size() >= 5) { target = packet[2] | (static_cast<std::uint64_t>(packet[3]) << 32u); kind = "WRITE_DATA"; }
    else if ((opcode == 0x3c || opcode == 0x93) && packet.size() >= 7) { target = (packet[2] & (Pm4::WaitAwaitedBytes(packet) == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u); kind = "WAIT_REG_MEM"; }
    else if (opcode == 0x40 && packet.size() >= 6) { target = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u); kind = "COPY_DATA"; }
    std::uint64_t length = 4;
    std::uint64_t value = 0;
    bool valued = false;
    if (opcode == 0x49 || opcode == 0x37) {
        if (const auto label = Pm4::DecodeLabelWrite(packet)) {
            length = label->Bytes().size();
            const bool clocked = opcode == 0x49 && packet.size() >= 3 && ((packet[2] >> 29u) & 7u) >= 3u;
            if (length <= sizeof(value) && !clocked) {
                std::memcpy(&value, label->Bytes().data(), length);
                valued = true;
            }
        }
    }
    if (opcode == 0x50 && packet.size() >= 7) {
        target = packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u);
        length = packet[6] & 0x3ffffffu;
        kind = "DMA_DATA";
    }
    if (kind == nullptr) return;
    if (std::string_view(kind) != "WAIT_REG_MEM") {
        std::lock_guard lock(writeHistoryMutex());
        const auto order = writeCursor()++;
        auto& entry = writeHistory()[order % writeHistory().size()];
        entry = {target, length, queue, opcode, order, value, valued};
    }
    if (watched == 0 || target + length + 0x100 < watched || target > watched + 0x100) return;
    std::fprintf(stderr, "[label] %lld ms queue 0x%x %s 0x%llx:", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()), queue, kind, static_cast<unsigned long long>(target));
    for (std::size_t i = 1; i < packet.size() && i < 9; ++i) std::fprintf(stderr, " %08x", packet[i]);
    std::fprintf(stderr, "\n");
}

std::array<WriteRecord, 16384>& Driver::writeHistory() {
    static std::array<WriteRecord, 16384> history{};
    return history;
}

AgcDriver::Mutex& Driver::writeHistoryMutex() {
    static AgcDriver::Mutex mutex;
    return mutex;
}

std::size_t& Driver::writeCursor() {
    static std::size_t cursor = 0;
    return cursor;
}

}
