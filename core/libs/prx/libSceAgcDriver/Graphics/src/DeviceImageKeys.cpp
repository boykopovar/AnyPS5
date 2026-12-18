#include "prx/libSceAgcDriver/Graphics/include/DeviceImageKeys.hpp"
#include <algorithm>
#include <bit>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace AgcDriver::Graphics {

namespace Abi = ShaderRecompiler::DeviceImageTableAbi;

DeviceImageKeys::DeviceImageKeys(std::uint32_t buckets, std::uint32_t maxBuckets) : maxBuckets(maxBuckets) {
    if (!std::has_single_bit(buckets) || buckets < Abi::ProbeSteps || maxBuckets < buckets || !std::has_single_bit(maxBuckets)) throw std::invalid_argument("device image keys: the bucket counts must be powers of two of at least " + std::to_string(Abi::ProbeSteps) + " buckets, the maximum not below the start");
    words.assign(static_cast<std::size_t>(buckets) * Abi::BucketWords, 0u);
}

std::optional<std::uint32_t> DeviceImageKeys::place(std::vector<std::uint32_t>& target, const Key& key, std::vector<std::uint32_t>* moved, const std::function<void()>& beforeWrite) const {
    const auto buckets = static_cast<std::uint32_t>(target.size() / Abi::BucketWords);
    const auto mask = buckets - 1u;
    const auto home = Abi::Hash(key) & mask;
    const auto at = [&](std::uint32_t bucket) { return target.data() + static_cast<std::size_t>(bucket & mask) * Abi::BucketWords; };
    const auto live = [&](std::uint32_t bucket) { return at(bucket)[Abi::StateWord] == Abi::LiveState; };
    const auto reserveChanges = [&](std::size_t extra) {
        if (moved == nullptr || moved->size() + extra <= moved->capacity()) return;
        moved->reserve(std::max(moved->size() + extra, 2u * moved->capacity()));
    };
    for (std::uint32_t step = 0; step < Abi::ProbeSteps; ++step) {
        const auto bucket = (home + step) & mask;
        if (!live(bucket)) {
            reserveChanges(1u);
            if (beforeWrite) beforeWrite();
            return bucket;
        }
    }
    auto distance = Abi::ProbeSteps;
    while (distance < buckets && live(home + distance)) ++distance;
    if (distance == buckets) return std::nullopt;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> moves;
    while (distance >= Abi::ProbeSteps) {
        const auto hole = (home + distance) & mask;
        auto back = Abi::ProbeSteps - 1u;
        for (; back != 0u; --back) {
            Key resident{};
            std::copy_n(at(hole - back), Abi::KeyWords, resident.begin());
            if (((hole - Abi::Hash(resident)) & mask) < Abi::ProbeSteps) break;
        }
        if (back == 0u) return std::nullopt;
        moves.emplace_back((hole - back) & mask, hole);
        distance -= back;
    }
    reserveChanges(2u * moves.size() + 1u);
    if (beforeWrite) beforeWrite();
    for (const auto& [from, to] : moves) {
        std::copy_n(at(from), Abi::BucketWords, at(to));
        at(from)[Abi::StateWord] = Abi::EmptyState;
        if (moved != nullptr) {
            moved->push_back(from);
            moved->push_back(to);
        }
    }
    return (home + distance) & mask;
}

std::optional<std::uint32_t> DeviceImageKeys::locate(const Key& key) const {
    const auto mask = Buckets() - 1u;
    const auto home = Abi::Hash(key) & mask;
    for (std::uint32_t step = 0; step < Abi::ProbeSteps; ++step) {
        const auto bucket = (home + step) & mask;
        const auto* at = words.data() + static_cast<std::size_t>(bucket) * Abi::BucketWords;
        if (at[Abi::StateWord] != Abi::LiveState) return std::nullopt;
        if (std::equal(key.begin(), key.end(), at)) return bucket;
    }
    return std::nullopt;
}

std::optional<DeviceImageValue> DeviceImageKeys::Find(const Key& key) const {
    const auto bucket = locate(key);
    if (!bucket.has_value()) return std::nullopt;
    const auto* at = words.data() + static_cast<std::size_t>(*bucket) * Abi::BucketWords;
    return DeviceImageValue{at[Abi::SlotWord], at[Abi::ModeWord], at[Abi::FaultWord], at[Abi::SamplerSlotWord]};
}

bool DeviceImageKeys::copyEntries(std::vector<std::uint32_t>& target, const std::function<bool(const Key&)>& keep, std::uint32_t& kept) const {
    const auto mask = Buckets() - 1u;
    std::uint32_t first = 0;
    while (words[static_cast<std::size_t>(first) * Abi::BucketWords + Abi::StateWord] == Abi::LiveState) ++first;
    for (std::uint32_t step = 1; step < Buckets(); ++step) {
        const auto bucket = (first + step) & mask;
        const auto* at = words.data() + static_cast<std::size_t>(bucket) * Abi::BucketWords;
        if (at[Abi::StateWord] != Abi::LiveState) continue;
        Key key{};
        std::copy_n(at, Abi::KeyWords, key.begin());
        if (keep && !keep(key)) continue;
        const auto destination = place(target, key);
        if (!destination.has_value()) return false;
        std::copy_n(at, Abi::BucketWords, target.data() + static_cast<std::size_t>(*destination) * Abi::BucketWords);
        ++kept;
    }
    return true;
}

std::uint32_t DeviceImageKeys::Retain(const std::function<bool(const Key&)>& keep) {
    std::vector<std::uint32_t> target(words.size(), 0u);
    std::uint32_t kept = 0;
    if (!copyEntries(target, keep, kept)) throw std::runtime_error("device image keys: a retained key found no bucket in a table of the same size");
    const auto dropped = entries - kept;
    if (dropped == 0u) return 0u;
    words = std::move(target);
    entries = kept;
    rebuilt = true;
    changed.clear();
    return dropped;
}

void DeviceImageKeys::store(std::vector<std::uint32_t>& target, std::uint32_t bucket, const Key& key, const DeviceImageValue& value) {
    auto* at = target.data() + static_cast<std::size_t>(bucket) * Abi::BucketWords;
    std::copy(key.begin(), key.end(), at);
    at[Abi::StateWord] = Abi::LiveState;
    at[Abi::SlotWord] = value.slot;
    at[Abi::ModeWord] = value.mode;
    at[Abi::FaultWord] = value.fault;
    at[Abi::SamplerSlotWord] = value.samplerSlot;
}

bool DeviceImageKeys::grow(const Key& key, const MakeValue& makeValue) {
    for (auto buckets = Buckets() * 2u; buckets != 0u && buckets <= maxBuckets; buckets *= 2u) {
        std::vector<std::uint32_t> target(static_cast<std::size_t>(buckets) * Abi::BucketWords, 0u);
        std::uint32_t kept = 0;
        if (!copyEntries(target, {}, kept)) continue;
        const auto bucket = place(target, key);
        if (!bucket.has_value()) continue;
        store(target, *bucket, key, makeValue());
        words = std::move(target);
        ++entries;
        rebuilt = true;
        changed.clear();
        return true;
    }
    return false;
}

DeviceImageKeys::Insertion DeviceImageKeys::Insert(const Key& key, const DeviceImageValue& value) {
    return InsertWithValue(key, [&] { return value; });
}

DeviceImageKeys::Insertion DeviceImageKeys::InsertWithValue(const Key& key, const MakeValue& makeValue) {
    if (const auto bucket = locate(key); bucket.has_value()) {
        if (changed.size() == changed.capacity()) changed.reserve(std::max<std::size_t>(1u, 2u * changed.capacity()));
        const auto value = makeValue();
        changed.push_back(*bucket);
        store(words, *bucket, key, value);
        return Insertion::Updated;
    }
    if (entries < Buckets() / 2u) {
        DeviceImageValue value;
        const auto bucket = place(words, key, &changed, [&] { value = makeValue(); });
        if (bucket.has_value()) {
            store(words, *bucket, key, value);
            changed.push_back(*bucket);
            ++entries;
            return Insertion::Inserted;
        }
    }
    return grow(key, makeValue) ? Insertion::Inserted : Insertion::Full;
}

std::uint32_t DeviceImageKeys::InsertAfterRetiring(const Key& key, const MakeValue& makeValue, const std::function<bool(const Key&)>& drop) {
    if (locate(key).has_value()) throw std::invalid_argument("device image keys: staged retirement requires a missing key");
    for (auto buckets = Buckets(); buckets != 0u && buckets <= maxBuckets; buckets *= 2u) {
        std::vector<std::uint32_t> target(static_cast<std::size_t>(buckets) * Abi::BucketWords, 0u);
        std::uint32_t kept = 0;
        if (!copyEntries(target, [&](const Key& resident) { return !drop(resident); }, kept)) continue;
        if (kept == entries) return 0u;
        const auto bucket = place(target, key);
        if (!bucket.has_value()) continue;
        store(target, *bucket, key, makeValue());
        const auto dropped = entries - kept;
        words = std::move(target);
        entries = kept + 1u;
        rebuilt = true;
        changed.clear();
        return dropped;
    }
    return 0u;
}

void DeviceImageKeys::Clear() {
    std::fill(words.begin(), words.end(), 0u);
    entries = 0;
    rebuilt = true;
    changed.clear();
}

std::vector<std::uint32_t> DeviceImageKeys::TakeChanged() {
    std::ranges::sort(changed);
    changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
    rebuilt = false;
    return std::exchange(changed, {});
}

DeviceImageRing DecodeDeviceImageRing(std::span<const std::uint32_t> ring, std::uint32_t capacity) {
    if (ring.size() < Abi::RingRecordsWord + static_cast<std::size_t>(capacity) * Abi::RecordWords) throw std::invalid_argument("device image ring: the buffer is smaller than its capacity");
    DeviceImageRing result;
    result.written = ring[Abi::RingCountWord];
    const auto records = std::min<std::uint64_t>(result.written, capacity);
    result.dropped = result.written - records;
    result.misses.reserve(static_cast<std::size_t>(records));
    for (std::uint64_t record = 0; record < records; ++record) {
        const auto* at = ring.data() + Abi::RingRecordsWord + record * Abi::RecordWords;
        DeviceImageMiss miss;
        std::copy_n(at, Abi::KeyWords, miss.key.begin());
        miss.pc = at[Abi::RecordPcWord];
        result.misses.push_back(miss);
    }
    return result;
}

std::vector<DeviceImageMiss> DistinctDeviceImageMisses(std::span<const DeviceImageMiss> misses) {
    std::vector<DeviceImageMiss> distinct;
    std::set<DeviceImageKeys::Key> seen;
    for (const auto& miss : misses) {
        if (seen.insert(miss.key).second) distinct.push_back(miss);
    }
    return distinct;
}

}
