// Derived from Source/WebCore/html/URLDecomposition.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/URLDecompositionExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include <cerrno>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::URLDecomposition;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

constexpr unsigned FullURLSlot = 2;
constexpr unsigned StringImpl8BitFlag = 4;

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

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

struct OwnedURL {
    URL url{};
    OwnedURL() = default;
    OwnedURL(const OwnedURL&) = delete;
    OwnedURL& operator=(const OwnedURL&) = delete;
    ~OwnedURL() { NKWebKit::WtfAbi::Release(url.impl); }
};

void FullURL(const URLDecomposition* self, const char* caller, const char* exportCaller, OwnedURL& result) {
    if (!self) throw std::invalid_argument(std::string("URLDecomposition::") + caller + " requires an object");
    const void* const* const vtable = ReadGuest(&self->vtable, exportCaller);
    if (!vtable) throw std::invalid_argument(std::string("URLDecomposition::") + caller + " requires a vtable");
    const void* const entry = ReadGuest(&vtable[FullURLSlot], exportCaller);
    using Function = void (APS5_VABI*)(URL*, const URLDecomposition*);
    reinterpret_cast<Function>(const_cast<void*>(entry))(&result.url, self);
    if (auto* const impl = std::exchange(result.url.impl, nullptr)) {
        static_cast<void>(ReadGuest(impl, exportCaller));
        result.url.impl = impl;
    }
}

std::vector<char16_t> LoadUnits(StringView view, const char* caller) {
    std::vector<char16_t> units;
    if (!view.length) return units;
    if (!view.data) GuestFault_nid_no_patch(caller);
    units.resize(view.length);
    if (view.is8Bit) {
        std::vector<unsigned char> raw(view.length);
        CopyGuestInBytes(raw.data(), view.data, view.length, caller);
        for (unsigned i = 0; i < view.length; ++i) units[i] = raw[i];
    } else {
        CopyGuestInBytes(units.data(), view.data, static_cast<std::size_t>(view.length) * sizeof(char16_t), caller);
    }
    return units;
}

String Concatenate(StringView first, StringView second, const char* caller) {
    const bool is8Bit = first.is8Bit && second.is8Bit;
    const auto firstUnits = LoadUnits(first, caller);
    const auto secondUnits = LoadUnits(second, caller);
    void* characters = nullptr;
    String result(NKWebKit::WtfAbi::CreateUninitialized(first.length + second.length, is8Bit, characters));
    unsigned offset = 0;
    for (const auto* part : {&firstUnits, &secondUnits}) {
        for (char16_t unit : *part) {
            if (is8Bit) static_cast<unsigned char*>(characters)[offset++] = static_cast<unsigned char>(unit);
            else static_cast<char16_t*>(characters)[offset++] = unit;
        }
    }
    return result;
}

String ToString(StringView view, const char* caller) {
    if (!view.data) return String();
    return Concatenate(view, {"", 0, true}, caller);
}

String EmptyString() {
    return String(NKWebKit::WtfAbi::EmptyStringImpl());
}

StringView WholeString(const URL& url, const char* caller) {
    if (!url.impl) return {nullptr, 0, true};
    const void* const data = ReadGuest(&url.impl->data, caller);
    const unsigned length = ReadGuest(&url.impl->length, caller);
    const unsigned flags = ReadGuest(&url.impl->hashAndFlags, caller);
    return {data, length, !!(flags & StringImpl8BitFlag)};
}

std::optional<unsigned> Port(const URL& url, const char* caller) {
    const unsigned portLength = (url.bits >> 3) & 7;
    if (portLength < 2 || !url.impl) return std::nullopt;
    const StringView string = WholeString(url, caller);
    if (url.hostEnd + portLength > string.length) return std::nullopt;
    const auto units = LoadUnits(string, caller);
    unsigned value = 0;
    for (unsigned i = url.hostEnd + 1; i < url.hostEnd + portLength; ++i) {
        const char16_t digit = units[i];
        if (digit < '0' || digit > '9') return std::nullopt;
        value = value * 10 + (digit - '0');
        if (value > 0xFFFF) return std::nullopt;
    }
    return value;
}

}

extern "C" {

String APS5_VABI _ZNK7WebCore16URLDecomposition8protocolEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "protocol", __func__, fullURL);
    if (_ZN3WTF20protocolIsJavaScriptENS_10StringViewE(WholeString(fullURL.url, __func__))) return ToString({"javascript:", 11, true}, __func__);
    return Concatenate(_ZNK3WTF3URL8protocolEv(&fullURL.url), {":", 1, true}, __func__);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition4hostEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "host", __func__, fullURL);
    return _ZNK3WTF3URL11hostAndPortEv(&fullURL.url);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition8hostnameEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "hostname", __func__, fullURL);
    return ToString(_ZNK3WTF3URL4hostEv(&fullURL.url), __func__);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition4portEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "port", __func__, fullURL);
    const auto port = Port(fullURL.url, __func__);
    if (!port) return EmptyString();
    return _ZN3WTF6String6numberEj(*port);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition8pathnameEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "pathname", __func__, fullURL);
    return ToString(_ZNK3WTF3URL4pathEv(&fullURL.url), __func__);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition6searchEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "search", __func__, fullURL);
    const StringView query = _ZNK3WTF3URL28queryWithLeadingQuestionMarkEv(&fullURL.url);
    return query.length <= 1 ? EmptyString() : ToString(query, __func__);
}

String APS5_VABI _ZNK7WebCore16URLDecomposition4hashEv(const URLDecomposition* self) {
    OwnedURL fullURL;
    FullURL(self, "hash", __func__, fullURL);
    if (!_ZNK3WTF3URL18fragmentIdentifierEv(&fullURL.url).length) return EmptyString();
    return ToString(_ZNK3WTF3URL39fragmentIdentifierWithLeadingNumberSignEv(&fullURL.url), __func__);
}

}
