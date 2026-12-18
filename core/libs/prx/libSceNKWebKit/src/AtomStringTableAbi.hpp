#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WtfAbi {

struct PackedStringImplPtr {
    std::array<std::uint8_t, 6> storage{};
};

struct AtomStringTable {
    PackedStringImplPtr* table{nullptr};
};

inline constexpr std::size_t AtomStringTableMetadataSize = 4 * sizeof(unsigned);
inline constexpr int AtomStringTableSizeOffset = -1;
inline constexpr int AtomStringTableSizeMaskOffset = -2;
inline constexpr int AtomStringTableKeyCountOffset = -3;
inline constexpr int AtomStringTableDeletedCountOffset = -4;

static_assert(sizeof(PackedStringImplPtr) == 6);
static_assert(alignof(PackedStringImplPtr) == 1);
static_assert(std::is_trivially_copyable_v<PackedStringImplPtr>);
static_assert(sizeof(AtomStringTable) == 8);
static_assert(alignof(AtomStringTable) == 8);
static_assert(offsetof(AtomStringTable, table) == 0);
static_assert(std::is_standard_layout_v<AtomStringTable>);
static_assert(AtomStringTableMetadataSize == 16);
static_assert(AtomStringTableMetadataSize % alignof(PackedStringImplPtr) == 0);

}  // namespace NKWebKit::WtfAbi
