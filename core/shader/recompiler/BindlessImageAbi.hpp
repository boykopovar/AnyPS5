#ifndef CORE_SHADER_RECOMPILER_BINDLESSIMAGEABI_HPP
#define CORE_SHADER_RECOMPILER_BINDLESSIMAGEABI_HPP

#include "DeviceImageTableAbi.hpp"
#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ShaderRecompiler::BindlessImageAbi {

namespace Table = DeviceImageTableAbi;

inline constexpr std::uint32_t HeapDescriptorSet = 4u;
inline constexpr std::uint32_t SamplerBinding = 0u;
inline constexpr std::uint32_t SampledImageBinding = 1u;
inline constexpr std::uint32_t StorageImageBinding = 2u;
inline constexpr std::uint32_t SampledImageSlots = 1u << 18u;
inline constexpr std::uint32_t StorageImageSlots = 1u << 16u;
inline constexpr std::uint32_t NullSlot = 0u;

inline constexpr std::uint32_t SlotBits = 20u;
inline constexpr std::uint32_t SlotMask = (1u << SlotBits) - 1u;
inline constexpr std::uint32_t GenerationBits = 32u - SlotBits;
inline constexpr std::uint32_t GenerationMask = (1u << GenerationBits) - 1u;
static_assert(SampledImageSlots <= SlotMask + 1u && StorageImageSlots <= SlotMask + 1u);

constexpr std::uint32_t PackSlot(std::uint32_t slot, std::uint32_t generation) {
    return (slot & SlotMask) | ((generation & GenerationMask) << SlotBits);
}

constexpr std::uint32_t SlotIndex(std::uint32_t packed) {
    return packed & SlotMask;
}

constexpr std::uint32_t SlotGeneration(std::uint32_t packed) {
    return packed >> SlotBits;
}

inline constexpr std::uint32_t FeedbackWord5 = 5u;
inline constexpr std::uint32_t FeedbackMask5 = (0xfffu << 8u) | (1u << 25u);
inline constexpr std::uint32_t FeedbackWord6 = 6u;
inline constexpr std::uint32_t FeedbackMask6 = 0xffu;

constexpr std::uint32_t MaskedDescriptorWord(std::uint32_t index, std::uint32_t word, bool gcn = false) {
    if (gcn) return index < FeedbackWord6 ? word : 0u;
    if (index == FeedbackWord5) return word & ~FeedbackMask5;
    if (index == FeedbackWord6) return word & ~FeedbackMask6;
    return word;
}

constexpr Table::Key MakeKey(std::span<const std::uint32_t, Table::DescriptorWords> descriptor, std::uint64_t interfaceId, std::uint32_t samplerClass, std::span<const std::uint32_t, Table::SamplerWords> sampler, bool gcn = false) {
    Table::Key key{};
    for (std::uint32_t word = 0; word < Table::DescriptorWords; ++word) key[word] = MaskedDescriptorWord(word, descriptor[word], gcn);
    key[Table::InterfaceWord] = static_cast<std::uint32_t>(interfaceId);
    key[Table::InterfaceWord + 1u] = static_cast<std::uint32_t>(interfaceId >> 32u);
    key[Table::SamplerClassWord] = samplerClass;
    for (std::uint32_t word = 0; word < Table::SamplerWords; ++word) key[Table::SamplerWord + word] = sampler[word];
    return key;
}

constexpr Table::Key MakeKey(std::span<const std::uint32_t, Table::DescriptorWords> descriptor, std::uint64_t interfaceId, std::uint32_t samplerClass) {
    const std::array<std::uint32_t, Table::SamplerWords> none{};
    return MakeKey(descriptor, interfaceId, samplerClass, none);
}

inline constexpr std::uint32_t HeaderBinding = 3u;
inline constexpr std::uint32_t NoSamplerClass = 0u;
inline constexpr std::uint32_t DirectSamplerClass = 1u << 30u;
inline constexpr std::uint32_t TableSamplerClass = Table::RuntimeSampler;
inline constexpr std::uint32_t TableImageKeyClass = TableSamplerClass | (1u << 29u);
inline constexpr std::uint32_t TableSamplerKeyClass = TableSamplerClass | (1u << 28u);
inline constexpr std::uint32_t SamplerVariantWord = Table::InterfaceWord + 1u;

namespace SamplerVariant {

inline constexpr std::uint32_t Compare = 1u << 0u;
inline constexpr std::uint32_t IntegerView = 1u << 1u;
inline constexpr std::uint32_t PointFilter = 1u << 2u;
inline constexpr std::uint32_t OpaqueWhite = 1u << 3u;
inline constexpr std::uint32_t Srgb = 1u << 4u;
inline constexpr std::uint32_t NumericMismatch = 1u << 5u;
inline constexpr std::uint32_t NoSampler = 1u << 6u;

}

struct TableUse {
    std::uint64_t interfaceId = 0;
    std::uint32_t samplerClass = 0;
    std::array<std::uint32_t, Table::SamplerWords> sampler{};

    bool operator==(const TableUse& other) const = default;
    auto operator<=>(const TableUse& other) const = default;
};

constexpr Table::Key MakeImageKey(std::span<const std::uint32_t, Table::DescriptorWords> descriptor, const TableUse& use, bool gcn = false) {
    if (use.samplerClass == TableSamplerClass) return MakeKey(descriptor, use.interfaceId, TableImageKeyClass, std::array<std::uint32_t, Table::SamplerWords>{}, gcn);
    return MakeKey(descriptor, use.interfaceId, use.samplerClass, use.sampler, gcn);
}

constexpr Table::Key MakeSamplerKey(std::uint32_t variant, std::span<const std::uint32_t, Table::SamplerWords> sampler) {
    Table::Key key{};
    key[SamplerVariantWord] = variant;
    key[Table::SamplerClassWord] = TableSamplerKeyClass;
    for (std::uint32_t word = 0; word < Table::SamplerWords; ++word) key[Table::SamplerWord + word] = sampler[word];
    return key;
}

class TableUses {
public:
    TableUses() = default;
    TableUses(std::initializer_list<TableUse> uses) : TableUses(std::vector<TableUse>(uses)) {}
    explicit TableUses(std::vector<TableUse> uses) : values(std::make_shared<const std::vector<TableUse>>(std::move(uses))) {}

    const std::vector<TableUse>& Values() const {
        static const std::vector<TableUse> empty;
        return values ? *values : empty;
    }
    auto begin() const { return Values().begin(); }
    auto end() const { return Values().end(); }
    bool empty() const { return Values().empty(); }
    std::size_t size() const { return Values().size(); }
    const TableUse* data() const { return Values().data(); }
    bool operator==(const TableUses& other) const { return values == other.values || std::ranges::equal(Values(), other.Values()); }
    std::strong_ordering operator<=>(const TableUses& other) const {
        if (values == other.values) return std::strong_ordering::equal;
        return std::lexicographical_compare_three_way(begin(), end(), other.begin(), other.end());
    }

private:
    std::shared_ptr<const std::vector<TableUse>> values;
};

struct TableRegistration {
    std::uint64_t base = 0;
    std::uint32_t records = 0;
    std::uint32_t stride = Table::DescriptorWords * 4u;
    TableUses uses;
    std::uint32_t dwords = Table::DescriptorWords;

    bool operator==(const TableRegistration& other) const = default;
    auto operator<=>(const TableRegistration& other) const = default;
};

class TableRegistrations {
public:
    TableRegistrations() = default;
    explicit TableRegistrations(std::vector<TableRegistration> registrations) {
        if (registrations.empty()) return;
        bytes = registrations.capacity() * sizeof(TableRegistration);
        for (const auto& table : registrations) bytes += table.uses.Values().capacity() * sizeof(TableUse);
        tables = std::make_shared<const std::vector<TableRegistration>>(std::move(registrations));
    }

    const std::vector<TableRegistration>& Values() const {
        static const std::vector<TableRegistration> empty;
        return tables ? *tables : empty;
    }
    auto begin() const { return Values().begin(); }
    auto end() const { return Values().end(); }
    bool empty() const { return Values().empty(); }
    std::size_t size() const { return Values().size(); }
    std::size_t StorageBytes() const { return tables ? bytes : 0u; }
    const TableRegistration* data() const { return Values().data(); }
    const TableRegistration& operator[](std::size_t index) const { return Values()[index]; }
    const TableRegistration& at(std::size_t index) const { return Values().at(index); }

private:
    std::shared_ptr<const std::vector<TableRegistration>> tables;
    std::size_t bytes = 0;
};

}

#endif
