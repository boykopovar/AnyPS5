/*
 * Copyright (C) 2009-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Google Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text: StringBuilder.cpp, StringBuilder.h and StringBuilderInternals.h; appendNumber(float) and resize from Source/WTF/wtf/text/StringBuilder.cpp (WebKit c55364d53f97)

#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/WtfStringBuilderLayout.hpp"
#include "prx/libSceJsc/src/WtfStringBuilderProgram.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

#include "WtfStringBuilderScope.hpp"

namespace {

using NKWebKit::WtfAbi::HasOverflowed;
using NKWebKit::WtfAbi::Is8Bit;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringBuilderScope;
using NKWebKit::WtfAbi::StringImpl;

constexpr unsigned MaxCapacity = 0x7FFFFFFF;

StringBuilder& Checked(StringBuilder* builder) {
    if (!builder) throw std::invalid_argument("null WTF::StringBuilder");
    return *builder;
}

bool HasOneRef(const StringImpl* impl) {
    return (impl->refCount & ~1U) == 2;
}

unsigned SaturatedSum(unsigned a, unsigned b) {
    return a > std::numeric_limits<unsigned>::max() - b ? std::numeric_limits<unsigned>::max() : a + b;
}

unsigned Capacity(const StringBuilder& builder) {
    if (builder.buffer) return builder.buffer->length;
    if (HasOverflowed(builder)) throw std::length_error("WTF::StringBuilder overflowed");
    return builder.length;
}

unsigned ExpandedCapacity(unsigned capacity, unsigned requiredCapacity) {
    constexpr unsigned minimumCapacity = 16;
    return std::max(requiredCapacity, std::max(minimumCapacity, std::min(capacity * 2, MaxCapacity)));
}

template<typename CharacterType> const CharacterType* Characters(const StringBuilder& builder) {
    if (!builder.length) return nullptr;
    const auto* impl = builder.string.impl ? builder.string.impl : builder.buffer;
    if (!impl) throw std::logic_error("WTF::StringBuilder has contents but no string or buffer");
    return static_cast<const CharacterType*>(impl->data);
}

template<typename CharacterType> CharacterType* BufferCharacters(StringBuilder& builder) {
    return static_cast<CharacterType*>(const_cast<void*>(builder.buffer->data));
}

template<typename AllocationCharacterType, typename CurrentCharacterType>
void AllocateBuffer(StringBuilder& builder, const CurrentCharacterType* currentCharacters, unsigned requiredCapacity) {
    void* bufferCharacters;
    auto* buffer = NKWebKit::WtfAbi::TryCreateUninitialized(requiredCapacity, sizeof(AllocationCharacterType) == 1, bufferCharacters);
    if (!buffer) return NKWebKit::WtfAbi::DidOverflow(builder);
    if (builder.length) std::copy(currentCharacters, currentCharacters + builder.length, static_cast<AllocationCharacterType*>(bufferCharacters));
    NKWebKit::WtfAbi::Release(std::exchange(builder.buffer, buffer));
    builder.string = String();
}

template<typename CharacterType> StringImpl* TryReallocate(StringImpl* original, unsigned length) {
    void* characters;
    auto* buffer = NKWebKit::WtfAbi::TryCreateUninitialized(length, sizeof(CharacterType) == 1, characters);
    if (buffer && length) std::memcpy(characters, original->data, std::size_t(std::min(original->length, length)) * sizeof(CharacterType));
    NKWebKit::WtfAbi::Release(original);
    return buffer;
}

template<typename CharacterType> void ReallocateBuffer(StringBuilder& builder, unsigned requiredCapacity) {
    if (builder.buffer) {
        builder.string = String();
        if (HasOneRef(builder.buffer)) {
            builder.buffer = TryReallocate<CharacterType>(std::exchange(builder.buffer, nullptr), requiredCapacity);
            if (!builder.buffer) NKWebKit::WtfAbi::DidOverflow(builder);
            return;
        }
    }
    AllocateBuffer<CharacterType>(builder, Characters<CharacterType>(builder), requiredCapacity);
}

void ReallocateBuffer(StringBuilder& builder, unsigned requiredCapacity) {
    if (Is8Bit(builder)) ReallocateBuffer<unsigned char>(builder, requiredCapacity);
    else ReallocateBuffer<char16_t>(builder, requiredCapacity);
}

template<typename CharacterType> CharacterType* ExtendBufferForAppending(StringBuilder& builder, unsigned requiredLength) {
    if (builder.buffer && requiredLength <= builder.buffer->length) {
        builder.string = String();
        return BufferCharacters<CharacterType>(builder) + std::exchange(builder.length, requiredLength);
    }
    if (!requiredLength) return nullptr;
    ReallocateBuffer(builder, ExpandedCapacity(Capacity(builder), requiredLength));
    if (HasOverflowed(builder)) return nullptr;
    return BufferCharacters<CharacterType>(builder) + std::exchange(builder.length, requiredLength);
}

char16_t* ExtendBufferForAppendingWithUpconvert(StringBuilder& builder, unsigned requiredLength) {
    if (!Is8Bit(builder)) return ExtendBufferForAppending<char16_t>(builder, requiredLength);
    AllocateBuffer<char16_t>(builder, Characters<unsigned char>(builder), ExpandedCapacity(Capacity(builder), requiredLength));
    if (HasOverflowed(builder)) return nullptr;
    return BufferCharacters<char16_t>(builder) + std::exchange(builder.length, requiredLength);
}

void ReifyString(const StringBuilder& builder) {
    if (HasOverflowed(builder)) throw std::length_error("WTF::StringBuilder overflowed");
    if (builder.string.impl) return;
    if (!builder.length) {
        builder.string = String(NKWebKit::WtfAbi::EmptyStringImpl());
        return;
    }
    if (!builder.buffer) throw std::logic_error("WTF::StringBuilder has contents but no buffer");
    builder.buffer->refCount += 2;
    String buffer(builder.buffer);
    builder.string = builder.length == builder.buffer->length ? buffer : NKWebKit::WtfAbi::SubstringSharingImpl(buffer, 0, builder.length);
}

bool ShouldShrinkToFit(const StringBuilder& builder) {
    return !HasOverflowed(builder) && builder.buffer && builder.buffer->length > builder.length + (builder.length >> 2);
}

void ShrinkToFit(StringBuilder& builder) {
    if (!ShouldShrinkToFit(builder)) return;
    ReallocateBuffer(builder, builder.length);
    builder.string = String(std::exchange(builder.buffer, nullptr));
}

void AppendCharacters(StringBuilder& builder, const unsigned char* characters, unsigned length) {
    if (!length || HasOverflowed(builder)) return;
    if (!characters) throw std::invalid_argument("null WTF::StringBuilder characters");
    const unsigned requiredLength = SaturatedSum(builder.length, length);
    if (Is8Bit(builder)) {
        if (auto* destination = ExtendBufferForAppending<unsigned char>(builder, requiredLength)) std::memcpy(destination, characters, length);
    } else {
        if (auto* destination = ExtendBufferForAppending<char16_t>(builder, requiredLength)) std::copy(characters, characters + length, destination);
    }
}

void AppendCharacters(StringBuilder& builder, const char16_t* characters, unsigned length) {
    if (!length || HasOverflowed(builder)) return;
    if (!characters) throw std::invalid_argument("null WTF::StringBuilder characters");
    if (length == 1 && characters[0] <= 0xFF && Is8Bit(builder)) {
        NKWebKit::WtfAbi::AppendCharacter(builder, static_cast<unsigned char>(characters[0]));
        return;
    }
    if (auto* destination = ExtendBufferForAppendingWithUpconvert(builder, SaturatedSum(builder.length, length)))
        std::memcpy(destination, characters, static_cast<std::size_t>(length) * sizeof(char16_t));
}

}  // namespace

namespace NKWebKit::WtfAbi {

bool IsLegacy(const StringBuilder& builder) {
    const auto* object = reinterpret_cast<const unsigned char*>(&builder);
    const auto* string = builder.string.impl;
    std::uint64_t word;
    std::memcpy(&word, object + Jsc::WtfAbi::StringBuilderWordOffset, sizeof(word));
    const auto layout = Jsc::WtfAbi::GetStringBuilderLayout(string, builder.buffer, word);
    if (layout != Jsc::WtfAbi::StringBuilderLayout::DependsOnTail) return layout == Jsc::WtfAbi::StringBuilderLayout::Legacy;
    const auto program = Jsc::WtfAbi::GetStringBuilderProgram();
    if (program == Jsc::WtfAbi::StringBuilderProgram::Current) return false;
    Jsc::WtfAbi::LegacyStringBuilderTail tail;
    if (!GuestPtr<const Jsc::WtfAbi::LegacyStringBuilderTail>(object + Jsc::WtfAbi::LegacyStringBuilderTailOffset).CopyIn(tail)) return false;
    return Jsc::WtfAbi::IsLegacyStringBuilderTail(string, tail, program == Jsc::WtfAbi::StringBuilderProgram::Legacy);
}

bool HasOverflowed(const StringBuilder& builder) {
    return builder.length > MaxCapacity;
}

bool Is8Bit(const StringBuilder& builder) {
    const auto* impl = builder.buffer ? builder.buffer : builder.string.impl;
    return !impl || (impl->hashAndFlags & 4);
}

void DidOverflow(StringBuilder& builder) {
    builder.length = std::numeric_limits<unsigned>::max();
    if (builder.shouldCrashOnOverflow) throw std::length_error("WTF::StringBuilder overflowed");
}

void AllocateBufferUpConvert(StringBuilder& builder, unsigned requiredCapacity) {
    AllocateBuffer<char16_t>(builder, Characters<unsigned char>(builder), requiredCapacity);
}

void AppendCharacter(StringBuilder& builder, unsigned char character) {
    if (builder.buffer && builder.length < builder.buffer->length && !builder.string.impl) {
        if (builder.buffer->hashAndFlags & 4) BufferCharacters<unsigned char>(builder)[builder.length++] = character;
        else BufferCharacters<char16_t>(builder)[builder.length++] = character;
        return;
    }
    AppendCharacters(builder, &character, 1);
}

void AppendString(StringBuilder& builder, const StringImpl* string) {
    if (!builder.length && !builder.buffer) {
        if (string) const_cast<StringImpl*>(string)->refCount += 2;
        builder.string = String(const_cast<StringImpl*>(string));
        builder.length = string ? string->length : 0;
        return;
    }
    if (!string) return;
    const String ownString = string == builder.string.impl ? builder.string : String();
    if (string->hashAndFlags & 4) AppendCharacters(builder, static_cast<const unsigned char*>(string->data), string->length);
    else AppendCharacters(builder, static_cast<const char16_t*>(string->data), string->length);
}

void AppendCString(StringBuilder& builder, const char* characters) {
    if (characters) AppendCharacters(builder, reinterpret_cast<const unsigned char*>(characters), static_cast<unsigned>(std::strlen(characters)));
}

void AppendAdapted(StringBuilder& builder, const char* characters, unsigned length) {
    const unsigned requiredLength = SaturatedSum(builder.length, length);
    if (Is8Bit(builder)) {
        if (auto* destination = ExtendBufferForAppending<unsigned char>(builder, requiredLength)) std::memcpy(destination, characters, length);
    } else {
        if (auto* destination = ExtendBufferForAppending<char16_t>(builder, requiredLength)) std::copy(characters, characters + length, destination);
    }
}

String ToString(StringBuilder& builder) {
    if (!builder.string.impl) {
        ShrinkToFit(builder);
        ReifyString(builder);
    }
    return builder.string;
}

void ReserveCapacity(StringBuilder& builder, unsigned newCapacity) {
    if (HasOverflowed(builder)) return;
    if (builder.buffer) {
        if (newCapacity > builder.buffer->length) ReallocateBuffer(builder, newCapacity);
        return;
    }
    if (newCapacity <= builder.length) return;
    if (!builder.length || Is8Bit(builder)) AllocateBuffer<unsigned char>(builder, Characters<unsigned char>(builder), newCapacity);
    else AllocateBuffer<char16_t>(builder, Characters<char16_t>(builder), newCapacity);
}

void Resize(StringBuilder& builder, unsigned newSize) {
    if (HasOverflowed(builder)) return;
    if (newSize > builder.length) throw std::invalid_argument("WTF::StringBuilder::resize cannot grow");
    if (newSize == builder.length) return;
    builder.length = newSize;
    if (builder.buffer) {
        builder.string = String();
        if (!HasOneRef(builder.buffer)) {
            if (Is8Bit(builder)) AllocateBuffer<unsigned char>(builder, Characters<unsigned char>(builder), builder.buffer->length);
            else AllocateBuffer<char16_t>(builder, Characters<char16_t>(builder), builder.buffer->length);
        }
        return;
    }
    builder.string = NKWebKit::WtfAbi::SubstringSharingImpl(builder.string, 0, newSize);
}

void Clear(StringBuilder& builder) {
    builder.string = String();
    Release(std::exchange(builder.buffer, nullptr));
    builder.length = 0;
}

}  // namespace NKWebKit::WtfAbi

extern "C" {

void APS5_VABI _ZN3WTF13StringBuilder16appendCharactersEPKDsj(StringBuilder* self, const char16_t* characters, unsigned length) {
    StringBuilderScope scope(Checked(self));
    AppendCharacters(scope.builder, characters, length);
}

void APS5_VABI _ZN3WTF13StringBuilder16appendCharactersEPKhj(StringBuilder* self, const unsigned char* characters, unsigned length) {
    StringBuilderScope scope(Checked(self));
    AppendCharacters(scope.builder, characters, length);
}

void APS5_VABI _ZN3WTF13StringBuilder15reserveCapacityEj(StringBuilder* self, unsigned newCapacity) {
    StringBuilderScope scope(Checked(self));
    NKWebKit::WtfAbi::ReserveCapacity(scope.builder, newCapacity);
}

void APS5_VABI _ZN3WTF13StringBuilder11shrinkToFitEv(StringBuilder* self) {
    StringBuilderScope scope(Checked(self));
    ShrinkToFit(scope.builder);
}

void APS5_VABI _ZNK3WTF13StringBuilder11reifyStringEv(const StringBuilder* self) {
    StringBuilderScope scope(Checked(const_cast<StringBuilder*>(self)));
    ReifyString(scope.builder);
}

void APS5_VABI _ZN3WTF13StringBuilder12appendNumberEf(StringBuilder* self, float number) {
    StringBuilderScope scope(Checked(self));
    auto text = NKWebKit::WtfAbi::NumberToString(number);
    NKWebKit::WtfAbi::AppendCString(scope.builder, text.c_str());
}

}
