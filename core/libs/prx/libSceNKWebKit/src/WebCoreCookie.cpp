// Derived from Source/WebCore/platform/network/Cookie.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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
 *
 * Derived from Source/WebCore/platform/network/Cookie.cpp@e12a212a531aeddc11259e8515671cf5188e038d
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WebCoreCookieExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cerrno>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WtfAbi::StringImpl;

constexpr unsigned HashFlagCount = 8;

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

unsigned StringHash(const StringImpl* impl, const char* caller) {
    if (!impl) throw std::invalid_argument("WebCore::Cookie::hash requires a non-null name, domain and path");
    const unsigned hash = ReadGuest(&impl->hashAndFlags, caller) >> HashFlagCount;
    return hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(impl);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZNK7WebCore6CookieeqERKS0_(const Cookie* self, const Cookie* other) {
    if (!self || !other) throw std::invalid_argument("WebCore::Cookie::operator== requires a cookie");
    StringImpl* const aName = ReadGuest(&self->name.impl, __func__);
    StringImpl* const bName = ReadGuest(&other->name.impl, __func__);
    StringImpl* const aDomain = ReadGuest(&self->domain.impl, __func__);
    StringImpl* const bDomain = ReadGuest(&other->domain.impl, __func__);
    StringImpl* const aPath = ReadGuest(&self->path.impl, __func__);
    StringImpl* const bPath = ReadGuest(&other->path.impl, __func__);
    const auto aSecure = ReadGuest(&self->secure, __func__);
    const auto bSecure = ReadGuest(&other->secure, __func__);
    return _ZN3WTF5equalEPKNS_10StringImplES2_(aName, bName)
        && _ZN3WTF5equalEPKNS_10StringImplES2_(aDomain, bDomain)
        && _ZN3WTF5equalEPKNS_10StringImplES2_(aPath, bPath)
        && aSecure == bSecure;
}

unsigned APS5_VABI _ZNK7WebCore6Cookie4hashEv(const Cookie* self) {
    if (!self) throw std::invalid_argument("WebCore::Cookie::hash requires a cookie");
    StringImpl* const name = ReadGuest(&self->name.impl, __func__);
    StringImpl* const domain = ReadGuest(&self->domain.impl, __func__);
    StringImpl* const path = ReadGuest(&self->path.impl, __func__);
    const auto secure = ReadGuest(&self->secure, __func__);
    return StringHash(name, __func__) + StringHash(domain, __func__) + StringHash(path, __func__) + secure;
}

}
