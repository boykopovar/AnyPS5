#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "BindlessImageAbi.hpp"
#include "DeviceImageTableAbi.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

namespace Abi = ShaderRecompiler::DeviceImageTableAbi;

constexpr VkBufferUsageFlags DeviceUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
constexpr std::size_t UpdateBufferBytes = 65536u;

std::size_t RingWords(std::uint32_t capacity) {
    return Abi::RingRecordsWord + static_cast<std::size_t>(capacity) * Abi::RecordWords;
}

}

bool BindlessImagesRequested() {
    const char* value = std::getenv("APS5_BINDLESS_IMAGES");
    return value != nullptr && std::string_view(value) == "1";
}

std::uint32_t BindlessRingRecords() {
    const char* value = std::getenv("APS5_BINDLESS_RING_RECORDS");
    if (value == nullptr || *value == '\0') return BindlessTable::DefaultRingCapacity;
    Require(std::isdigit(static_cast<unsigned char>(*value)) != 0 || (*value == '+' && std::isdigit(static_cast<unsigned char>(value[1])) != 0), "APS5_BINDLESS_RING_RECORDS must be a power of two from 64 to 1048576");
    errno = 0;
    char* end = nullptr;
    const auto records = std::strtoull(value, &end, 0);
    Require(errno == 0 && end != value && end != nullptr && *end == '\0' && records >= 64u && records <= (1u << 20u) && std::has_single_bit(records), "APS5_BINDLESS_RING_RECORDS must be a power of two from 64 to 1048576");
    return static_cast<std::uint32_t>(records);
}

std::optional<std::string> BindlessUnsupported(const BindlessFeatureSupport& support) {
    const std::array<std::pair<bool, const char*>, 10> required{{
        {support.bufferDeviceAddress, "bufferDeviceAddress"},
        {support.nullDescriptor, "robustness2 nullDescriptor"},
        {support.runtimeDescriptorArray, "runtimeDescriptorArray"},
        {support.partiallyBound, "descriptorBindingPartiallyBound"},
        {support.sampledDynamicIndexing, "shaderSampledImageArrayDynamicIndexing"},
        {support.sampledNonUniform, "shaderSampledImageArrayNonUniformIndexing"},
        {support.storageNonUniform, "shaderStorageImageArrayNonUniformIndexing"},
        {support.sampledUpdateAfterBind, "descriptorBindingSampledImageUpdateAfterBind"},
        {support.storageUpdateAfterBind, "descriptorBindingStorageImageUpdateAfterBind"},
        {support.updateUnusedWhilePending, "descriptorBindingUpdateUnusedWhilePending"},
    }};
    std::string missing;
    const auto add = [&](const std::string& name) {
        if (!missing.empty()) missing += ", ";
        missing += name;
    };
    for (const auto& [present, name] : required) {
        if (!present) add(name);
    }
    constexpr auto sets = ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u;
    if (support.boundDescriptorSets < sets) add("maxBoundDescriptorSets " + std::to_string(support.boundDescriptorSets) + " of " + std::to_string(sets));
    if (missing.empty()) return std::nullopt;
    return missing;
}

BindlessTable::BindlessTable(const Context& context, DescriptorHeap::Capacities capacities, std::uint32_t buckets, std::uint32_t maxBuckets, std::uint32_t ringCapacity) : context(context), heap(context, capacities), keys(buckets, maxBuckets), ringCapacity(ringCapacity), rings(std::make_shared<Rings>()) {
    Require(context.bufferDeviceAddress, "the bindless image table needs buffer device addresses");
    Require(ringCapacity != 0u && ringCapacity <= (1u << 20u), "the bindless miss ring capacity must be 1 to 1048576 records");
    seenSlots = std::max<std::uint32_t>(MinSeenSlots, std::bit_ceil(ringCapacity * 4u));
    rings->capacity = ringCapacity;
    seen = std::make_shared<Buffer>(context, static_cast<std::size_t>(seenSlots) * sizeof(std::uint32_t), DeviceUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    header = std::make_shared<Buffer>(context, Abi::HeaderWords * sizeof(std::uint32_t), DeviceUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    heap.SetHeader(header->Handle(), Abi::HeaderWords * sizeof(std::uint32_t));
}

BindlessTable::~BindlessTable() = default;

std::uint64_t BindlessTable::HeaderAddress() const {
    return header->DeviceAddress();
}

BindlessTable::FastState BindlessTable::FastStatus() const {
    return {rings->mutation.load(std::memory_order_acquire), publishedEpoch.load(std::memory_order_acquire), publishedBatch.load(std::memory_order_acquire), rings->missSerial.load(std::memory_order_acquire)};
}

DeviceImageKeys::Insertion BindlessTable::Insert(const Key& key, const DeviceImageValue& value) {
    std::lock_guard lock(mutex);
    rings->mutation.fetch_add(1, std::memory_order_release);
    return keys.Insert(key, value);
}

std::optional<DeviceImageValue> BindlessTable::Find(const Key& key) const {
    std::lock_guard lock(mutex);
    return keys.Find(key);
}

std::uint32_t BindlessTable::Retire(const std::function<bool(const Key&, const DeviceImageValue&)>& drop) {
    std::lock_guard lock(mutex);
    const auto dropped = keys.Retain([&](const Key& key) {
        const auto value = keys.Find(key);
        Require(value.has_value(), "a live bindless key was not found in its own table");
        return !drop(key, *value);
    });
    totals.retired += dropped;
    if (dropped != 0u) {
        rings->mutation.fetch_add(1, std::memory_order_release);
        std::lock_guard ringLock(rings->mutex);
        rings->clearSeen = true;
    }
    return dropped;
}

void BindlessTable::Publish(Recorder& recorder) {
    std::lock_guard lock(mutex);
    const auto epoch = rings->mutation.load(std::memory_order_acquire);
    heap.Collect(recorder.CompletedThrough());
    if (recorder.HasQueuedKeyStores()) recorder.FlushKeyStores();
    const auto batch = recorder.OpenSerial();
    const bool discarded = std::exchange(republish, false);
    const bool assign = discarded || ring == nullptr || ringBatch != batch;
    const bool grown = table == nullptr || keys.Buckets() != tableBuckets;
    const bool rebuilt = grown || discarded || keys.Rebuilt();
    const auto changed = keys.TakeChanged();
    bool clear = false;
    {
        std::lock_guard ringLock(rings->mutex);
        clear = std::exchange(rings->clearSeen, false);
    }
    ++totals.publications;
    if (!assign && !rebuilt && changed.empty() && !clear) {
        publishedBatch.store(batch, std::memory_order_release);
        publishedEpoch.store(epoch, std::memory_order_release);
        return;
    }
    republish = true;
    try {
        const auto commands = recorder.Commands(PassBreak::Upload);
        if (discardBatch != batch) {
            batchClearedSeen = false;
            recorder.OnDiscard([this] {
                std::lock_guard discardLock(mutex);
                republish = true;
                rings->mutation.fetch_add(1, std::memory_order_release);
                discardBatch = 0u;
                if (std::exchange(batchClearedSeen, false)) {
                    std::lock_guard ringLock(rings->mutex);
                    rings->clearSeen = true;
                }
            });
            discardBatch = batch;
        }
        if (clear) batchClearedSeen = true;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        if (clear) {
            context.Resolved(&DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, seen->Handle(), 0, VK_WHOLE_SIZE, 0u);
            ++totals.seenClears;
        }
        const auto words = keys.Words();
        const auto bytes = words.size() * sizeof(std::uint32_t);
        if (grown) {
            Require(table == nullptr || recorder.KeepWithOutstanding(table), "could not keep the previous bindless key table alive");
            if (table != nullptr) recorder.KeepBytes(table.get(), static_cast<std::size_t>(tableBuckets) * Abi::BucketBytes);
            table = std::make_shared<Buffer>(context, bytes, DeviceUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            tableBuckets = keys.Buckets();
        }
        if (rebuilt) {
            auto staging = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(staging->Bytes().data(), words.data(), bytes);
            const VkBufferCopy region{0, 0, bytes};
            recorder.Keep(staging, bytes);
            context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, staging->Handle(), table->Handle(), 1, &region);
            ++totals.uploads;
        } else {
            for (std::size_t first = 0; first < changed.size();) {
                auto last = first;
                while (last + 1u < changed.size() && changed[last + 1u] == changed[last] + 1u && (last + 2u - first) * Abi::BucketBytes <= UpdateBufferBytes) ++last;
                const auto offset = static_cast<VkDeviceSize>(changed[first]) * Abi::BucketBytes;
                context.Resolved(&DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, table->Handle(), offset, static_cast<VkDeviceSize>(last + 1u - first) * Abi::BucketBytes, words.data() + static_cast<std::size_t>(changed[first]) * Abi::BucketWords);
                totals.bucketUpdates += last + 1u - first;
                first = last + 1u;
            }
        }
        if (assign || grown) {
            if (assign) {
                {
                    std::lock_guard ringLock(rings->mutex);
                    if (!rings->free.empty()) {
                        ring = std::move(rings->free.back());
                        rings->free.pop_back();
                    } else {
                        ring = std::make_shared<Buffer>(context, RingWords(ringCapacity) * sizeof(std::uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
                    }
                }
                std::memset(ring->Bytes().data(), 0, Abi::RingRecordsWord * sizeof(std::uint32_t));
                ringBatch = batch;
                ++totals.rings;
                recorder.OnComplete([shared = rings, held = ring] { drain(shared, held); });
                recorder.OweHostRead();
            }
            std::array<std::uint32_t, Abi::HeaderWords> fields{};
            const auto tableAddress = table->DeviceAddress();
            const auto ringAddress = ring->DeviceAddress();
            fields[Abi::HeaderVersion] = Abi::Version;
            fields[Abi::HeaderTableLow] = static_cast<std::uint32_t>(tableAddress);
            fields[Abi::HeaderTableHigh] = static_cast<std::uint32_t>(tableAddress >> 32u);
            fields[Abi::HeaderMask] = keys.Buckets() - 1u;
            fields[Abi::HeaderRingLow] = static_cast<std::uint32_t>(ringAddress);
            fields[Abi::HeaderRingHigh] = static_cast<std::uint32_t>(ringAddress >> 32u);
            fields[Abi::HeaderRingCapacity] = ringCapacity;
            const auto seenAddress = seen->DeviceAddress();
            fields[Abi::HeaderSeenLow] = static_cast<std::uint32_t>(seenAddress);
            fields[Abi::HeaderSeenHigh] = static_cast<std::uint32_t>(seenAddress >> 32u);
            fields[Abi::HeaderSeenSlots] = seenSlots;
            context.Resolved(&DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, header->Handle(), 0, sizeof(fields), fields.data());
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        republish = false;
        publishedBatch.store(batch, std::memory_order_release);
        publishedEpoch.store(epoch, std::memory_order_release);
    } catch (...) {
        rings->mutation.fetch_add(1, std::memory_order_release);
        if (clear) {
            std::lock_guard ringLock(rings->mutex);
            rings->clearSeen = true;
        }
        throw;
    }
}

void BindlessTable::drain(const std::shared_ptr<Rings>& rings, const std::shared_ptr<Buffer>& drained) {
    std::lock_guard lock(rings->mutex);
    if (rings->holds.contains(drained.get())) {
        try {
            rings->deferred.push_back(drained);
        } catch (...) {
            rings->clearSeen = true;
            throw;
        }
        return;
    }
    appendMisses(*rings, drained);
}

void BindlessTable::appendMisses(Rings& rings, const std::shared_ptr<Buffer>& drained) {
    DeviceImageRing decoded;
    try {
        drained->Invalidate();
        const auto bytes = drained->Bytes();
        decoded = DecodeDeviceImageRing(std::span<const std::uint32_t>(reinterpret_cast<const std::uint32_t*>(bytes.data()), RingWords(rings.capacity)), rings.capacity);
        if (rings.free.size() == rings.free.capacity()) rings.free.reserve(std::max<std::size_t>(1u, rings.free.capacity() * 2u));
        rings.misses.insert(rings.misses.end(), decoded.misses.begin(), decoded.misses.end());
    } catch (...) {
        rings.clearSeen = true;
        rings.mutation.fetch_add(1, std::memory_order_release);
        throw;
    }
    rings.free.push_back(drained);
    ++rings.drained;
    if (!decoded.misses.empty()) rings.missSerial.fetch_add(1, std::memory_order_release);
    if (decoded.dropped != 0u) {
        rings.clearSeen = true;
        rings.mutation.fetch_add(1, std::memory_order_release);
    }
    rings.written += decoded.written;
    rings.dropped += decoded.dropped;
}

void BindlessTable::release(const std::shared_ptr<Rings>& rings, const std::shared_ptr<Buffer>& held) {
    std::lock_guard lock(rings->mutex);
    const auto found = rings->holds.find(held.get());
    if (found != rings->holds.end() && --found->second == 0u) rings->holds.erase(found);
}

std::shared_ptr<void> BindlessTable::HoldRing() {
    std::lock_guard lock(mutex);
    Require(ring != nullptr, "no miss ring is published to hold");
    auto held = ring;
    {
        std::lock_guard ringLock(rings->mutex);
        ++rings->holds[held.get()];
    }
    return std::shared_ptr<void>(held.get(), [shared = rings, held](void*) { release(shared, held); });
}

void BindlessTable::ForgetReportedMisses() {
    std::lock_guard lock(rings->mutex);
    rings->clearSeen = true;
    rings->mutation.fetch_add(1, std::memory_order_release);
}

std::vector<DeviceImageMiss> BindlessTable::TakeMisses() {
    std::vector<DeviceImageMiss> taken;
    {
        std::lock_guard lock(rings->mutex);
        for (auto item = rings->deferred.begin(); item != rings->deferred.end();) {
            if (rings->holds.contains(item->get())) {
                ++item;
                continue;
            }
            const auto held = std::move(*item);
            item = rings->deferred.erase(item);
            appendMisses(*rings, held);
        }
        taken.swap(rings->misses);
    }
    return DistinctDeviceImageMisses(taken);
}

BindlessTable::Counts BindlessTable::Totals() const {
    std::lock_guard lock(mutex);
    auto counts = totals;
    {
        std::lock_guard ringLock(rings->mutex);
        counts.drained = rings->drained;
        counts.misses = rings->written;
        counts.dropped = rings->dropped;
    }
    counts.entries = keys.Entries();
    counts.buckets = keys.Buckets();
    return counts;
}

}
