// Derived from Source/WebCore/platform/Pasteboard.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from Source/WebCore/platform/libwpe/PasteboardLibWPE.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
 * Copyright (C) 2014-2015 Igalia S.L.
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
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/PasteboardExports.hpp"
#include "prx/libSceNKWebKit/src/PasteboardModel.hpp"

#include <cerrno>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::CreateGuestString;
using NKWebKit::WebCoreAbi::FindPasteboardEntry;
using NKWebKit::WebCoreAbi::ModulePasteboardStore;
using NKWebKit::WebCoreAbi::Pasteboard;
using NKWebKit::WebCoreAbi::SetPasteboardEntry;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::Vector;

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

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

Pasteboard* RequirePasteboard(Pasteboard* self, const char* operation) {
    if (!self) throw std::invalid_argument(std::string("WebCore::Pasteboard::") + operation + ": null pasteboard");
    return self;
}

const String* RequireString(const String* value, const char* operation, const char* parameter) {
    if (!value) throw std::invalid_argument(std::string("WebCore::Pasteboard::") + operation + ": null " + parameter);
    return value;
}

std::u16string ReadGuestString(const String* string, const char* caller) {
    const StringImpl* const impl = ReadGuest(&string->impl, caller);
    if (!impl) return {};
    const unsigned length = ReadGuest(&impl->length, caller);
    if (!length) return {};
    const bool is8Bit = (ReadGuest(&impl->hashAndFlags, caller) & 4) != 0;
    const void* const data = ReadGuest(&impl->data, caller);
    if (!data) GuestFault_nid_no_patch(caller);
    std::u16string copy;
    copy.resize(length);
    if (is8Bit) {
        std::vector<unsigned char> raw(length);
        CopyGuestInBytes(raw.data(), data, length, caller);
        for (unsigned index = 0; index < length; ++index) copy[index] = raw[index];
    } else {
        CopyGuestInBytes(copy.data(), data, static_cast<std::size_t>(length) * sizeof(char16_t), caller);
    }
    return copy;
}

bool IsEmpty(const String& value) {
    return !value.impl || !value.impl->length;
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore10Pasteboard11writeStringERKN3WTF6StringES4_(Pasteboard* self, const String* type, const String* data) {
    Pasteboard* const pasteboard = RequirePasteboard(self, "writeString");
    const std::u16string typeText = ReadGuestString(RequireString(type, "writeString", "type"), __func__);
    const std::u16string dataText = ReadGuestString(RequireString(data, "writeString", "data"), __func__);
    const auto changeCount = ReadGuest(&pasteboard->changeCount, __func__);
    WriteGuest(&pasteboard->changeCount, changeCount + 1, __func__);
    SetPasteboardEntry(ModulePasteboardStore().entries, typeText, dataText);
}

String APS5_VABI _ZN7WebCore10Pasteboard10readStringERKN3WTF6StringE(Pasteboard* self, const String* type) {
    static_cast<void>(ReadGuest(RequirePasteboard(self, "readString"), __func__));
    const std::u16string typeText = ReadGuestString(RequireString(type, "readString", "type"), __func__);
    const auto* entry = FindPasteboardEntry(ModulePasteboardStore().entries, typeText);
    if (!entry || entry->value.empty()) return String();
    return CreateGuestString(entry->value);
}

Vector<String> APS5_VABI _ZN7WebCore10Pasteboard14readAllStringsERKN3WTF6StringE(Pasteboard* self, const String* type) {
    Vector<String> result;
    String value = _ZN7WebCore10Pasteboard10readStringERKN3WTF6StringE(self, type);
    if (IsEmpty(value)) return result;
    result.append(value);
    return result;
}

}
