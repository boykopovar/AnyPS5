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
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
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
 * Derived from Source/WTF/wtf/text/WTFString.cpp@c55364d53f971f63a709976f168d932d558b8909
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
 * Copyright (C) 2018-2019 Apple Inc. All rights reserved.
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
 * Derived from Source/WTF/wtf/text/StringToIntegerConversion.h@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/WtfStringCreateExports.hpp"
#include "prx/libSceJsc/include/WtfStringSearchExports.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Jsc::WtfAbi::ASCIILiteral;
using Jsc::WtfAbi::CodeUnitMatchFunction;
using Jsc::WtfAbi::String;
using Jsc::WtfAbi::StringDestroyFunction;
using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringVector;

constexpr unsigned MaxLength = 0x7FFFFFFFu;
constexpr std::size_t NotFound = std::numeric_limits<std::size_t>::max();
constexpr std::size_t TailOffset = 20;
constexpr unsigned OwnershipInternal = 0;
constexpr unsigned OwnershipOwned = 1;
constexpr unsigned OwnershipSubstring = 2;
constexpr unsigned OwnershipExternal = 3;

std::atomic<StringDestroyFunction> registeredStringDestroy{nullptr};

struct AllocationHeader {
    void* raw;
    std::size_t size;
};

constexpr std::size_t AllocationAlignment = 16;

void* Allocate(std::size_t size) {
    constexpr std::size_t slack = AllocationAlignment + sizeof(AllocationHeader);
    if (size > std::numeric_limits<std::size_t>::max() - slack) throw std::bad_alloc();
    void* raw = std::malloc(size + slack);
    if (!raw) throw std::bad_alloc();
    const auto rawAddress = reinterpret_cast<std::uintptr_t>(raw);
    const std::uintptr_t payload = (rawAddress + sizeof(AllocationHeader) + AllocationAlignment - 1) & ~std::uintptr_t{AllocationAlignment - 1};
    auto* header = reinterpret_cast<AllocationHeader*>(payload - sizeof(AllocationHeader));
    header->raw = raw;
    header->size = size;
    return reinterpret_cast<void*>(payload);
}

void Deallocate(void* pointer) {
    if (!pointer) return;
    std::free(reinterpret_cast<AllocationHeader*>(static_cast<char*>(pointer) - sizeof(AllocationHeader))->raw);
}

constexpr unsigned EmptyStringHash() {
    unsigned result = 0x9E3779B9u;
    result ^= result << 3;
    result += result >> 5;
    result ^= result << 2;
    result += result >> 15;
    result ^= result << 10;
    result &= 0x00FFFFFFu;
    return result ? result : 0x00800000u;
}

struct Text {
    const void* data;
    unsigned length;
    bool is8Bit;

    char16_t operator[](unsigned index) const {
        return is8Bit ? static_cast<const unsigned char*>(data)[index] : static_cast<const char16_t*>(data)[index];
    }
};

struct OwnedText {
    std::vector<unsigned char> narrow;
    std::vector<char16_t> wide;
    bool is8Bit = true;

    Text View() const {
        return {is8Bit ? static_cast<const void*>(narrow.data()) : static_cast<const void*>(wide.data()),
                static_cast<unsigned>(is8Bit ? narrow.size() : wide.size()), is8Bit};
    }
};

void CopyGuestBytes(void* destination, const void* source, std::size_t bytes, const char* function) {
    if (bytes == 0) return;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    if (base == 0 || bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
    auto* target = static_cast<unsigned char*>(destination);
    for (std::size_t offset = 0; offset < bytes;) {
        const auto current = base + offset;
        const std::size_t step = std::min(std::size_t{4096} - current % std::size_t{4096}, bytes - offset);
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(target + offset, reinterpret_cast<const void*>(current), step);
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        offset += step;
    }
}

template<typename T> void WriteGuestValue(T* destination, const T& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

template<typename T> void RequireWritableSlot(T* pointer, const char* function) {
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null WTF string argument");
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(pointer, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

StringImpl* ReadStringImplPointer(const String* pointer, const char* function) {
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null WTF string argument");
    StringImpl* impl = nullptr;
    CopyGuestBytes(&impl, &pointer->impl, sizeof(impl), function);
    return impl;
}

StringImpl ReadStringImpl(const StringImpl* pointer, const char* function) {
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null WTF string argument");
    StringImpl copy{};
    CopyGuestBytes(&copy, pointer, sizeof(copy), function);
    return copy;
}

bool Is8Bit(const StringImpl& impl) {
    return impl.hashAndFlags & Jsc::WtfAbi::StringImplFlag8Bit;
}

template<typename T> void AppendGuestElements(std::vector<T>& destination, const T* source, std::size_t count, const char* function) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) GuestFault_nid_no_patch(function);
    const std::size_t totalBytes = count * sizeof(T);
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    if (base == 0 || totalBytes - 1 > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
    T chunk[4096 / sizeof(T)];
    for (std::size_t elements = 0; elements < count;) {
        const auto current = base + elements * sizeof(T);
        const std::size_t pageRemaining = std::size_t{4096} - current % std::size_t{4096};
        std::size_t step = pageRemaining / sizeof(T);
        if (step == 0) step = 1;
        step = std::min(step, std::min(std::size(chunk), count - elements));
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), step * sizeof(T));
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        destination.insert(destination.end(), chunk, chunk + step);
        elements += step;
    }
}

OwnedText CopyImplSlice(const StringImpl& impl, unsigned start, unsigned count, const char* function) {
    OwnedText result;
    result.is8Bit = Is8Bit(impl);
    if (!count) return result;
    if (!impl.data) GuestFault_nid_no_patch(function);
    const auto base = reinterpret_cast<std::uintptr_t>(impl.data);
    const std::size_t byteOffset = std::size_t{start} * (result.is8Bit ? 1 : sizeof(char16_t));
    if (byteOffset > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
    const auto* const slice = reinterpret_cast<const void*>(base + byteOffset);
    if (result.is8Bit) AppendGuestElements(result.narrow, static_cast<const unsigned char*>(slice), count, function);
    else AppendGuestElements(result.wide, static_cast<const char16_t*>(slice), count, function);
    return result;
}

OwnedText CopyImplText(const StringImpl& impl, const char* function) {
    return CopyImplSlice(impl, 0, impl.length, function);
}

std::vector<unsigned char> CopyGuestCString(const unsigned char* source, std::size_t limit, const char* limitMessage, const char* function) {
    std::vector<unsigned char> result;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    unsigned char chunk[4096];
    for (std::size_t offset = 0;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
        const auto current = base + offset;
        const std::size_t step = std::min(sizeof(chunk) - current % sizeof(chunk), std::numeric_limits<std::uintptr_t>::max() - current + 1);
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), step);
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        if (const void* end = std::memchr(chunk, 0, step)) {
            const auto part = static_cast<std::size_t>(static_cast<const unsigned char*>(end) - chunk);
            if (offset + part > limit) throw std::length_error(limitMessage);
            result.insert(result.end(), chunk, chunk + part);
            return result;
        }
        if (offset + step > limit) throw std::length_error(limitMessage);
        result.insert(result.end(), chunk, chunk + step);
        offset += step;
    }
}

std::size_t GuestCStringLength(const char* source, std::size_t limit, const char* limitMessage, const char* function) {
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    char chunk[4096];
    for (std::size_t offset = 0;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) GuestFault_nid_no_patch(function);
        const auto current = base + offset;
        const std::size_t step = std::min(sizeof(chunk) - current % sizeof(chunk), std::numeric_limits<std::uintptr_t>::max() - current + 1);
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), step);
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        if (const void* end = std::memchr(chunk, 0, step)) {
            const auto length = offset + static_cast<std::size_t>(static_cast<const char*>(end) - chunk);
            if (length > limit) throw std::length_error(limitMessage);
            return length;
        }
        if (offset + step > limit) throw std::length_error(limitMessage);
        offset += step;
    }
}

std::u16string CopyGuestU16String(const char16_t* source, std::size_t maxExclusive, const char* limitMessage, const char* function) {
    std::u16string result;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    char16_t chunk[2048];
    for (std::size_t units = 0;;) {
        if (units > (std::numeric_limits<std::uintptr_t>::max() - base) / sizeof(char16_t)) GuestFault_nid_no_patch(function);
        const auto current = base + units * sizeof(char16_t);
        const std::size_t pageRemaining = std::size_t{4096} - current % std::size_t{4096};
        std::size_t count = pageRemaining / sizeof(char16_t);
        if (count == 0) count = 1;
        if (count > std::size(chunk)) count = std::size(chunk);
        const std::size_t byteCount = count * sizeof(char16_t);
        if (byteCount - 1 > std::numeric_limits<std::uintptr_t>::max() - current) GuestFault_nid_no_patch(function);
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(current), byteCount);
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        for (std::size_t index = 0; index < count; ++index) {
            if (chunk[index] == 0) return result;
            if (result.size() + 1 >= maxExclusive) throw std::length_error(limitMessage);
            result.push_back(chunk[index]);
        }
        units += count;
    }
}

template<typename T> void RequireCharacters(T characters, const char* function) {
    if (!characters) throw std::invalid_argument(std::string(function) + ": null character pointer");
}

StringImpl* Ref(StringImpl& impl) {
    impl.refCount += 2;
    return &impl;
}

StringImpl* RefChecked(StringImpl* impl, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(&impl->refCount, sizeof(impl->refCount));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return Ref(*impl);
}

StringImpl& EmptyImpl() {
    static const unsigned char characters[1] = {};
    static StringImpl impl{1, 0, characters, (EmptyStringHash() << 8) | Jsc::WtfAbi::StringImplFlagAtom | Jsc::WtfAbi::StringImplFlagDidReportCost | Jsc::WtfAbi::StringImplFlag8Bit};
    return impl;
}

String Empty() {
    return String(Ref(EmptyImpl()));
}

void Deref(StringImpl* impl);

unsigned Ownership(const StringImpl& impl) {
    return impl.hashAndFlags & Jsc::WtfAbi::StringImplMaskBufferOwnership;
}

StringDestroyFunction RequiredDestroy(const StringImpl& impl) {
    constexpr unsigned listedKinds = Jsc::WtfAbi::StringImplFlagAtom | Jsc::WtfAbi::StringImplFlagSymbol;
    if (!(impl.hashAndFlags & listedKinds) && Ownership(impl) != OwnershipExternal) return nullptr;
    const StringDestroyFunction destroy = registeredStringDestroy.load(std::memory_order_acquire);
    if (!destroy) throw std::logic_error("WTF::StringImpl::destroy: atom, symbol and external-buffer strings require libSceNKWebKit");
    return destroy;
}

void Destroy(StringImpl* impl) {
    if (const StringDestroyFunction destroy = RequiredDestroy(*impl)) {
        destroy(impl);
        return;
    }
    switch (Ownership(*impl)) {
    case OwnershipInternal:
        break;
    case OwnershipOwned:
        Deallocate(const_cast<void*>(impl->data));
        break;
    case OwnershipSubstring:
        Deref(*reinterpret_cast<StringImpl**>(reinterpret_cast<unsigned char*>(impl) + sizeof(StringImpl)));
        break;
    }
    Deallocate(impl);
}

void Deref(StringImpl* impl) {
    if (!impl) return;
    if (impl->refCount == 2) {
        Destroy(impl);
        return;
    }
    impl->refCount -= 2;
}

std::size_t MaxInternalLength(bool is8Bit) {
    return std::min<std::size_t>(MaxLength, (std::numeric_limits<unsigned>::max() - sizeof(StringImpl)) / (is8Bit ? 1 : 2));
}

String CreateUninitialized(std::size_t length, bool is8Bit, void*& data) {
    if (!length) {
        data = nullptr;
        return Empty();
    }
    if (length > MaxInternalLength(is8Bit)) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
    void* storage = Allocate(std::max(sizeof(StringImpl), TailOffset + length * (is8Bit ? 1 : 2)));
    data = static_cast<unsigned char*>(storage) + TailOffset;
    return String(new (storage) StringImpl{2, static_cast<unsigned>(length), data, is8Bit ? Jsc::WtfAbi::StringImplFlag8Bit : 0u});
}

void Store(void* data, bool is8Bit, std::size_t index, char16_t character) {
    if (is8Bit) static_cast<unsigned char*>(data)[index] = static_cast<unsigned char>(character);
    else static_cast<char16_t*>(data)[index] = character;
}

void CopyText(void* data, bool is8Bit, std::size_t offset, Text source, unsigned start, unsigned count) {
    for (unsigned i = 0; i < count; ++i) Store(data, is8Bit, offset + i, source[start + i]);
}

String CreateCopy(Text source) {
    if (!source.data || !source.length) return Empty();
    void* data;
    String result = CreateUninitialized(source.length, source.is8Bit, data);
    CopyText(data, source.is8Bit, 0, source, 0, source.length);
    return result;
}

String CreateWithoutCopying(const void* characters, unsigned length, bool is8Bit) {
    if (length && !characters) throw std::invalid_argument("WTF::StringImpl::createWithoutCopying: null characters with a nonzero length");
    void* storage = Allocate(sizeof(StringImpl));
    return String(new (storage) StringImpl{2, length, characters, is8Bit ? Jsc::WtfAbi::StringImplFlag8Bit : 0u});
}

bool IsSpaceOrNewline(char16_t character) {
    if (character <= 0xFF) return character == ' ' || (character >= 0x9 && character <= 0xD);
    return character == 0x1680 || (character >= 0x2000 && character <= 0x200A) || character == 0x2028 || character == 0x205F || character == 0x3000;
}

template<typename Predicate> String StripMatched(StringImpl* implPtr, const StringImpl& implCopy, Predicate predicate, const char* function) {
    const OwnedText owned = CopyImplText(implCopy, function);
    const Text text = owned.View();
    if (!text.length) return String(RefChecked(implPtr, function));
    unsigned start = 0;
    unsigned end = text.length - 1;
    while (start <= end && predicate(text[start])) ++start;
    if (start > end) return Empty();
    while (end && predicate(text[end])) --end;
    if (!start && end == text.length - 1) return String(RefChecked(implPtr, function));
    return CreateCopy({static_cast<const unsigned char*>(text.data) + std::size_t(start) * (text.is8Bit ? 1 : 2), end + 1 - start, text.is8Bit});
}

template<typename Predicate> String SimplifyMatched(StringImpl* implPtr, const StringImpl& implCopy, Predicate predicate, const char* function) {
    const OwnedText owned = CopyImplText(implCopy, function);
    const Text text = owned.View();
    std::u16string output;
    output.reserve(text.length);
    bool changedToSpace = false;
    unsigned from = 0;
    while (true) {
        while (from != text.length && predicate(text[from])) {
            if (text[from] != ' ') changedToSpace = true;
            ++from;
        }
        while (from != text.length && !predicate(text[from])) output.push_back(text[from++]);
        if (from == text.length) break;
        output.push_back(u' ');
    }
    if (!output.empty() && output.back() == u' ') output.pop_back();
    if (output.size() == text.length && !changedToSpace) return String(RefChecked(implPtr, function));
    if (output.empty()) return Empty();
    void* data = Allocate(output.size() * (text.is8Bit ? 1 : 2));
    for (std::size_t i = 0; i < output.size(); ++i) Store(data, text.is8Bit, i, output[i]);
    try {
        void* storage = Allocate(sizeof(StringImpl));
        return String(new (storage) StringImpl{2, static_cast<unsigned>(output.size()), data, (text.is8Bit ? Jsc::WtfAbi::StringImplFlag8Bit : 0u) | OwnershipOwned});
    } catch (...) {
        Deallocate(data);
        throw;
    }
}

String Substring(StringImpl* implPtr, const StringImpl& implCopy, unsigned start, unsigned length, const char* function) {
    if (start >= implCopy.length) return Empty();
    const unsigned maxLength = implCopy.length - start;
    if (length >= maxLength) {
        if (!start) return String(RefChecked(implPtr, function));
        length = maxLength;
    }
    const OwnedText owned = CopyImplSlice(implCopy, start, length, function);
    return CreateCopy(owned.View());
}

String SubstringFromSnapshot(StringImpl* implPtr, Text text, unsigned start, unsigned length, const char* function) {
    if (start >= text.length) return Empty();
    const unsigned maxLength = text.length - start;
    if (length >= maxLength) {
        if (!start) return String(RefChecked(implPtr, function));
        length = maxLength;
    }
    return CreateCopy({static_cast<const unsigned char*>(text.data) + std::size_t(start) * (text.is8Bit ? 1 : 2), length, text.is8Bit});
}

std::size_t FindCharacter(Text text, char16_t character, std::size_t start) {
    if (text.is8Bit && character > 0xFF) return NotFound;
    for (std::size_t i = start; i < text.length; ++i) {
        if (text[static_cast<unsigned>(i)] == character) return i;
    }
    return NotFound;
}

String ReplaceCharacter(StringImpl* implPtr, const StringImpl& implCopy, char16_t pattern, Text replacement, const char* function) {
    const OwnedText owned = CopyImplText(implCopy, function);
    const Text text = owned.View();
    unsigned matchCount = 0;
    for (std::size_t start = 0; (start = FindCharacter(text, pattern, start)) != NotFound; ++start) ++matchCount;
    if (!matchCount) return String(RefChecked(implPtr, function));
    if (replacement.length && matchCount > MaxLength / replacement.length) throw std::length_error("WTF::StringImpl::replace: result length above the maximum");
    const unsigned replaceSize = matchCount * replacement.length;
    unsigned newSize = text.length - matchCount;
    if (newSize >= MaxLength - replaceSize) throw std::length_error("WTF::StringImpl::replace: result length above the maximum");
    newSize += replaceSize;
    const bool is8Bit = text.is8Bit && replacement.is8Bit;
    void* data;
    String result = CreateUninitialized(newSize, is8Bit, data);
    std::size_t segmentStart = 0;
    std::size_t offset = 0;
    std::size_t segmentEnd;
    while ((segmentEnd = FindCharacter(text, pattern, segmentStart)) != NotFound) {
        const auto segmentLength = static_cast<unsigned>(segmentEnd - segmentStart);
        CopyText(data, is8Bit, offset, text, static_cast<unsigned>(segmentStart), segmentLength);
        offset += segmentLength;
        CopyText(data, is8Bit, offset, replacement, 0, replacement.length);
        offset += replacement.length;
        segmentStart = segmentEnd + 1;
    }
    CopyText(data, is8Bit, offset, text, static_cast<unsigned>(segmentStart), text.length - static_cast<unsigned>(segmentStart));
    return result;
}

void Assign(String* target, StringImpl* oldImpl, const StringImpl& oldCopy, String&& value, const char* function) {
    unsigned liveRefCount = 0;
    CopyGuestBytes(&liveRefCount, &oldImpl->refCount, sizeof(liveRefCount), function);
    if (liveRefCount == 2) RequiredDestroy(oldCopy);
    const int savedErrno = errno;
    const bool writableRef = GuestWritable_nid_no_patch(&oldImpl->refCount, sizeof(oldImpl->refCount));
    errno = savedErrno;
    if (!writableRef) GuestFault_nid_no_patch(function);
    StringImpl* nextImpl = value.Release();
    WriteGuestValue(&target->impl, nextImpl, function);
    Deref(oldImpl);
}

void ConstructFromLChars(String* self, const unsigned char* string, const char* function) {
    RequireWritableSlot(self, function);
    StringImpl* impl = string ? _ZN3WTF10StringImpl6createEPKh(string).Release() : nullptr;
    WriteGuestValue(&self->impl, impl, function);
}

void ConstructFromUChars(String* self, const char16_t* string, const char* function) {
    RequireWritableSlot(self, function);
    if (!string) {
        StringImpl* nullImpl = nullptr;
        WriteGuestValue(&self->impl, nullImpl, function);
        return;
    }
    const std::u16string copied = CopyGuestU16String(string, MaxLength, "WTF::String: null-terminated length above the maximum", function);
    StringImpl* impl = CreateCopy({copied.data(), static_cast<unsigned>(copied.size()), false}).Release();
    WriteGuestValue(&self->impl, impl, function);
}

void ConstructFromLiteral(String* self, ASCIILiteral characters, const char* function) {
    RequireWritableSlot(self, function);
    StringImpl* impl = _ZN3WTF10StringImpl17createFromLiteralEPKc(characters.characters).Release();
    WriteGuestValue(&self->impl, impl, function);
}

void AppendText(String* target, StringImpl* implPtr, const StringImpl& implCopy, Text other, const char* function) {
    const OwnedText owned = CopyImplText(implCopy, function);
    const Text text = owned.View();
    if (other.length > MaxLength - text.length) throw std::length_error("WTF::String::append: result length above the maximum");
    const bool is8Bit = text.is8Bit && other.is8Bit;
    void* data;
    String result = CreateUninitialized(std::size_t(text.length) + other.length, is8Bit, data);
    CopyText(data, is8Bit, 0, text, 0, text.length);
    CopyText(data, is8Bit, text.length, other, 0, other.length);
    Assign(target, implPtr, implCopy, std::move(result), function);
}

template<bool AllowEmptyEntries> StringVector Split(const String* self, const String* separator, const char* function) {
    StringImpl* const selfImplPtr = ReadStringImplPointer(self, function);
    StringImpl* const sepImplPtr = ReadStringImplPointer(separator, function);
    StringImpl selfCopy{};
    StringImpl sepCopy{};
    if (selfImplPtr) selfCopy = ReadStringImpl(selfImplPtr, function);
    if (sepImplPtr) sepCopy = ReadStringImpl(sepImplPtr, function);
    const OwnedText selfOwned = selfImplPtr ? CopyImplText(selfCopy, function) : OwnedText{};
    if (sepImplPtr) CopyImplText(sepCopy, function);
    const Text selfText = selfOwned.View();
    std::vector<StringImpl*> parts;
    try {
        const unsigned length = selfImplPtr ? selfCopy.length : 0;
        unsigned start = 0;
        if (selfImplPtr && sepImplPtr) {
            if (!sepCopy.length) throw std::invalid_argument("WTF::String::split: empty separator loops forever in WebKit");
            std::size_t end;
            while ((end = _ZN3WTF10StringImpl4findEPS0_j(selfImplPtr, sepImplPtr, start)) != NotFound) {
                if (AllowEmptyEntries || start != end) {
                    String part = SubstringFromSnapshot(selfImplPtr, selfText, start, static_cast<unsigned>(end) - start, function);
                    parts.push_back(part.impl);
                    part.Release();
                }
                start = static_cast<unsigned>(end) + sepCopy.length;
            }
        }
        if (AllowEmptyEntries || start != length) {
            String part = selfImplPtr ? SubstringFromSnapshot(selfImplPtr, selfText, start, MaxLength, function) : String();
            parts.push_back(part.impl);
            part.Release();
        }
        StringVector result;
        if (!parts.empty()) {
            result.buffer = static_cast<String*>(Allocate(parts.size() * sizeof(String)));
            result.capacity = static_cast<unsigned>(parts.size());
            for (std::size_t i = 0; i < parts.size(); ++i) new (&result.buffer[i]) String(parts[i]);
            result.size = result.capacity;
        }
        return result;
    } catch (...) {
        for (StringImpl* part : parts) Deref(part);
        throw;
    }
}

bool IsASCIIDigit(char16_t character) {
    return character >= '0' && character <= '9';
}

bool IsASCIIAlpha(char16_t character) {
    return (character | 0x20) >= 'a' && (character | 0x20) <= 'z';
}

bool IsCharacterAllowedInBase(char16_t character, int base) {
    if (character > 0x7F) return false;
    if (IsASCIIDigit(character)) return character - '0' < base;
    if (IsASCIIAlpha(character)) {
        if (base > 36) base = 36;
        return (character >= 'a' && character < 'a' + base - 10) || (character >= 'A' && character < 'A' + base - 10);
    }
    return false;
}

unsigned ToUIntStrict(Text text, bool* ok, int base, const char* function) {
    if (!base) throw std::invalid_argument("WTF::String::toUIntStrict: base 0 divides by zero in WebKit");
    if (base < 0) {
        if (ok) WriteGuestValue(ok, false, function);
        return 0;
    }
    constexpr unsigned integralMax = std::numeric_limits<unsigned>::max();
    const unsigned divisor = static_cast<unsigned>(base);
    const unsigned maxMultiplier = integralMax / divisor;
    unsigned value = 0;
    bool isOk = false;
    unsigned index = 0;
    unsigned length = text.length;
    while (length && IsSpaceOrNewline(text[index])) {
        --length;
        ++index;
    }
    if (length && text[index] == '+') {
        --length;
        ++index;
    }
    if (length && IsCharacterAllowedInBase(text[index], base)) {
        bool overflow = false;
        while (length && IsCharacterAllowedInBase(text[index], base)) {
            --length;
            const char16_t character = text[index];
            unsigned digit;
            if (IsASCIIDigit(character)) digit = character - '0';
            else if (character >= 'a') digit = character - 'a' + 10;
            else digit = character - 'A' + 10;
            if (value > maxMultiplier || (value == maxMultiplier && digit > integralMax % divisor)) {
                overflow = true;
                break;
            }
            value = divisor * value + digit;
            ++index;
        }
        if (!overflow) {
            while (length && IsSpaceOrNewline(text[index])) {
                --length;
                ++index;
            }
            isOk = !length;
        }
    }
    if (ok) WriteGuestValue(ok, isOk, function);
    return isOk ? value : 0;
}

}  // namespace

namespace Jsc::WtfAbi {

String::~String() {
    Deref(impl);
}

StringVector::~StringVector() {
    for (unsigned i = 0; i < size; ++i) buffer[i].~String();
    Deallocate(buffer);
}

void* AllocateBlock(std::size_t size) {
    return Allocate(size);
}

void FreeBlock(void* pointer) {
    Deallocate(pointer);
}

StringImpl* RefString(StringImpl& impl) {
    return Ref(impl);
}

void DerefString(StringImpl* impl) {
    Deref(impl);
}

}  // namespace Jsc::WtfAbi

extern "C" {

String APS5_VABI _ZN3WTF10StringImpl6createEPKh(const unsigned char* string) {
    if (!string) return Empty();
    const std::vector<unsigned char> copied = CopyGuestCString(string, MaxLength, "WTF::StringImpl::create: length above the maximum", __func__);
    return CreateCopy({copied.data(), static_cast<unsigned>(copied.size()), true});
}

String APS5_VABI _ZN3WTF10StringImpl20create8BitIfPossibleEPKDs(const char16_t* string) {
    RequireCharacters(string, __func__);
    const std::u16string copied = CopyGuestU16String(string, MaxLength, "WTF::StringImpl::create8BitIfPossible: length above the maximum", __func__);
    const bool latin1 = std::all_of(copied.begin(), copied.end(), [](char16_t character) { return character <= 0xFF; });
    if (copied.empty()) return Empty();
    void* data;
    String result = CreateUninitialized(copied.size(), latin1, data);
    CopyText(data, latin1, 0, {copied.data(), static_cast<unsigned>(copied.size()), false}, 0, static_cast<unsigned>(copied.size()));
    return result;
}

String APS5_VABI _ZN3WTF10StringImpl17createFromLiteralEPKc(const char* characters) {
    RequireCharacters(characters, __func__);
    const std::size_t length = GuestCStringLength(characters, std::numeric_limits<unsigned>::max(), "WTF::StringImpl::createFromLiteral: length above 32 bits", __func__);
    return CreateWithoutCopying(characters, static_cast<unsigned>(length), true);
}

String APS5_VABI _ZN3WTF10StringImpl17createFromLiteralEPKcj(const char* characters, unsigned length) {
    return CreateWithoutCopying(characters, length, true);
}

String APS5_VABI _ZN3WTF10StringImpl20createWithoutCopyingEPKDsj(const char16_t* characters, unsigned length) {
    if (!length) return Empty();
    return CreateWithoutCopying(characters, length, false);
}

String APS5_VABI _ZN3WTF10StringImpl20createWithoutCopyingEPKhj(const unsigned char* characters, unsigned length) {
    if (!length) return Empty();
    return CreateWithoutCopying(characters, length, true);
}

String APS5_VABI _ZN3WTF10StringImpl7replaceEDsPS0_(StringImpl* self, char16_t pattern, StringImpl* replacement) {
    const StringImpl implCopy = ReadStringImpl(self, __func__);
    if (!replacement) return String(RefChecked(self, __func__));
    const StringImpl replacementCopy = ReadStringImpl(replacement, __func__);
    const OwnedText replacementText = CopyImplText(replacementCopy, __func__);
    return ReplaceCharacter(self, implCopy, pattern, replacementText.View(), __func__);
}

String APS5_VABI _ZN3WTF10StringImpl7replaceEPS0_S1_(StringImpl* self, StringImpl* pattern, StringImpl* replacement) {
    const StringImpl implCopy = ReadStringImpl(self, __func__);
    if (!pattern || !replacement) return String(RefChecked(self, __func__));
    const StringImpl patternCopy = ReadStringImpl(pattern, __func__);
    const StringImpl replacementCopy = ReadStringImpl(replacement, __func__);
    const unsigned patternLength = patternCopy.length;
    if (!patternLength) return String(RefChecked(self, __func__));
    const OwnedText ownedText = CopyImplText(implCopy, __func__);
    CopyImplText(patternCopy, __func__);
    const OwnedText ownedWith = CopyImplText(replacementCopy, __func__);
    const Text text = ownedText.View();
    const Text with = ownedWith.View();
    unsigned matchCount = 0;
    for (std::size_t start = 0; (start = _ZN3WTF10StringImpl4findEPS0_j(self, pattern, static_cast<unsigned>(start))) != NotFound; start += patternLength) ++matchCount;
    if (!matchCount) return String(RefChecked(self, __func__));
    unsigned newSize = text.length - matchCount * patternLength;
    if (with.length && matchCount > MaxLength / with.length) throw std::length_error("WTF::StringImpl::replace: result length above the maximum");
    if (newSize > MaxLength - matchCount * with.length) throw std::length_error("WTF::StringImpl::replace: result length above the maximum");
    newSize += matchCount * with.length;
    const bool is8Bit = text.is8Bit && with.is8Bit;
    void* data;
    String result = CreateUninitialized(newSize, is8Bit, data);
    std::size_t segmentStart = 0;
    std::size_t offset = 0;
    std::size_t segmentEnd;
    while ((segmentEnd = _ZN3WTF10StringImpl4findEPS0_j(self, pattern, static_cast<unsigned>(segmentStart))) != NotFound) {
        const auto segmentLength = static_cast<unsigned>(segmentEnd - segmentStart);
        CopyText(data, is8Bit, offset, text, static_cast<unsigned>(segmentStart), segmentLength);
        offset += segmentLength;
        CopyText(data, is8Bit, offset, with, 0, with.length);
        offset += with.length;
        segmentStart = segmentEnd + patternLength;
    }
    CopyText(data, is8Bit, offset, text, static_cast<unsigned>(segmentStart), text.length - static_cast<unsigned>(segmentStart));
    return result;
}

String APS5_VABI _ZN3WTF10StringImpl7replaceEjjPS0_(StringImpl* self, unsigned position, unsigned lengthToReplace, StringImpl* string) {
    const StringImpl implCopy = ReadStringImpl(self, __func__);
    position = std::min(position, implCopy.length);
    lengthToReplace = std::min(lengthToReplace, implCopy.length - position);
    StringImpl insertedCopy{};
    if (string) insertedCopy = ReadStringImpl(string, __func__);
    const unsigned lengthToInsert = string ? insertedCopy.length : 0;
    if (!lengthToReplace && !lengthToInsert) return String(RefChecked(self, __func__));
    if (implCopy.length - lengthToReplace >= MaxLength - lengthToInsert) throw std::length_error("WTF::StringImpl::replace: result length above the maximum");
    const OwnedText ownedText = CopyImplText(implCopy, __func__);
    const OwnedText ownedInserted = string ? CopyImplText(insertedCopy, __func__) : OwnedText{};
    const Text text = ownedText.View();
    const Text inserted = string ? ownedInserted.View() : Text{nullptr, 0, true};
    const bool is8Bit = text.is8Bit && inserted.is8Bit;
    void* data;
    String result = CreateUninitialized(std::size_t(implCopy.length) - lengthToReplace + lengthToInsert, is8Bit, data);
    CopyText(data, is8Bit, 0, text, 0, position);
    CopyText(data, is8Bit, position, inserted, 0, lengthToInsert);
    CopyText(data, is8Bit, std::size_t(position) + lengthToInsert, text, position + lengthToReplace, implCopy.length - position - lengthToReplace);
    return result;
}

String APS5_VABI _ZN3WTF10StringImpl18simplifyWhiteSpaceEv(StringImpl* self) {
    const StringImpl implCopy = ReadStringImpl(self, __func__);
    return SimplifyMatched(self, implCopy, IsSpaceOrNewline, __func__);
}

void APS5_VABI _ZN3WTF6StringC1ENS_12ASCIILiteralE(String* self, ASCIILiteral characters) {
    ConstructFromLiteral(self, characters, __func__);
}

void APS5_VABI _ZN3WTF6StringC2ENS_12ASCIILiteralE(String* self, ASCIILiteral characters) {
    ConstructFromLiteral(self, characters, __func__);
}

void APS5_VABI _ZN3WTF6StringC1EPKDs(String* self, const char16_t* string) {
    ConstructFromUChars(self, string, __func__);
}

void APS5_VABI _ZN3WTF6StringC2EPKDs(String* self, const char16_t* string) {
    ConstructFromUChars(self, string, __func__);
}

void APS5_VABI _ZN3WTF6StringC1EPKh(String* self, const unsigned char* string) {
    ConstructFromLChars(self, string, __func__);
}

void APS5_VABI _ZN3WTF6StringC2EPKh(String* self, const unsigned char* string) {
    ConstructFromLChars(self, string, __func__);
}

String APS5_VABI _ZN3WTF6String23make16BitFrom8BitSourceEPKhm(const unsigned char* source, std::size_t length) {
    if (!length) return String();
    RequireCharacters(source, __func__);
    if (length > MaxLength) throw std::length_error("WTF::String::make16BitFrom8BitSource: length above the maximum");
    if (length > MaxInternalLength(false)) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
    std::vector<unsigned char> copied;
    AppendGuestElements(copied, source, length, __func__);
    void* data;
    String result = CreateUninitialized(length, false, data);
    CopyText(data, false, 0, {copied.data(), static_cast<unsigned>(length), true}, 0, static_cast<unsigned>(length));
    return result;
}

String APS5_VABI _ZN3WTF6String23make8BitFrom16BitSourceEPKDsm(const char16_t* source, std::size_t length) {
    if (!length) return String();
    RequireCharacters(source, __func__);
    if (length > MaxLength) throw std::length_error("WTF::String::make8BitFrom16BitSource: length above the maximum");
    std::vector<char16_t> copied;
    AppendGuestElements(copied, source, length, __func__);
    void* data;
    String result = CreateUninitialized(length, true, data);
    CopyText(data, true, 0, {copied.data(), static_cast<unsigned>(length), false}, 0, static_cast<unsigned>(length));
    return result;
}

void APS5_VABI _ZN3WTF6String6appendEDs(String* self, char16_t character) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (!implPtr) {
        StringImpl* created = CreateCopy({&character, 1, false}).Release();
        WriteGuestValue(&self->impl, created, __func__);
        return;
    }
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    if (implCopy.length >= MaxLength) throw std::length_error("WTF::String::append: result length above the maximum");
    const bool is8Bit = Is8Bit(implCopy) && character <= 0xFF;
    const unsigned char narrow = static_cast<unsigned char>(character);
    AppendText(self, implPtr, implCopy, is8Bit ? Text{&narrow, 1, true} : Text{&character, 1, false}, __func__);
}

void APS5_VABI _ZN3WTF6String6appendEPKDsj(String* self, const char16_t* characters, unsigned length) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (!implPtr) {
        if (characters) {
            if (length > MaxInternalLength(false)) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
            std::vector<char16_t> copied;
            AppendGuestElements(copied, characters, length, __func__);
            StringImpl* created = CreateCopy({copied.data(), length, false}).Release();
            WriteGuestValue(&self->impl, created, __func__);
        }
        return;
    }
    if (!length) return;
    RequireCharacters(characters, __func__);
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    if (length > MaxLength - implCopy.length) throw std::length_error("WTF::String::append: result length above the maximum");
    if (std::size_t(implCopy.length) + length > MaxInternalLength(false)) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
    const OwnedText owned = CopyImplText(implCopy, __func__);
    std::vector<char16_t> copied;
    AppendGuestElements(copied, characters, length, __func__);
    const Text text = owned.View();
    void* data;
    String result = CreateUninitialized(std::size_t(text.length) + length, false, data);
    CopyText(data, false, 0, text, 0, text.length);
    CopyText(data, false, text.length, {copied.data(), length, false}, 0, length);
    Assign(self, implPtr, implCopy, std::move(result), __func__);
}

void APS5_VABI _ZN3WTF6String6appendEPKhj(String* self, const unsigned char* characters, unsigned length) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (!implPtr) {
        if (characters) {
            if (length > MaxInternalLength(true)) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
            std::vector<unsigned char> copied;
            AppendGuestElements(copied, characters, length, __func__);
            StringImpl* created = CreateCopy({copied.data(), length, true}).Release();
            WriteGuestValue(&self->impl, created, __func__);
        }
        return;
    }
    if (!length) return;
    RequireCharacters(characters, __func__);
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    if (length > MaxLength - implCopy.length) throw std::length_error("WTF::String::append: result length above the maximum");
    if (std::size_t(implCopy.length) + length > MaxInternalLength(Is8Bit(implCopy))) throw std::length_error("WTF::StringImpl: length above the maximum internal length");
    std::vector<unsigned char> copied;
    AppendGuestElements(copied, characters, length, __func__);
    AppendText(self, implPtr, implCopy, {copied.data(), length, true}, __func__);
}

void APS5_VABI _ZN3WTF6String6appendERKS0_(String* self, const String* string) {
    StringImpl* const targetImplPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    StringImpl* const otherImplPtr = ReadStringImplPointer(string, __func__);
    if (!targetImplPtr) {
        StringImpl* nextImpl = otherImplPtr ? RefChecked(otherImplPtr, __func__) : nullptr;
        WriteGuestValue(&self->impl, nextImpl, __func__);
        return;
    }
    if (!otherImplPtr) return;
    const StringImpl otherCopy = ReadStringImpl(otherImplPtr, __func__);
    if (!otherCopy.length) return;
    const StringImpl targetCopy = ReadStringImpl(targetImplPtr, __func__);
    const OwnedText otherText = CopyImplText(otherCopy, __func__);
    AppendText(self, targetImplPtr, targetCopy, otherText.View(), __func__);
}

void APS5_VABI _ZN3WTF6String6appendEh(String* self, unsigned char character) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (!implPtr) {
        StringImpl* created = CreateCopy({&character, 1, true}).Release();
        WriteGuestValue(&self->impl, created, __func__);
        return;
    }
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    if (implCopy.length >= MaxLength) throw std::length_error("WTF::String::append: result length above the maximum");
    AppendText(self, implPtr, implCopy, {&character, 1, true}, __func__);
}

void APS5_VABI _ZN3WTF6String6insertERKS0_j(String* self, const String* string, unsigned position) {
    StringImpl* const targetImplPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    StringImpl* const otherImplPtr = ReadStringImplPointer(string, __func__);
    StringImpl otherCopy{};
    if (otherImplPtr) otherCopy = ReadStringImpl(otherImplPtr, __func__);
    const unsigned lengthToInsert = otherImplPtr ? otherCopy.length : 0;
    if (!lengthToInsert) {
        if (otherImplPtr && !targetImplPtr) {
            StringImpl* nextImpl = RefChecked(otherImplPtr, __func__);
            WriteGuestValue(&self->impl, nextImpl, __func__);
        }
        return;
    }
    StringImpl targetCopy{};
    if (targetImplPtr) targetCopy = ReadStringImpl(targetImplPtr, __func__);
    const unsigned length = targetImplPtr ? targetCopy.length : 0;
    if (position >= length) {
        _ZN3WTF6String6appendERKS0_(self, string);
        return;
    }
    if (lengthToInsert > MaxLength - length) throw std::length_error("WTF::String::insert: result length above the maximum");
    const OwnedText ownedText = CopyImplText(targetCopy, __func__);
    const OwnedText ownedInserted = CopyImplText(otherCopy, __func__);
    const Text text = ownedText.View();
    const Text inserted = ownedInserted.View();
    const bool is8Bit = text.is8Bit && inserted.is8Bit;
    void* data;
    String result = CreateUninitialized(std::size_t(length) + lengthToInsert, is8Bit, data);
    CopyText(data, is8Bit, 0, text, 0, position);
    CopyText(data, is8Bit, position, inserted, 0, lengthToInsert);
    CopyText(data, is8Bit, std::size_t(position) + lengthToInsert, text, position, length - position);
    Assign(self, targetImplPtr, targetCopy, std::move(result), __func__);
}

void APS5_VABI _ZN3WTF6String6removeEjj(String* self, unsigned position, unsigned lengthToRemove) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (!lengthToRemove) return;
    if (!implPtr) return;
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    const unsigned length = implCopy.length;
    if (position >= length) return;
    lengthToRemove = std::min(lengthToRemove, length - position);
    const OwnedText owned = CopyImplText(implCopy, __func__);
    const Text text = owned.View();
    void* data;
    String result = CreateUninitialized(length - lengthToRemove, text.is8Bit, data);
    CopyText(data, text.is8Bit, 0, text, 0, position);
    CopyText(data, text.is8Bit, position, text, position + lengthToRemove, length - lengthToRemove - position);
    Assign(self, implPtr, implCopy, std::move(result), __func__);
}

void APS5_VABI _ZN3WTF6String8truncateEj(String* self, unsigned length) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    RequireWritableSlot(self, __func__);
    if (implPtr) {
        const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
        Assign(self, implPtr, implCopy, Substring(implPtr, implCopy, 0, length, __func__), __func__);
    }
}

String APS5_VABI _ZNK3WTF6String9substringEjj(const String* self, unsigned position, unsigned length) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    if (!implPtr) return String();
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    return Substring(implPtr, implCopy, position, length, __func__);
}

String APS5_VABI _ZNK3WTF6String15stripWhiteSpaceEv(const String* self) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    if (!implPtr) return String();
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    return StripMatched(implPtr, implCopy, IsSpaceOrNewline, __func__);
}

String APS5_VABI _ZNK3WTF6String18simplifyWhiteSpaceEv(const String* self) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    if (!implPtr) return String();
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    return SimplifyMatched(implPtr, implCopy, IsSpaceOrNewline, __func__);
}

String APS5_VABI _ZNK3WTF6String33stripLeadingAndTrailingCharactersEPFbDsE(const String* self, CodeUnitMatchFunction predicate) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    if (!implPtr) return String();
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    if (implCopy.length) RequireCharacters(predicate, __func__);
    return StripMatched(implPtr, implCopy, predicate, __func__);
}

StringVector APS5_VABI _ZNK3WTF6String5splitERKS0_(const String* self, const String* separator) {
    return Split<false>(self, separator, __func__);
}

StringVector APS5_VABI _ZNK3WTF6String25splitAllowingEmptyEntriesERKS0_(const String* self, const String* separator) {
    return Split<true>(self, separator, __func__);
}

unsigned APS5_VABI _ZNK3WTF6String12toUIntStrictEPbi(const String* self, bool* ok, int base) {
    StringImpl* const implPtr = ReadStringImplPointer(self, __func__);
    if (!implPtr) {
        if (ok) WriteGuestValue(ok, false, __func__);
        return 0;
    }
    const StringImpl implCopy = ReadStringImpl(implPtr, __func__);
    const OwnedText owned = CopyImplText(implCopy, __func__);
    return ToUIntStrict(owned.View(), ok, base, __func__);
}

const String& APS5_VABI _ZN3WTF10nullStringEv() {
    static String* const value = new String();
    return *value;
}

const String& APS5_VABI _ZN3WTF11emptyStringEv() {
    static String* const value = new String(Ref(EmptyImpl()));
    return *value;
}

void RegisterStringDestroy_nid_no_patch(StringDestroyFunction destroy) {
    registeredStringDestroy.store(destroy, std::memory_order_release);
}

}
