/* Derived from Source/WebCore/loader/CookieJar.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2012-2018 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/CookieJarExports.hpp"

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/SessionCookieExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::LegacyCookieJar;
using NKWebKit::WebCoreAbi::LegacyCookieJarVtable;
using NKWebKit::WebCoreAbi::StorageSessionProvider;

template<typename T>
T& Checked(T* pointer) {
    if (!pointer) throw std::invalid_argument("null WebCore::CookieJar argument");
    return *pointer;
}

template<typename Function>
void* Slot(Function* function) {
    return reinterpret_cast<void*>(function);
}

const LegacyCookieJarVtable* CookieJarVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        LegacyCookieJarVtable functions;
    } vtable{0, nullptr, {
        Slot(_ZNK7WebCore9CookieJar7cookiesERNS_8DocumentERKN3WTF3URLE),
        Slot(_ZN7WebCore9CookieJar10setCookiesERNS_8DocumentERKN3WTF3URLERKNS3_6StringE),
        Slot(_ZNK7WebCore9CookieJar14cookiesEnabledERKNS_8DocumentE),
        Slot(_ZNK7WebCore9CookieJar29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesE),
        Slot(_ZNK7WebCore9CookieJar13getRawCookiesERKNS_8DocumentERKN3WTF3URLERNS4_6VectorINS_6CookieELm0ENS4_15CrashOnOverflowELm16ENS4_10FastMallocEEE),
        Slot(_ZN7WebCore9CookieJar12setRawCookieERKNS_8DocumentERKNS_6CookieE),
        Slot(_ZN7WebCore9CookieJar12deleteCookieERKNS_8DocumentERKN3WTF3URLERKNS4_6StringE),
        Slot(_ZN7WebCore9CookieJar10clearCacheEv),
        Slot(_ZN7WebCore9CookieJar17clearCacheForHostERKN3WTF6StringE),
        Slot(_ZN7WebCore9CookieJarD1Ev),
        Slot(_ZN7WebCore9CookieJarD0Ev),
    }};
    return &vtable.functions;
}

void* SessionOf(const LegacyCookieJar* self) {
    const auto* const provider = Checked(self).storageSessionProvider;
    return Checked(provider).vptr->storageSession(provider);
}

LegacyCookieJar* Construct(LegacyCookieJar* self, StorageSessionProvider** provider) {
    auto*& moved = Checked(provider);
    return new (&Checked(self)) LegacyCookieJar{CookieJarVtable(), 1, std::exchange(moved, nullptr)};
}

void Destroy(LegacyCookieJar* self) {
    auto* const provider = std::exchange(Checked(self).storageSessionProvider, nullptr);
    if (!provider) return;
    const std::atomic_ref references(provider->refCount);
    if (references.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    references.store(1, std::memory_order_relaxed);
    provider->vptr->deletingDestructor(provider);
}

}  // namespace

extern "C" {

NKWebKit::WebCoreAbi::LegacyCookieJar** APS5_VABI _ZN7WebCore9CookieJar6createEON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar** result, NKWebKit::WebCoreAbi::StorageSessionProvider** provider) {
    auto& created = Checked(result);
    Checked(Checked(provider));
    created = Construct(static_cast<LegacyCookieJar*>(_ZN3WTF10fastMallocEm(sizeof(LegacyCookieJar))), provider);
    return result;
}

void APS5_VABI _ZN7WebCore9CookieJarC1EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, NKWebKit::WebCoreAbi::StorageSessionProvider** provider) {
    Construct(self, provider);
}

void APS5_VABI _ZN7WebCore9CookieJarC2EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, NKWebKit::WebCoreAbi::StorageSessionProvider** provider) {
    Construct(self, provider);
}

void APS5_VABI _ZN7WebCore9CookieJarD1Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore9CookieJarD2Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore9CookieJarD0Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self) {
    Destroy(self);
    _ZN3WTF8fastFreeEPv(self);
}

bool APS5_VABI _ZNK7WebCore9CookieJar14cookiesEnabledERKNS_8DocumentE(const NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void*) {
    constexpr std::uint8_t never = 1;
    const auto* const session = SessionOf(self);
    return session && _ZNK7WebCore21NetworkStorageSession18cookieAcceptPolicyEv(session) != never;
}

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore9CookieJar29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesE(const NKWebKit::WebCoreAbi::LegacyCookieJar* self, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool includeSecureCookies) {
    const auto* const session = SessionOf(self);
    if (!session) return {};
    return _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE(session, firstParty, sameSiteInfo, url, frame, page, includeSecureCookies, true, false);
}

void APS5_VABI _ZN7WebCore9CookieJar12setRawCookieERKNS_8DocumentERKNS_6CookieE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void*, const NKWebKit::WebCoreAbi::Cookie* cookie) {
    if (auto* const session = SessionOf(self)) _ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE(session, cookie);
}

void APS5_VABI _ZN7WebCore9CookieJar12deleteCookieERKNS_8DocumentERKN3WTF3URLERKNS4_6StringE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void*, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* name) {
    if (const auto* const session = SessionOf(self)) _ZNK7WebCore21NetworkStorageSession12deleteCookieERKN3WTF3URLERKNS1_6StringE(session, url, name);
}

}
