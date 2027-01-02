/*
 * Copyright (C) 2009 Google Inc. All rights reserved.
 * Copyright (C) 2022 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/HttpHeaderMapExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

using namespace NKWebKit::HttpAbi;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

HTTPHeaderMap& Map(HTTPHeaderMap* self, const char* caller) {
    if (!self) throw std::invalid_argument("null HTTPHeaderMap");
    RequireWritable(self, sizeof(*self), caller);
    return *self;
}

const HTTPHeaderMap& Map(const HTTPHeaderMap* self, const char* caller) {
    if (!self) throw std::invalid_argument("null HTTPHeaderMap");
    RequireReadable(self, sizeof(*self), caller);
    return *self;
}

String CopyRetainedString(const String& source, const char* caller) {
    auto* const impl = ReadGuest(&source.impl, caller);
    if (!impl) return String();
    static_cast<void>(ReadGuest(&impl->refCount, caller));
    String ref;
    ref.impl = impl;
    String copy(ref);
    ref.impl = nullptr;
    return copy;
}

std::uint16_t Character(const String& value, unsigned index, const char* caller) {
    const auto* const impl = ReadGuest(&value.impl, caller);
    const void* const data = ReadGuest(&impl->data, caller);
    if (!data) throw std::invalid_argument("null header string storage");
    if (ReadGuest(&impl->hashAndFlags, caller) & 4)
        return ReadGuest(static_cast<const unsigned char*>(data) + index, caller);
    return ReadGuest(static_cast<const char16_t*>(data) + index, caller);
}

unsigned Length(const String& value, const char* caller) {
    const auto* const impl = ReadGuest(&value.impl, caller);
    return impl ? ReadGuest(&impl->length, caller) : 0;
}

std::uint16_t Fold(std::uint16_t value) {
    return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

bool Equal(const String& a, const String& b, const char* caller) {
    const auto* const aImpl = ReadGuest(&a.impl, caller);
    const auto* const bImpl = ReadGuest(&b.impl, caller);
    if (aImpl == bImpl) return true;
    if (!aImpl || !bImpl) return false;
    const auto length = ReadGuest(&aImpl->length, caller);
    if (length != ReadGuest(&bImpl->length, caller)) return false;
    for (unsigned i = 0; i < length; ++i)
        if (Fold(Character(a, i, caller)) != Fold(Character(b, i, caller))) return false;
    return true;
}

std::optional<ProgramHeaderName> FindName(const String& name, const char* caller) {
    const auto length = Length(name, caller);
    for (unsigned index = 0; index < headerNames.size(); ++index) {
        const std::string_view candidate(headerNames[index]);
        if (candidate.size() != length) continue;
        unsigned i = 0;
        for (; i < length; ++i)
            if (Fold(Character(name, i, caller)) != Fold(static_cast<unsigned char>(candidate[i]))) break;
        if (i != length) continue;
        const ProgramHeaderName known = static_cast<HTTPHeaderName>(index);
        return known.Name() ? std::optional(known) : std::nullopt;
    }
    return std::nullopt;
}

template<class TEntry>
void Validate(const HeaderVector<TEntry>& vector, const char* caller) {
    const auto size = ReadGuest(&vector.size, caller);
    const auto capacity = ReadGuest(&vector.capacity, caller);
    auto* const buffer = ReadGuest(&vector.buffer, caller);
    if (size > capacity) throw std::invalid_argument("invalid header vector size");
    if (size && !buffer) throw std::invalid_argument("null header vector storage");
    if (size) RequireReadable(buffer, std::size_t{size} * sizeof(TEntry), caller);
}

template<class TEntry, class TMatch>
unsigned Find(const HeaderVector<TEntry>& vector, const char* caller, TMatch match) {
    Validate(vector, caller);
    const auto size = ReadGuest(&vector.size, caller);
    auto* const buffer = ReadGuest(&vector.buffer, caller);
    for (unsigned i = 0; i < size; ++i)
        if (match(buffer[i])) return i;
    return size;
}

template<class TEntry>
void Append(HeaderVector<TEntry>& vector, TEntry entry, unsigned minimum, const char* caller) {
    Validate(vector, caller);
    const auto size = ReadGuest(&vector.size, caller);
    const auto capacity = ReadGuest(&vector.capacity, caller);
    auto* buffer = ReadGuest(&vector.buffer, caller);
    constexpr auto maxCapacity = std::numeric_limits<unsigned>::max() / sizeof(TEntry);
    if (size >= maxCapacity) throw std::length_error("header vector size overflow");
    if (size == capacity) {
        const std::uint64_t grown = std::uint64_t(capacity) + capacity / 4 + 1;
        const auto newCapacity = std::max({grown, std::uint64_t(minimum), std::uint64_t(size) + 1});
        if (newCapacity > maxCapacity) throw std::length_error("header vector capacity overflow");
        auto* newBuffer = static_cast<TEntry*>(_ZN3WTF10fastMallocEm(newCapacity * sizeof(TEntry)));
        for (unsigned i = 0; i < size; ++i) {
            RequireWritable(buffer + i, sizeof(TEntry), caller);
            std::construct_at(newBuffer + i, std::move(buffer[i]));
            std::destroy_at(buffer + i);
        }
        _ZN3WTF8fastFreeEPv(buffer);
        buffer = newBuffer;
        WriteGuest(&vector.buffer, buffer, caller);
        WriteGuest(&vector.capacity, static_cast<unsigned>(newCapacity), caller);
    }
    if (!buffer) throw std::invalid_argument("null header vector storage");
    RequireWritable(buffer + size, sizeof(TEntry), caller);
    std::construct_at(buffer + size, std::move(entry));
    WriteGuest(&vector.size, size + 1, caller);
}

template<class TEntry>
void DestroyCopy(HeaderVector<TEntry>& vector) {
    for (unsigned i = 0; i < vector.size; ++i) std::destroy_at(vector.buffer + i);
    _ZN3WTF8fastFreeEPv(vector.buffer);
}

void Replace(String& destination, const String& source, const char* caller) {
    String retained = CopyRetainedString(source, caller);
    auto* const oldImpl = ReadGuest(&destination.impl, caller);
    WriteGuest(&destination.impl, retained.impl, caller);
    retained.impl = oldImpl;
}

String Join(const String& first, const String& second, const char* caller) {
    constexpr std::string_view separator = ", ";
    const unsigned firstLength = Length(first, caller);
    const unsigned secondLength = Length(second, caller);
    const std::uint64_t length = std::uint64_t(firstLength) + separator.size() + secondLength;
    if (length > std::numeric_limits<unsigned>::max()) throw std::length_error("header value overflow");
    const auto* const firstImpl = ReadGuest(&first.impl, caller);
    const auto* const secondImpl = ReadGuest(&second.impl, caller);
    const bool is8Bit = (!firstImpl || (ReadGuest(&firstImpl->hashAndFlags, caller) & 4)) && (!secondImpl || (ReadGuest(&secondImpl->hashAndFlags, caller) & 4));
    if (is8Bit) {
        unsigned char* data;
        auto result = _ZN3WTF10StringImpl19createUninitializedEjRPh(static_cast<unsigned>(length), data);
        unsigned position = 0;
        for (unsigned i = 0; i < firstLength; ++i) data[position++] = Character(first, i, caller);
        for (auto character : separator) data[position++] = character;
        for (unsigned i = 0; i < secondLength; ++i) data[position++] = Character(second, i, caller);
        return result;
    }
    char16_t* data;
    auto result = _ZN3WTF10StringImpl19createUninitializedEjRPDs(static_cast<unsigned>(length), data);
    unsigned position = 0;
    for (unsigned i = 0; i < firstLength; ++i) data[position++] = Character(first, i, caller);
    for (auto character : separator) data[position++] = character;
    for (unsigned i = 0; i < secondLength; ++i) data[position++] = Character(second, i, caller);
    return result;
}

void Update(HTTPHeaderMap& map, const String& name, const String& value, bool add, bool append, const char* caller) {
    if (const auto known = FindName(name, caller)) {
        if (append)
            Append(map.common, CommonHeader { *known, CopyRetainedString(value, caller) }, 6, caller);
        else
            UpdateCommonHeader_nid_no_patch(map, *known, value, add);
        return;
    }
    auto& vector = map.uncommon;
    const auto size = ReadGuest(&vector.size, caller);
    const auto index = append ? size : Find(vector, caller, [&](const auto& entry) { return Equal(entry.key, name, caller); });
    if (index == size) Append(vector, UncommonHeader { CopyRetainedString(name, caller), CopyRetainedString(value, caller) }, 0, caller);
    else {
        auto* const buffer = ReadGuest(&vector.buffer, caller);
        if (add) Replace(buffer[index].value, Join(buffer[index].value, value, caller), caller);
        else Replace(buffer[index].value, value, caller);
    }
}

template<class TEntry, class TMatch>
bool Remove(HeaderVector<TEntry>& vector, const char* caller, TMatch match) {
    const auto index = Find(vector, caller, match);
    const auto size = ReadGuest(&vector.size, caller);
    if (index == size) return false;
    auto* const buffer = ReadGuest(&vector.buffer, caller);
    RequireWritable(buffer + index, std::size_t{size - index} * sizeof(TEntry), caller);
    std::destroy_at(buffer + index);
    for (unsigned i = index + 1; i < size; ++i) {
        std::construct_at(buffer + i - 1, std::move(buffer[i]));
        std::destroy_at(buffer + i);
    }
    WriteGuest(&vector.size, size - 1, caller);
    return true;
}

}

std::optional<ProgramHeaderName> NKWebKit::HttpAbi::FindHeaderName_nid_no_patch(const String& name) {
    return FindName(name, __func__);
}

void NKWebKit::HttpAbi::UpdateCommonHeader_nid_no_patch(HTTPHeaderMap& map, ProgramHeaderName name, const String& value, bool add) {
    const char* const caller = __func__;
    if (!name.Name()) throw std::out_of_range("invalid HTTPHeaderName");
    auto& vector = map.common;
    const auto size = ReadGuest(&vector.size, caller);
    const auto index = Find(vector, caller, [&](const auto& entry) { return ReadGuest(&entry.key, caller) == name; });
    if (index == size) Append(vector, CommonHeader { name, CopyRetainedString(value, caller) }, 6, caller);
    else {
        auto* const buffer = ReadGuest(&vector.buffer, caller);
        if (add) Replace(buffer[index].value, Join(buffer[index].value, value, caller), caller);
        else Replace(buffer[index].value, value, caller);
    }
}

extern "C" {

void APS5_VABI _ZN7WebCore13HTTPHeaderMapC1Ev(NKWebKit::HttpAbi::HTTPHeaderMap* self) {
    std::construct_at(&Map(self, __func__), NKWebKit::HttpAbi::HTTPHeaderMap {});
}

void APS5_VABI _ZN7WebCore13HTTPHeaderMapC2Ev(NKWebKit::HttpAbi::HTTPHeaderMap* self) {
    std::construct_at(&Map(self, __func__), NKWebKit::HttpAbi::HTTPHeaderMap {});
}

NKWebKit::HttpAbi::HTTPHeaderMap APS5_VABI _ZNK7WebCore13HTTPHeaderMap12isolatedCopyEv(const NKWebKit::HttpAbi::HTTPHeaderMap* self) {
    const char* const caller = __func__;
    const auto& source = Map(self, caller);
    Validate(source.common, caller);
    Validate(source.uncommon, caller);
    const auto commonSize = ReadGuest(&source.common.size, caller);
    const auto* const commonBuffer = ReadGuest(&source.common.buffer, caller);
    const auto uncommonSize = ReadGuest(&source.uncommon.size, caller);
    const auto* const uncommonBuffer = ReadGuest(&source.uncommon.buffer, caller);
    HTTPHeaderMap copy {};
    try {
        for (unsigned i = 0; i < commonSize; ++i) {
            const auto& entry = commonBuffer[i];
            Append(copy.common, CommonHeader { ReadGuest(&entry.key, caller), _ZNKR3WTF6String12isolatedCopyEv(&entry.value) }, commonSize, caller);
        }
        for (unsigned i = 0; i < uncommonSize; ++i) {
            const auto& entry = uncommonBuffer[i];
            Append(copy.uncommon, UncommonHeader { _ZNKR3WTF6String12isolatedCopyEv(&entry.key), _ZNKR3WTF6String12isolatedCopyEv(&entry.value) }, uncommonSize, caller);
        }
    } catch (...) {
        DestroyCopy(copy.common);
        DestroyCopy(copy.uncommon);
        throw;
    }
    return copy;
}

void APS5_VABI _ZN7WebCore13HTTPHeaderMap3addERKN3WTF6StringES4_(NKWebKit::HttpAbi::HTTPHeaderMap* self, const NKWebKit::WtfAbi::String& name, const NKWebKit::WtfAbi::String& value) {
    const char* const caller = __func__;
    Update(Map(self, caller), name, value, true, false, caller);
}

void APS5_VABI _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(NKWebKit::HttpAbi::HTTPHeaderMap* self, const NKWebKit::WtfAbi::String& name, const NKWebKit::WtfAbi::String& value) {
    const char* const caller = __func__;
    Update(Map(self, caller), name, value, false, false, caller);
}

void APS5_VABI _ZN7WebCore13HTTPHeaderMap6appendERKN3WTF6StringES4_(NKWebKit::HttpAbi::HTTPHeaderMap* self, const NKWebKit::WtfAbi::String& name, const NKWebKit::WtfAbi::String& value) {
    const char* const caller = __func__;
    Update(Map(self, caller), name, value, false, true, caller);
}

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(const NKWebKit::HttpAbi::HTTPHeaderMap* self, NKWebKit::HttpAbi::ProgramHeaderName name) {
    const char* const caller = __func__;
    const auto& vector = Map(self, caller).common;
    const auto index = Find(vector, caller, [&](const auto& entry) { return ReadGuest(&entry.key, caller) == name; });
    const auto size = ReadGuest(&vector.size, caller);
    if (index == size) return String();
    const auto* const buffer = ReadGuest(&vector.buffer, caller);
    return CopyRetainedString(buffer[index].value, caller);
}

String APS5_VABI _ZNK7WebCore13HTTPHeaderMap3getERKN3WTF6StringE(const HTTPHeaderMap* self, const String& name) {
    if (const auto known = FindName(name, __func__)) return _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(self, *known);
    return _ZNK7WebCore13HTTPHeaderMap17getUncommonHeaderERKN3WTF6StringE(self, name);
}

String APS5_VABI _ZNK7WebCore13HTTPHeaderMap17getUncommonHeaderERKN3WTF6StringE(const HTTPHeaderMap* self, const String& name) {
    const char* const caller = __func__;
    const auto& vector = Map(self, caller).uncommon;
    const auto index = Find(vector, caller, [&](const auto& entry) { return Equal(entry.key, name, caller); });
    const auto size = ReadGuest(&vector.size, caller);
    if (index == size) return String();
    const auto* const buffer = ReadGuest(&vector.buffer, caller);
    return CopyRetainedString(buffer[index].value, caller);
}

bool APS5_VABI _ZNK7WebCore13HTTPHeaderMap8containsENS_14HTTPHeaderNameE(const NKWebKit::HttpAbi::HTTPHeaderMap* self, NKWebKit::HttpAbi::ProgramHeaderName name) {
    const char* const caller = __func__;
    const auto& vector = Map(self, caller).common;
    return Find(vector, caller, [&](const auto& entry) { return ReadGuest(&entry.key, caller) == name; }) != ReadGuest(&vector.size, caller);
}

bool APS5_VABI _ZNK7WebCore13HTTPHeaderMap8containsERKN3WTF6StringE(const NKWebKit::HttpAbi::HTTPHeaderMap* self, const NKWebKit::WtfAbi::String& name) {
    const char* const caller = __func__;
    const auto& map = Map(self, caller);
    if (const auto known = FindName(name, caller)) return _ZNK7WebCore13HTTPHeaderMap8containsENS_14HTTPHeaderNameE(self, *known);
    const auto& vector = map.uncommon;
    return Find(vector, caller, [&](const auto& entry) { return Equal(entry.key, name, caller); }) != ReadGuest(&vector.size, caller);
}

bool APS5_VABI _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(NKWebKit::HttpAbi::HTTPHeaderMap* self, NKWebKit::HttpAbi::ProgramHeaderName name) {
    const char* const caller = __func__;
    return Remove(Map(self, caller).common, caller, [&](const auto& entry) { return ReadGuest(&entry.key, caller) == name; });
}

bool APS5_VABI _ZN7WebCore13HTTPHeaderMap6removeERKN3WTF6StringE(NKWebKit::HttpAbi::HTTPHeaderMap* self, const NKWebKit::WtfAbi::String& name) {
    const char* const caller = __func__;
    auto& map = Map(self, caller);
    if (const auto known = FindName(name, caller)) return _ZN7WebCore13HTTPHeaderMap6removeENS_14HTTPHeaderNameE(self, *known);
    return Remove(map.uncommon, caller, [&](const auto& entry) { return Equal(entry.key, name, caller); });
}

NKWebKit::WtfAbi::StringView APS5_VABI _ZN7WebCore20httpHeaderNameStringENS_14HTTPHeaderNameE(NKWebKit::HttpAbi::ProgramHeaderName name) {
    const auto known = name.Name();
    if (!known) throw std::out_of_range("invalid HTTPHeaderName");
    const std::string_view text(headerNames[static_cast<std::size_t>(*known)]);
    return { text.data(), static_cast<unsigned>(text.size()), true };
}

}
