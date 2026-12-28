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
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/MimeTypeSets.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace NKWebKit::WebCoreAbi {

namespace {

using WtfAbi::CaseInsensitiveStringSet;
using WtfAbi::String;
using WtfAbi::StringImpl;

constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
constexpr unsigned MinimumTableSize = 8;
constexpr int TableSize = -1;
constexpr int TableSizeMask = -2;
constexpr int KeyCount = -3;

unsigned* Metadata(StringImpl** table) {
    return reinterpret_cast<unsigned*>(table);
}

StringImpl** AllocateTable(unsigned tableSize, unsigned keyCount) {
    auto* storage = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(MetadataSize + std::size_t{tableSize} * sizeof(StringImpl*)));
    auto** table = reinterpret_cast<StringImpl**>(storage + MetadataSize);
    Metadata(table)[TableSize] = tableSize;
    Metadata(table)[TableSizeMask] = tableSize - 1;
    Metadata(table)[KeyCount] = keyCount;
    return table;
}

unsigned DoubleHash(unsigned key) {
    key = ~key + (key >> 23);
    key ^= key << 12;
    key ^= key >> 7;
    key ^= key << 2;
    key ^= key >> 20;
    return key;
}

void Insert(StringImpl** table, StringImpl* lowercaseKey) {
    const unsigned mask = Metadata(table)[TableSizeMask];
    const unsigned hash = _ZNK3WTF10StringImpl12hashSlowCaseEv(lowercaseKey);
    const unsigned step = 1 | DoubleHash(hash);
    unsigned slot = hash & mask;
    while (table[slot]) slot = (slot + step) & mask;
    table[slot] = lowercaseKey;
}

StringImpl** Grow(StringImpl** table) {
    const unsigned tableSize = Metadata(table)[TableSize];
    StringImpl** grown = AllocateTable(tableSize * 2, Metadata(table)[KeyCount]);
    for (unsigned slot = 0; slot < tableSize; ++slot)
        if (table[slot]) Insert(grown, table[slot]);
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(table) - MetadataSize);
    return grown;
}

CaseInsensitiveStringSet MakeSet(std::initializer_list<const char*> lowercaseNames) {
    StringImpl** table = AllocateTable(MinimumTableSize, 0);
    for (const char* name : lowercaseNames) {
        String key;
        _ZN3WTF6StringC1EPKcj(&key, name, static_cast<unsigned>(std::strlen(name)));
        Insert(table, key.impl);
        key.impl = nullptr;
        const unsigned keyCount = ++Metadata(table)[KeyCount];
        if (keyCount * 4 >= Metadata(table)[TableSize] * 3) table = Grow(table);
    }
    return {table};
}

bool ProgramHasSdk500OrLater() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t sdk500 = 0x05000000;
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, ProgramParameters() + prosperoSdkVersionOffset, sizeof(sdkVersion));
    return sdkVersion >= sdk500;
}

}  // namespace

const CaseInsensitiveStringSet& PdfMimeTypeSet() {
    static const CaseInsensitiveStringSet set = MakeSet({"application/pdf", "text/pdf"});
    return set;
}

const CaseInsensitiveStringSet& SupportedImageMimeTypeSet() {
    static const CaseInsensitiveStringSet setWithWebP = MakeSet({
        "image/jpeg", "image/png", "image/gif", "image/bmp", "image/vnd.microsoft.icon",
        "image/x-icon", "image/x-xbitmap", "image/apng", "image/webp",
    });
    static const CaseInsensitiveStringSet setWithoutWebP = MakeSet({
        "image/jpeg", "image/png", "image/gif", "image/bmp", "image/vnd.microsoft.icon",
        "image/x-icon", "image/x-xbitmap", "image/apng",
    });
    return ProgramHasSdk500OrLater() ? setWithWebP : setWithoutWebP;
}

const CaseInsensitiveStringSet& UnsupportedTextMimeTypeSet() {
    static const CaseInsensitiveStringSet set = MakeSet({
        "text/calendar", "text/x-calendar", "text/x-vcalendar", "text/vcalendar", "text/vcard",
        "text/x-vcard", "text/directory", "text/ldif", "text/qif", "text/x-qif",
        "text/x-csv", "text/x-vcf", "text/rtf",
    });
    return set;
}

}  // namespace NKWebKit::WebCoreAbi
