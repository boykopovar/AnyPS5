// Derived from https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WTF/wtf/text/StringView.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/text/StringView.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/StringView.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/TextBreakIterator.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/StringView.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/unix/TextBreakIteratorInternalICUUnix.cpp
/*
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2023 Apple Inc. All rights reserved.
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
 */

/*

Copyright (C) 2014-2019 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1.  Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
2.  Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/

/*
 * Copyright (C) 2017 Igalia S.L.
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
 */

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfTextBreakIteratorExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfLatin1TextProvider.hpp"

#include <unicode/ubrk.h>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using namespace NKWebKit::WtfAbi;

constexpr int MessagesLocaleCategory = 6;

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

std::atomic<UBreakIterator*> cachedCharacterBreakIterator{nullptr};

const char* CurrentTextBreakLocale() {
    const char* locale = setlocale_nid_postfix(MessagesLocaleCategory, nullptr);
    return locale ? locale : "en_us";
}

UBreakIterator* OpenIterator(UBreakIteratorType type) {
    UErrorCode status = U_ZERO_ERROR;
    return ubrk_open(type, CurrentTextBreakLocale(), nullptr, 0, &status);
}

bool SetLatin1Text(UBreakIterator* iterator, const StringView& string, const char* caller) {
    if (string.length) RequireReadable(string.data, string.length, caller);
    UText storage = UTEXT_INITIALIZER;
    UErrorCode status = U_ZERO_ERROR;
    UText* text = OpenLatin1Text(&storage, static_cast<const unsigned char*>(string.data), string.length, &status);
    if (U_FAILURE(status)) return false;
    ubrk_setUText(iterator, text, &status);
    utext_close(text);
    return U_SUCCESS(status);
}

UBreakIterator* SetText(UBreakIterator* iterator, const StringView& string, const char* caller) {
    if (string.is8Bit) return SetLatin1Text(iterator, string, caller) ? iterator : nullptr;
    if (string.length) RequireReadable(string.data, static_cast<std::size_t>(string.length) * sizeof(char16_t), caller);
    UErrorCode status = U_ZERO_ERROR;
    ubrk_setText(iterator, static_cast<const char16_t*>(string.data), static_cast<std::int32_t>(string.length), &status);
    return U_FAILURE(status) ? nullptr : iterator;
}

void KeepForReuse(UBreakIterator* iterator) {
    if (UBreakIterator* old = cachedCharacterBreakIterator.exchange(iterator, std::memory_order_acq_rel)) ubrk_close(old);
}

void Construct(NonSharedCharacterBreakIterator& self, const StringView& string, const char* caller) {
    UBreakIterator* iterator = cachedCharacterBreakIterator.exchange(nullptr, std::memory_order_acquire);
    if (!iterator) iterator = OpenIterator(UBRK_CHARACTER);
    UBreakIterator* const set = iterator ? SetText(iterator, string, caller) : nullptr;
    WriteGuest(&self.iterator, set, caller);
    if (iterator && !set) KeepForReuse(iterator);
}

void Destroy(NonSharedCharacterBreakIterator& self, const char* caller) {
    if (UBreakIterator* const iterator = ReadGuest(&self.iterator, caller)) KeepForReuse(iterator);
}

template<typename T>
T& Checked(T* value, const char* caller) {
    if (!value) throw std::invalid_argument("null WTF break iterator");
    if constexpr (std::is_const_v<T>)
        RequireReadable(value, sizeof(*value), caller);
    else
        RequireWritable(value, sizeof(*value), caller);
    return *value;
}

template<typename Operation>
decltype(auto) WithImpl(const GraphemeClusterIterator* iterator, const char* caller, Operation operation) {
    void* impl = ReadGuest(&Checked(iterator, caller).impl, caller);
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610)
        return operation(Checked(static_cast<GraphemeClusterIteratorImpl610*>(impl), caller));
    return operation(Checked(static_cast<GraphemeClusterIteratorImpl*>(impl), caller));
}

const StringView& ViewOf(const GraphemeClusterIteratorImpl610& impl, const char* caller) {
    return Checked(ReadGuest(&impl.string, caller), caller);
}

const StringView& ViewOf(const GraphemeClusterIteratorImpl& impl, const char*) {
    return impl.string;
}

unsigned IndexEnd(const auto& impl, const char* caller) {
    if (!ReadGuest(&impl.iterator.hasValue, caller)) return 0;
    const unsigned index = ReadGuest(&impl.index, caller);
    const StringView view = ReadGuest(&ViewOf(impl, caller), caller);
    if (index == view.length) return index;
    return static_cast<unsigned>(ubrk_following(ReadGuest(&impl.iterator.value.iterator, caller), static_cast<std::int32_t>(index)));
}

void Move(GraphemeClusterIterator* self, GraphemeClusterIterator* other, const char* caller) {
    auto& target = Checked(self, caller);
    auto& source = Checked(other, caller);
    void* const impl = ReadGuest(&source.impl, caller);
    WriteGuest(&target.impl, impl, caller);
    void* const nullImpl = nullptr;
    WriteGuest(&source.impl, nullImpl, caller);
}

void Destroy(GraphemeClusterIterator* self, const char* caller) {
    auto& target = Checked(self, caller);
    GraphemeClusterIterator owned{ReadGuest(&target.impl, caller)};
    void* const nullImpl = nullptr;
    WriteGuest(&target.impl, nullImpl, caller);
    if (!owned.impl) return;
    WithImpl(&owned, caller, [caller](auto& impl) {
        if (ReadGuest(&impl.iterator.hasValue, caller)) Destroy(impl.iterator.value, caller);
    });
    _ZN3WTF8fastFreeEPv(owned.impl);
}

}

extern "C" {

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_(GraphemeClusterIterator* self, GraphemeClusterIterator* other) {
    Move(self, other, __func__);
}

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_(GraphemeClusterIterator* self, GraphemeClusterIterator* other) {
    Move(self, other, __func__);
}

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev(GraphemeClusterIterator* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorD2Ev(GraphemeClusterIterator* self) {
    Destroy(self, __func__);
}

GraphemeClusterIterator* APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorppEv(GraphemeClusterIterator* self) {
    const char* const caller = __func__;
    WithImpl(self, caller, [caller](auto& impl) {
        WriteGuest(&impl.index, ReadGuest(&impl.indexEnd, caller), caller);
        WriteGuest(&impl.indexEnd, IndexEnd(impl, caller), caller);
    });
    return self;
}

StringView APS5_VABI _ZNK3WTF10StringView16GraphemeClusters8IteratordeEv(const GraphemeClusterIterator* self) {
    const char* const caller = __func__;
    return WithImpl(self, caller, [caller](const auto& impl) {
        const StringView string = ReadGuest(&ViewOf(impl, caller), caller);
        const unsigned index = ReadGuest(&impl.index, caller);
        const unsigned indexEnd = ReadGuest(&impl.indexEnd, caller);
        const std::size_t characterSize = string.is8Bit ? 1 : sizeof(char16_t);
        return StringView{static_cast<const unsigned char*>(string.data) + index * characterSize, indexEnd - index, string.is8Bit};
    });
}

bool APS5_VABI _ZNK3WTF10StringView16GraphemeClusters8IteratoreqERKS2_(const GraphemeClusterIterator* self, const GraphemeClusterIterator* other) {
    const char* const caller = __func__;
    return WithImpl(self, caller, [other, caller](const auto& impl) {
        using Layout = std::remove_cvref_t<decltype(impl)>;
        const void* const otherImpl = ReadGuest(&Checked(other, caller).impl, caller);
        return ReadGuest(&impl.index, caller) == ReadGuest(&Checked(static_cast<const Layout*>(otherImpl), caller).index, caller);
    });
}

bool APS5_VABI _ZN3WTF15isWordTextBreakEP14UBreakIterator(UBreakIterator* iterator) {
    return ubrk_getRuleStatus(iterator) != UBRK_WORD_NONE;
}

UBreakIterator* APS5_VABI _ZN3WTF17wordBreakIteratorENS_10StringViewE(StringView string) {
    static UBreakIterator* iterator = OpenIterator(UBRK_WORD);
    return iterator ? SetText(iterator, string, __func__) : nullptr;
}

UBreakIterator* APS5_VABI _ZN3WTF21sentenceBreakIteratorENS_10StringViewE(StringView string) {
    static UBreakIterator* iterator = OpenIterator(UBRK_SENTENCE);
    return iterator ? SetText(iterator, string, __func__) : nullptr;
}

TextBreakIteratorCache* APS5_VABI _ZN3WTF22TextBreakIteratorCache9singletonEv() {
    static TextBreakIteratorCache cache{cache.inlineBuffer, 2, 0, {}};
    return &cache;
}

void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(NonSharedCharacterBreakIterator* self, StringView string) {
    const char* const caller = __func__;
    Construct(Checked(self, caller), string, caller);
}

void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorC2ENS_10StringViewE(NonSharedCharacterBreakIterator* self, StringView string) {
    const char* const caller = __func__;
    Construct(Checked(self, caller), string, caller);
}

void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(NonSharedCharacterBreakIterator* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

void APS5_VABI _ZN3WTF31NonSharedCharacterBreakIteratorD2Ev(NonSharedCharacterBreakIterator* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

}
