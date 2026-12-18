/*
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2013 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/AtomStringTable.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/AtomStringTableAbi.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WtfAbi::AtomStringTable;
using NKWebKit::WtfAbi::AtomStringTableKeyCountOffset;
using NKWebKit::WtfAbi::AtomStringTableMetadataSize;
using NKWebKit::WtfAbi::AtomStringTableSizeOffset;
using NKWebKit::WtfAbi::PackedStringImplPtr;
using NKWebKit::WtfAbi::StringImpl;

constexpr unsigned EffectiveAddressWidth = 48;
constexpr unsigned StaticStringRefCountFlag = 1u;
constexpr unsigned StringKindIsAtomFlag = 1u << 4;
constexpr unsigned StringKindIsSymbolFlag = 1u << 5;
constexpr std::uintptr_t DeletedBucketMarker = 1;

StringImpl* DecodePackedPtr(const PackedStringImplPtr& entry) {
    std::uintptr_t value = 0;
    std::memcpy(&value, entry.storage.data(), sizeof(entry.storage));
    constexpr unsigned shiftBits = 64u - EffectiveAddressWidth;
    value = static_cast<std::uintptr_t>((static_cast<std::intptr_t>(value) << shiftBits) >> shiftBits);
    return reinterpret_cast<StringImpl*>(value);
}

void DestroyAtomStringTable(AtomStringTable* self) {
    if (!self) throw std::invalid_argument("WTF::AtomStringTable: null self");

    AtomStringTable localTable{};
    if (!GuestCopyIn_nid_no_patch(&localTable, self, sizeof(localTable)))
        throw std::invalid_argument("WTF::AtomStringTable: unreadable AtomStringTable");

    if (!localTable.table) return;

    const auto tableAddress = reinterpret_cast<std::uintptr_t>(localTable.table);
    if (tableAddress < AtomStringTableMetadataSize)
        throw std::invalid_argument("WTF::AtomStringTable: invalid table address");

    auto* const allocationBase = reinterpret_cast<unsigned char*>(tableAddress - AtomStringTableMetadataSize);
    std::array<unsigned, 4> metadata{};
    if (!GuestCopyIn_nid_no_patch(metadata.data(), allocationBase, AtomStringTableMetadataSize))
        throw std::invalid_argument("WTF::AtomStringTable: unreadable table metadata");

    const unsigned tableSize = metadata[static_cast<std::size_t>(4 + AtomStringTableSizeOffset)];
    const unsigned keyCount = metadata[static_cast<std::size_t>(4 + AtomStringTableKeyCountOffset)];
    if (tableSize > (std::numeric_limits<std::size_t>::max() - AtomStringTableMetadataSize) / sizeof(PackedStringImplPtr))
        throw std::length_error("WTF::AtomStringTable: table size overflow");

    if (keyCount != 0) {
        if (tableSize == 0)
            throw std::invalid_argument("WTF::AtomStringTable: nonempty table has zero size");

        std::vector<PackedStringImplPtr> entries(tableSize);
        if (!GuestCopyIn_nid_no_patch(entries.data(), localTable.table, std::size_t{tableSize} * sizeof(PackedStringImplPtr)))
            throw std::invalid_argument("WTF::AtomStringTable: unreadable table entries");

        std::vector<std::pair<StringImpl*, unsigned>> updates;
        updates.reserve(keyCount);

        for (const auto& entry : entries) {
            StringImpl* const impl = DecodePackedPtr(entry);
            const auto implAddress = reinterpret_cast<std::uintptr_t>(impl);
            if (!impl || implAddress == DeletedBucketMarker) continue;

            StringImpl header{};
            if (!GuestCopyIn_nid_no_patch(&header, impl, sizeof(header)))
                throw std::invalid_argument("WTF::AtomStringTable: unreadable StringImpl entry");
            if (header.refCount & StaticStringRefCountFlag)
                throw std::invalid_argument("WTF::AtomStringTable: static StringImpl in table");
            if (header.hashAndFlags & StringKindIsSymbolFlag)
                throw std::invalid_argument("WTF::AtomStringTable: symbol StringImpl in table");
            if (!GuestWritable_nid_no_patch(&impl->hashAndFlags, sizeof(impl->hashAndFlags)))
                throw std::invalid_argument("WTF::AtomStringTable: unwritable StringImpl entry");

            updates.emplace_back(impl, header.hashAndFlags & ~StringKindIsAtomFlag);
        }

        for (const auto& [impl, updatedFlags] : updates) {
            if (!GuestCopyOut_nid_no_patch(&impl->hashAndFlags, &updatedFlags, sizeof(updatedFlags)))
                throw std::invalid_argument("WTF::AtomStringTable: failed to update StringImpl flags");
        }
    }

    _ZN3WTF8fastFreeEPv(allocationBase);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF15AtomStringTableD2Ev(AtomStringTable* self) {
    DestroyAtomStringTable(self);
}

void APS5_VABI _ZN3WTF15AtomStringTableD1Ev(AtomStringTable* self) {
    _ZN3WTF15AtomStringTableD2Ev(self);
}

}
