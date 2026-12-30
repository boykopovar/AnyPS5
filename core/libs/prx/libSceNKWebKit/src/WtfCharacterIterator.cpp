/*
 * Copyright (C) 2008, 2014 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/unicode/icu/CollatorICU.cpp#L148-L243

#include "prx/libSceNKWebKit/include/WtfCharacterIteratorExports.hpp"
#include "prx/libSceIcu/Iterator.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

static_assert(sizeof(NKWebKit::WtfAbi::StringView) == 16);
static_assert(offsetof(NKWebKit::WtfAbi::StringView, is8Bit) == 12);

template<typename T>
T Read(const void* address) {
    T value;
    if (!GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) throw std::invalid_argument("unreadable WTF character iterator or text");
    return value;
}

std::int32_t StoreIndex(UCharIterator* iterator, std::int32_t index) {
    const auto address = reinterpret_cast<std::uintptr_t>(iterator);
    if (!iterator || address > UINTPTR_MAX - offsetof(UCharIterator, index) ||
        !GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address + offsetof(UCharIterator, index)), &index, sizeof(index)))
        throw std::invalid_argument("unwritable WTF character iterator index");
    return index;
}

std::int32_t APS5_VABI Latin1Index_nid_no_patch(UCharIterator* iterator, UCharIteratorOrigin origin) {
    const auto state = Read<UCharIterator>(iterator);
    switch (origin) {
    case UITER_ZERO: return 0;
    case UITER_START: return state.start;
    case UITER_CURRENT: return state.index;
    case UITER_LIMIT: return state.limit;
    case UITER_LENGTH: return state.length;
    default: return -1;
    }
}

std::int32_t APS5_VABI Latin1Move_nid_no_patch(UCharIterator* iterator, std::int32_t delta, UCharIteratorOrigin origin) {
    const std::int64_t position = Latin1Index_nid_no_patch(iterator, origin);
    return StoreIndex(iterator, static_cast<std::int32_t>(position + delta));
}

std::int8_t APS5_VABI Latin1HasNext_nid_no_patch(UCharIterator* iterator) {
    const auto state = Read<UCharIterator>(iterator);
    return state.index < state.limit;
}

std::int8_t APS5_VABI Latin1HasPrevious_nid_no_patch(UCharIterator* iterator) {
    const auto state = Read<UCharIterator>(iterator);
    return state.index > state.start;
}

std::int32_t Character(const UCharIterator& state, std::int32_t index) {
    if (index < state.start || index >= state.limit || index < 0 || index >= state.length) return -1;
    const auto address = reinterpret_cast<std::uintptr_t>(state.context);
    const auto offset = static_cast<std::uintptr_t>(index);
    if (!state.context || address > UINTPTR_MAX - offset) throw std::invalid_argument("invalid WTF Latin-1 character address");
    return Read<std::uint8_t>(reinterpret_cast<const void*>(address + offset));
}

std::int32_t APS5_VABI Latin1Current_nid_no_patch(UCharIterator* iterator) {
    const auto state = Read<UCharIterator>(iterator);
    return Character(state, state.index);
}

std::int32_t APS5_VABI Latin1Next_nid_no_patch(UCharIterator* iterator) {
    const auto state = Read<UCharIterator>(iterator);
    const auto value = Character(state, state.index);
    if (value >= 0) StoreIndex(iterator, state.index + 1);
    return value;
}

std::int32_t APS5_VABI Latin1Previous_nid_no_patch(UCharIterator* iterator) {
    const auto state = Read<UCharIterator>(iterator);
    if (state.index <= state.start) return -1;
    const auto value = Character(state, state.index - 1);
    if (value >= 0) StoreIndex(iterator, state.index - 1);
    return value;
}

std::uint32_t APS5_VABI Latin1State_nid_no_patch(const UCharIterator* iterator) {
    return static_cast<std::uint32_t>(Read<UCharIterator>(iterator).index);
}

void APS5_VABI Latin1SetState_nid_no_patch(UCharIterator* iterator, std::uint32_t state, std::int32_t*) {
    StoreIndex(iterator, static_cast<std::int32_t>(state));
}

}  // namespace

extern "C" UCharIterator APS5_VABI _ZN3WTF14createIteratorENS_10StringViewE(NKWebKit::WtfAbi::StringView string) {
    if (string.length > INT32_MAX) throw std::length_error("WTF character iterator exceeds the ICU length range");
    UCharIterator result{};
    const auto length = static_cast<std::int32_t>(string.length);
    if (!string.is8Bit) {
        uiter_setString_nid_postfix(&result, static_cast<const char16_t*>(string.data), length);
        return result;
    }
    result.context = string.data;
    result.length = length;
    result.limit = length;
    result.getIndex = Latin1Index_nid_no_patch;
    result.move = Latin1Move_nid_no_patch;
    result.hasNext = Latin1HasNext_nid_no_patch;
    result.hasPrevious = Latin1HasPrevious_nid_no_patch;
    result.current = Latin1Current_nid_no_patch;
    result.next = Latin1Next_nid_no_patch;
    result.previous = Latin1Previous_nid_no_patch;
    result.getState = Latin1State_nid_no_patch;
    result.setState = Latin1SetState_nid_no_patch;
    return result;
}
