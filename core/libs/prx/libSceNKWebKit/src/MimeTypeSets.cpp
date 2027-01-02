// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/HashTable.h
/*
 * Copyright (C) 2005-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2008 David Levin <levin@chromium.org>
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

// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/MIMETypeRegistry.cpp
/*
 * Copyright (C) 2006-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/MimeTypeSets.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>

namespace NKWebKit::WebCoreAbi {

namespace {

using WtfAbi::CaseInsensitiveStringSet;
using WtfAbi::CaseInsensitiveStringSet608;
using WtfAbi::String;
using WtfAbi::StringImpl;

constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
constexpr unsigned MinimumTableSize = 8;
constexpr int TableSize = -1;
constexpr int TableSizeMask = -2;
constexpr int KeyCount = -3;

template<typename T>
T ReadMimeValue(const T* source) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) throw std::invalid_argument("unreadable MIME type");
    return value;
}

StringImpl** AllocateTable(unsigned size, bool legacy) {
    const auto prefix = legacy ? 0 : MetadataSize;
    auto* storage = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(prefix + std::size_t{size} * sizeof(StringImpl*)));
    return reinterpret_cast<StringImpl**>(storage + prefix);
}

void FreeTable(StringImpl** table, bool legacy) {
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(table) - (legacy ? 0 : MetadataSize));
}

void Insert(StringImpl** table, unsigned mask, StringImpl* lowercaseKey) {
    const unsigned hash = _ZNK3WTF10StringImpl12hashSlowCaseEv(lowercaseKey);
    WtfAbi::ProgramProbe probe(hash);
    unsigned slot = hash & mask;
    while (table[slot]) slot = (slot + probe.Next()) & mask;
    table[slot] = lowercaseKey;
}

CaseInsensitiveStringSet608 BuildSet(std::initializer_list<const char*> names, std::initializer_list<const char*> extraNames, bool legacy) {
    unsigned size = MinimumTableSize;
    unsigned count = 0;
    auto** table = AllocateTable(size, legacy);
    const auto add = [&](StringImpl* key) {
        Insert(table, size - 1, key);
        ++count;
        if (count < (legacy ? size / 2 : size * 3 / 4)) return;
        auto** grown = AllocateTable(size * 2, legacy);
        for (unsigned i = 0; i < size; ++i)
            if (table[i]) Insert(grown, size * 2 - 1, table[i]);
        FreeTable(table, legacy);
        table = grown;
        size *= 2;
    };
    const auto addNames = [&](std::initializer_list<const char*> group) {
        for (const char* name : group) {
            String key;
            _ZN3WTF6StringC1EPKcj(&key, name, static_cast<unsigned>(std::strlen(name)));
            add(key.impl);
            key.impl = nullptr;
        }
    };
    addNames(names);
    if (extraNames.size() && ProgramWebKitVersion() == WebKitVersion::V610) {
        const auto scripts = BuildSet(extraNames, {}, legacy);
        for (unsigned i = 0; i < scripts.size; ++i)
            if (scripts.keys.table[i]) add(scripts.keys.table[i]);
        FreeTable(scripts.keys.table, legacy);
    } else addNames(extraNames);
    return {{table}, size, size - 1, count, 0};
}

bool ProgramHasSdk500OrLater() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t sdk500 = 0x05000000;
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, ProgramParameters() + prosperoSdkVersionOffset, sizeof(sdkVersion));
    return sdkVersion >= sdk500;
}

}  // namespace

const StringImpl* MimeTypeInput::Read(const String& type) {
    const auto* impl = ReadMimeValue(&type.impl);
    return impl ? ReadEntry(impl, 0) : nullptr;
}

const StringImpl* MimeTypeInput::ReadEntry(const StringImpl* entry, unsigned length) {
    m_impl = ReadMimeValue(entry);
    if (!m_impl.length || (length && length != m_impl.length)) return nullptr;
    const bool is8Bit = m_impl.hashAndFlags & 4;
    const std::size_t bytes = std::size_t{m_impl.length} * (is8Bit ? 1 : sizeof(char16_t));
    auto* storage = m_inline.data();
    if (bytes > sizeof(m_inline)) {
        if (m_impl.length > 0x7FFFFFFFu || !GuestReadable_nid_no_patch(m_impl.data, bytes)) throw std::invalid_argument("invalid MIME type length or storage");
        m_overflow.resize((bytes + 1) / sizeof(char16_t));
        storage = m_overflow.data();
    }
    if (!GuestCopyIn_nid_no_patch(storage, m_impl.data, bytes)) throw std::invalid_argument("unreadable MIME type characters");
    m_impl.data = storage;
    return &m_impl;
}

CaseInsensitiveStringSet608 MakeMimeTypeSet608(std::initializer_list<const char*> names, std::initializer_list<const char*> extraNames) {
    return BuildSet(names, extraNames, true);
}

CaseInsensitiveStringSet MakeMimeTypeSet(std::initializer_list<const char*> names, std::initializer_list<const char*> extraNames) {
    const auto set = BuildSet(names, extraNames, false);
    auto* fields = reinterpret_cast<unsigned*>(set.keys.table);
    fields[TableSize] = set.size;
    fields[TableSizeMask] = set.mask;
    fields[KeyCount] = set.count;
    return set.keys;
}

bool ContainsMimeType(const CaseInsensitiveStringSet& set, const StringImpl& key) {
    const auto* table = ReadMimeValue(&set.table);
    if (!table) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(table);
    unsigned size;
    unsigned mask;
    if (ProgramBuiltBefore(0x03000000)) {
        const auto fields = ReadMimeValue(reinterpret_cast<const CaseInsensitiveStringSet608*>(&set));
        size = fields.size;
        mask = fields.mask;
    } else {
        if (address < MetadataSize) throw std::invalid_argument("invalid MIME type table");
        const auto fields = ReadMimeValue(reinterpret_cast<const std::array<unsigned, 4>*>(address - MetadataSize));
        size = fields[4 + TableSize];
        mask = fields[4 + TableSizeMask];
    }
    if (!size || mask != size - 1 || (size & mask)) return false;
    if (size > (std::numeric_limits<std::uintptr_t>::max() - address) / sizeof(*table)) throw std::invalid_argument("invalid MIME type table range");
    const unsigned hash = WtfAbi::HashIgnoringASCIICase(key);
    WtfAbi::ProgramProbe probe(hash);
    const auto* deleted = reinterpret_cast<const StringImpl*>(~std::uintptr_t{0});
    unsigned slot = hash & mask;
    MimeTypeInput candidate;
    for (unsigned i = 0; i < size; ++i) {
        const auto slotAddress = address + std::uintptr_t{slot} * sizeof(*table);
        const auto* entry = ReadMimeValue(reinterpret_cast<const StringImpl* const*>(slotAddress));
        if (!entry) return false;
        if (entry != deleted) {
            const auto* text = candidate.ReadEntry(entry, key.length);
            if (text && _ZN3WTF22equalIgnoringASCIICaseEPKNS_10StringImplES2_(text, &key)) return true;
        }
        slot = (slot + probe.Next()) & mask;
    }
    return false;
}

const CaseInsensitiveStringSet& PdfMimeTypeSet() {
    static constexpr std::initializer_list<const char*> names = {"application/pdf", "text/pdf"};
    if (ProgramBuiltBefore(0x03000000)) {
        static const auto legacy = MakeMimeTypeSet608(names);
        return legacy.keys;
    }
    static const auto set = MakeMimeTypeSet(names);
    return set;
}

const CaseInsensitiveStringSet& SupportedImageMimeTypeSet() {
    if (ProgramBuiltBefore(0x03000000)) {
        static const auto legacy = MakeMimeTypeSet608({
            "image/jpeg", "image/png", "image/gif", "image/bmp", "image/vnd.microsoft.icon",
            "image/x-icon", "image/x-xbitmap",
        });
        return legacy.keys;
    }
    static const CaseInsensitiveStringSet setWithWebP = MakeMimeTypeSet({
        "image/jpeg", "image/png", "image/gif", "image/bmp", "image/vnd.microsoft.icon",
        "image/x-icon", "image/x-xbitmap", "image/apng", "image/webp",
    });
    static const CaseInsensitiveStringSet setWithoutWebP = MakeMimeTypeSet({
        "image/jpeg", "image/png", "image/gif", "image/bmp", "image/vnd.microsoft.icon",
        "image/x-icon", "image/x-xbitmap", "image/apng",
    });
    return ProgramHasSdk500OrLater() ? setWithWebP : setWithoutWebP;
}

const CaseInsensitiveStringSet& UnsupportedTextMimeTypeSet() {
    static constexpr std::initializer_list<const char*> names = {
        "text/calendar", "text/x-calendar", "text/x-vcalendar", "text/vcalendar", "text/vcard",
        "text/x-vcard", "text/directory", "text/ldif", "text/qif", "text/x-qif",
        "text/x-csv", "text/x-vcf", "text/rtf",
    };
    if (ProgramBuiltBefore(0x03000000)) {
        static const auto legacy = MakeMimeTypeSet608(names);
        return legacy.keys;
    }
    static const auto set = MakeMimeTypeSet(names);
    return set;
}

}  // namespace NKWebKit::WebCoreAbi
