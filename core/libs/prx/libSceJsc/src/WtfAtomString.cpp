/*
 * Copyright (C) 2004-2008, 2013-2014 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2015 Yusuke Suzuki<utatane.tea@gmail.com>. All rights reserved.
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
 * Derived from Source/WTF/wtf/text/AtomStringImpl.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2013 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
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
 * Derived from Source/WTF/wtf/text/AtomStringTable.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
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
 * Derived from Source/WTF/wtf/text/StringImpl.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 2005-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Derived from Source/WTF/wtf/text/StringHasher.h@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 2011, 2014-2015 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WTF/wtf/persistence/PersistentCoders.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/WtfAtomStringExports.hpp"
#include "prx/libSceJsc/src/WtfFastMalloc.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using Jsc::WtfAbi::StringImpl;

constexpr unsigned FlagCount = 8;
constexpr unsigned MaskHash = (1u << (32 - FlagCount)) - 1;
constexpr unsigned HashFlagStringKindIsAtom = 1u << 4;
constexpr unsigned RefCountIncrement = 2;
constexpr unsigned StringHashingStartValue = 0x9E3779B9u;
constexpr std::size_t MaxLength = std::numeric_limits<std::int32_t>::max();
constexpr std::size_t CharactersOffset = offsetof(StringImpl, hashAndFlags) + sizeof(StringImpl::hashAndFlags);
constexpr std::size_t GuestChunk = 4096;

static_assert(Jsc::WtfAbi::StringImplFlag8Bit == 1u << 2);
static_assert(CharactersOffset == 20);

template<typename CharacterType> std::size_t MaxInternalLength() {
    return std::min(MaxLength, (std::numeric_limits<unsigned>::max() - sizeof(StringImpl)) / sizeof(CharacterType));
}

unsigned CalculateWithTwoCharacters(unsigned hash, unsigned firstCharacter, unsigned secondCharacter) {
    unsigned result = hash;
    result += firstCharacter;
    result = (result << 16) ^ ((secondCharacter << 11) ^ result);
    result += result >> 11;
    return result;
}

unsigned CalculateWithRemainingLastCharacter(unsigned hash, unsigned character) {
    unsigned result = hash;
    result += character;
    result ^= result << 11;
    result += result >> 17;
    return result;
}

unsigned AvalancheBits(unsigned hash) {
    unsigned result = hash;
    result ^= result << 3;
    result += result >> 5;
    result ^= result << 2;
    result += result >> 15;
    result ^= result << 10;
    return result;
}

template<typename CharacterType> unsigned ComputeHashAndMaskTop8Bits(const CharacterType* characters, std::size_t length) {
    unsigned result = StringHashingStartValue;
    for (std::size_t i = 0; i + 1 < length; i += 2)
        result = CalculateWithTwoCharacters(result, characters[i], characters[i + 1]);
    if (length & 1) result = CalculateWithRemainingLastCharacter(result, characters[length - 1]);
    result = AvalancheBits(result) & MaskHash;
    return result ? result : 0x80000000u >> FlagCount;
}

bool Is8Bit(const StringImpl& string) {
    return string.hashAndFlags & Jsc::WtfAbi::StringImplFlag8Bit;
}

template<typename CharacterType> bool Equal(const StringImpl& string, const CharacterType* characters, std::size_t length) {
    if (string.length != length) return false;
    if (Is8Bit(string)) {
        const auto* data = static_cast<const std::uint8_t*>(string.data);
        for (std::size_t i = 0; i < length; ++i)
            if (data[i] != characters[i]) return false;
        return true;
    }
    const auto* data = static_cast<const char16_t*>(string.data);
    for (std::size_t i = 0; i < length; ++i)
        if (data[i] != characters[i]) return false;
    return true;
}

class AtomStringTable {
public:
    AtomStringTable() = default;
    AtomStringTable(const AtomStringTable&) = delete;
    AtomStringTable& operator=(const AtomStringTable&) = delete;

    ~AtomStringTable() {
        for (auto& entry : strings) entry.second->hashAndFlags &= ~HashFlagStringKindIsAtom;
    }

    template<typename CharacterType> StringImpl* Find(unsigned hash, const CharacterType* characters, std::size_t length) const {
        auto [begin, end] = strings.equal_range(hash);
        for (auto iterator = begin; iterator != end; ++iterator)
            if (Equal(*iterator->second, characters, length)) return iterator->second;
        return nullptr;
    }

    void Add(unsigned hash, StringImpl* string) {
        strings.emplace(hash, string);
    }

private:
    std::unordered_multimap<unsigned, StringImpl*> strings;
};

AtomStringTable& CurrentTable() {
    return HostThreadLocal<AtomStringTable, AtomStringTable>();
}

const Jsc::WtfAbi::PersistenceAllocator& Allocator(const char* function) {
    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error(std::string(function) + ": the string requires libSceNKWebKit fastMalloc");
    return *allocator;
}

template<typename CharacterType> StringImpl* CreateUninitialized(std::size_t length, CharacterType*& characters, const char* function) {
    if (length > MaxInternalLength<CharacterType>())
        throw std::length_error(std::string(function) + ": string longer than StringImpl allows");
    const std::size_t size = std::max(sizeof(StringImpl), CharactersOffset + length * sizeof(CharacterType));
    void* storage = Allocator(function).allocate(size);
    if (!storage) throw std::bad_alloc();
    characters = reinterpret_cast<CharacterType*>(static_cast<std::uint8_t*>(storage) + CharactersOffset);
    const unsigned flags = sizeof(CharacterType) == 1 ? Jsc::WtfAbi::StringImplFlag8Bit : 0u;
    return new (storage) StringImpl{RefCountIncrement, static_cast<unsigned>(length), characters, flags};
}

void MakeAtom(StringImpl& string, unsigned hash) {
    string.hashAndFlags |= hash << FlagCount;
    string.hashAndFlags |= HashFlagStringKindIsAtom;
}

template<typename CharacterType> std::vector<CharacterType> ReadNullTerminated(const CharacterType* source, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    std::vector<std::uint8_t> bytes;
    std::size_t scanned = 0;
    for (;;) {
        const std::size_t offset = bytes.size();
        if (address > std::numeric_limits<std::uintptr_t>::max() - offset)
            throw std::invalid_argument(std::string(function) + ": unreadable characters");
        const std::uintptr_t current = address + offset;
        const std::size_t count = GuestChunk - current % GuestChunk;
        bytes.resize(offset + count);
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(bytes.data() + offset, reinterpret_cast<const void*>(current), count);
        errno = savedErrno;
        if (!copied) throw std::invalid_argument(std::string(function) + ": unreadable characters");
        for (; (scanned + 1) * sizeof(CharacterType) <= bytes.size(); ++scanned) {
            CharacterType unit;
            std::memcpy(&unit, bytes.data() + scanned * sizeof(CharacterType), sizeof(unit));
            if (!unit) {
                std::vector<CharacterType> characters(scanned);
                if (scanned) std::memcpy(characters.data(), bytes.data(), scanned * sizeof(CharacterType));
                return characters;
            }
            if (scanned >= MaxLength)
                throw std::length_error(std::string(function) + ": string longer than StringImpl allows");
        }
    }
}

StringImpl* AddLatin1(const std::vector<std::uint8_t>& characters, const char* function) {
    const unsigned hash = ComputeHashAndMaskTop8Bits(characters.data(), characters.size());
    auto& table = CurrentTable();
    if (StringImpl* existing = table.Find(hash, characters.data(), characters.size())) {
        existing->refCount += RefCountIncrement;
        return existing;
    }
    std::uint8_t* data = nullptr;
    StringImpl* string = CreateUninitialized(characters.size(), data, function);
    std::memcpy(data, characters.data(), characters.size());
    try {
        table.Add(hash, string);
    } catch (...) {
        Allocator(function).deallocate(string);
        throw;
    }
    MakeAtom(*string, hash);
    return string;
}

StringImpl* AddUtf16(const std::vector<char16_t>& characters, const char* function) {
    const unsigned hash = ComputeHashAndMaskTop8Bits(characters.data(), characters.size());
    auto& table = CurrentTable();
    if (StringImpl* existing = table.Find(hash, characters.data(), characters.size())) {
        existing->refCount += RefCountIncrement;
        return existing;
    }
    std::uint8_t* data8 = nullptr;
    StringImpl* string = CreateUninitialized(characters.size(), data8, function);
    for (std::size_t i = 0; i < characters.size(); ++i) {
        if (characters[i] > 0xFF) {
            char16_t* data16 = nullptr;
            StringImpl* wide = nullptr;
            try {
                wide = CreateUninitialized(characters.size(), data16, function);
            } catch (...) {
                Allocator(function).deallocate(string);
                throw;
            }
            std::memcpy(data16, characters.data(), characters.size() * sizeof(char16_t));
            Allocator(function).deallocate(string);
            string = wide;
            break;
        }
        data8[i] = static_cast<std::uint8_t>(characters[i]);
    }
    try {
        table.Add(hash, string);
    } catch (...) {
        Allocator(function).deallocate(string);
        throw;
    }
    MakeAtom(*string, hash);
    return string;
}

template<typename CharacterType> StringImpl* AddNullTerminated(const CharacterType* source, const char* function) {
    if (!source) return nullptr;
    const auto characters = ReadNullTerminated(source, function);
    if (characters.empty()) NotImplemented_nid_no_patch(function);
    if constexpr (sizeof(CharacterType) == 1)
        return AddLatin1(characters, function);
    else
        return AddUtf16(characters, function);
}

}

extern "C" {

StringImpl** APS5_VABI _ZN3WTF14AtomStringImpl3addEPKh(StringImpl** result, const unsigned char* characters) {
    if (!result) throw std::invalid_argument("WTF::AtomStringImpl::add(const LChar*) requires return storage");
    *result = AddNullTerminated(characters, __func__);
    return result;
}

StringImpl** APS5_VABI _ZN3WTF14AtomStringImpl3addEPKDs(StringImpl** result, const char16_t* characters) {
    if (!result) throw std::invalid_argument("WTF::AtomStringImpl::add(const UChar*) requires return storage");
    *result = AddNullTerminated(characters, __func__);
    return result;
}

Jsc::WtfAbi::OptionalString* APS5_VABI _ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalString* result, Jsc::WtfAbi::PersistenceDecoder* decoder) {
    if (!result || !decoder)
        throw std::invalid_argument("WTF::Persistence::Coder<AtomString>::decode requires return storage and a decoder");
    Jsc::WtfAbi::OptionalString decoded{};
    _ZN3WTF11Persistence5CoderINS_6StringEE6decodeERNS0_7DecoderE(&decoded, decoder);
    *result = {};
    if (!decoded.hasValue) return result;
    result->hasValue = true;
    StringImpl* string = decoded.value;
    if (!string) return result;
    unsigned hash;
    StringImpl* existing;
    auto& table = CurrentTable();
    if (Is8Bit(*string)) {
        const auto* characters = static_cast<const std::uint8_t*>(string->data);
        hash = ComputeHashAndMaskTop8Bits(characters, string->length);
        existing = table.Find(hash, characters, string->length);
    } else {
        const auto* characters = static_cast<const char16_t*>(string->data);
        hash = ComputeHashAndMaskTop8Bits(characters, string->length);
        existing = table.Find(hash, characters, string->length);
    }
    string->hashAndFlags |= hash << FlagCount;
    if (existing) {
        existing->refCount += RefCountIncrement;
        Allocator(__func__).deallocate(string);
        result->value = existing;
        return result;
    }
    try {
        table.Add(hash, string);
    } catch (...) {
        Allocator(__func__).deallocate(string);
        throw;
    }
    string->hashAndFlags |= HashFlagStringKindIsAtom;
    result->value = string;
    return result;
}

}
