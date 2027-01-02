/* Derived from Source/WebCore/platform/network/NetworkStorageSession.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2016-2018 Apple Inc.  All rights reserved.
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
/* Derived from Source/WebCore/platform/network/curl/NetworkStorageSessionCurl.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2020 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/include/NetworkStorageSessionExports.hpp"

#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::NetworkAbi::LegacyNetworkStorageSession;
using NKWebKit::NetworkAbi::LegacyOptionalSeconds;
using NKWebKit::NetworkAbi::NetworkStorageSession;
using NKWebKit::NetworkAbi::NetworkStorageSession616;
using NKWebKit::NetworkAbi::NetworkStorageSessionSdk400;
using NKWebKit::NetworkAbi::OptionalSeconds;
using NKWebKit::NetworkAbi::ThirdPartyCookieBlockingMode;
using NKWebKit::WebCoreAbi::LegacyOptionalIdentifier;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringVector;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

using LegacyDomains = LegacyNetworkStorageSession::Domains;

struct WeakPtrImpl {
    unsigned refCount;
    void* pointer;
};

static_assert(sizeof(WeakPtrImpl) == 16);
static_assert(offsetof(WeakPtrImpl, pointer) == 8);

template<typename T>
T& Checked(T* pointer) {
    if (!pointer) throw std::invalid_argument("null WebCore::NetworkStorageSession argument");
    return *pointer;
}

LegacyNetworkStorageSession& Legacy(void* self) {
    return Checked(static_cast<LegacyNetworkStorageSession*>(self));
}

const LegacyNetworkStorageSession& Legacy(const void* self) {
    return Checked(static_cast<const LegacyNetworkStorageSession*>(self));
}

template<typename Self, typename Operation>
decltype(auto) WithSession(Self* self, Operation operation) {
    Checked(static_cast<const std::byte*>(self));
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyNetworkStorageSession, NetworkStorageSessionSdk400, NetworkStorageSession, NetworkStorageSession616>([&]<typename Layout>(std::type_identity<Layout>) -> decltype(auto) {
        return operation(*static_cast<std::conditional_t<std::is_const_v<Self>, const Layout, Layout>*>(self));
    });
}

bool EqualsText(const StringImpl* string, const char* text, unsigned length) {
    if (string->length != length) return false;
    const auto view = NKWebKit::WtfAbi::ViewOf(string);
    for (unsigned index = 0; index < length; ++index) {
        if (NKWebKit::WtfAbi::CodeUnitAt(view, index) != static_cast<unsigned char>(text[index])) return false;
    }
    return true;
}

constexpr char NullOrigin[] = "nullOrigin";

bool IsEmptyDomain(const String& domain) {
    return !domain.impl || !domain.impl->length || EqualsText(domain.impl, NullOrigin, sizeof(NullOrigin) - 1);
}

String RegistrableDomainOf(const URL& url) {
    const StringView view = _ZNK3WTF3URL4hostEv(&url);
    if (!view.length) return String{};
    const String host = view.is8Bit
        ? _ZN3WTF10StringImpl6createEPKhj(static_cast<const unsigned char*>(view.data), view.length)
        : _ZN3WTF10StringImpl6createEPKDsj(static_cast<const char16_t*>(view.data), view.length);
    auto domain = _ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&host);
    return domain.impl && domain.impl->length ? std::move(domain) : host;
}

bool SameText(const String& left, const String& right) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(left.impl, right.impl);
}

template<typename Table>
void Remove(Table& table, std::uint64_t key) {
    if (auto* const entry = table.Find(key)) table.Remove(entry);
}

template<typename Domains>
void Replace(Domains& domains, const StringVector* vector) {
    const auto& source = Checked(vector);
    if (source.size > source.capacity || (source.size && !source.buffer)) throw std::invalid_argument("invalid WTF::Vector");
    domains.Destroy();
    for (unsigned index = 0; index < source.size; ++index) domains.Add(source.buffer[index].impl);
}

bool HasStorageAccess(const LegacyNetworkStorageSession& session, const String& resource, const String& firstParty, const LegacyOptionalIdentifier& frame, std::uint64_t page) {
    if (frame.engaged) {
        if (const auto* const frames = session.framesGrantedStorageAccess.Find(page)) {
            const auto* const granted = frames->value.Find(frame.value);
            if (granted && SameText(granted->value, resource)) return true;
        }
    }
    if (IsEmptyDomain(firstParty)) return false;
    const auto* const domains = session.pagesGrantedStorageAccess.Find(page);
    if (!domains) return false;
    const auto* const granted = domains->value.Find(firstParty.impl);
    return granted && SameText(granted->value, resource);
}

template<typename Session>
bool BlocksThirdPartyCookies(const Session& session, const String& domain) {
    if (!session.isResourceLoadStatisticsEnabled || IsEmptyDomain(domain)) return false;
    return session.domainsToBlockAndDeleteCookiesFor.Find(domain.impl) || session.domainsToBlockButKeepCookiesFor.Find(domain.impl);
}

template<typename Session>
bool HadUserInteraction(const Session& session, const String& domain) {
    return !IsEmptyDomain(domain) && session.domainsWithUserInteractionAsFirstParty.Find(domain.impl);
}

template<typename Session, typename Exception>
bool BlocksCookies(const Session& session, const URL& firstPartyURL, const URL& resourceURL, Exception hasAccess) {
    if (!session.isResourceLoadStatisticsEnabled) return false;
    const String firstParty = RegistrableDomainOf(firstPartyURL);
    if (IsEmptyDomain(firstParty)) return false;
    const String resource = RegistrableDomainOf(resourceURL);
    if (IsEmptyDomain(resource) || SameText(firstParty, resource)) return false;
    if (hasAccess(resource, firstParty)) return false;
    switch (session.thirdPartyCookieBlockingMode) {
        case ThirdPartyCookieBlockingMode::All:
            return true;
        case ThirdPartyCookieBlockingMode::AllExceptBetweenAppBoundDomains:
            return !session.appBoundDomains.Find(firstParty.impl) || !session.appBoundDomains.Find(resource.impl);
        case ThirdPartyCookieBlockingMode::AllOnSitesWithoutUserInteraction:
            if (!HadUserInteraction(session, firstParty)) return true;
            [[fallthrough]];
        case ThirdPartyCookieBlockingMode::OnlyAccordingToPerDomainPolicy:
            return BlocksThirdPartyCookies(session, resource);
    }
    return false;
}

const URL& FirstPartyOf(const LegacyResourceRequestBase& request) {
    if (!request.resourceRequestUpdated) request.resourceRequestUpdated = true;
    return request.firstPartyForCookies;
}

bool BlocksCookies(const LegacyNetworkStorageSession& session, const URL& firstPartyURL, const URL& resourceURL, const LegacyOptionalIdentifier& frame, const LegacyOptionalIdentifier& page, bool relaxThirdPartyCookieBlocking) {
    if (relaxThirdPartyCookieBlocking) return false;
    return BlocksCookies(session, firstPartyURL, resourceURL, [&](const String& resource, const String& firstParty) {
        return page.engaged && HasStorageAccess(session, resource, firstParty, frame, page.value);
    });
}

template<typename Session>
bool CapsCacheAge(const Session& session, const LegacyResourceRequestBase& request) {
    if (!session.cacheMaxAgeCapForPrevalentResources.hasValue) return false;
    return BlocksCookies(session, FirstPartyOf(request), request.url, [](const String&, const String&) { return false; });
}

void Construct(void* self, std::uint64_t sessionID) {
    WithSession(self, [=]<typename Session>(Session& storage) {
        auto& jar = NKWebKit::WebCoreAbi::CreateSessionCookies(self);
        auto* const session = new (&storage) Session{};
        session->sessionID = sessionID;
        session->cookieDatabase = &jar;
    });
}

void InvalidateWeakPointers(WeakPtrImpl* impl) {
    if (!impl) return;
    impl->pointer = nullptr;
    if (std::atomic_ref(impl->refCount).fetch_sub(1, std::memory_order_acq_rel) == 1) _ZN3WTF8fastFreeEPv(impl);
}

void Destroy(void* self) {
    WithSession(self, []<typename Session>(Session& session) {
        constexpr std::uint64_t pointerMask = (std::uint64_t{1} << 48) - 1;
        if constexpr (requires { session.weakPtrFactory; }) {
            InvalidateWeakPointers(reinterpret_cast<WeakPtrImpl*>(session.weakPtrFactory & pointerMask));
        }
        std::destroy_at(&session);
    });
    NKWebKit::WebCoreAbi::ForgetSessionCookies(self);
}

StringVector StorageAccessEntries(const void* self) {
    return WithSession(self, [](const auto& session) {
        StringVector entries;
        unsigned count = 0;
        session.framesGrantedStorageAccess.ForEach([&](const auto& frames) { count += frames.value.KeyCount(); });
        if (!count) return entries;
        entries.buffer = static_cast<String*>(_ZN3WTF10fastMallocEm(std::size_t{count} * sizeof(String)));
        entries.capacity = count;
        session.framesGrantedStorageAccess.ForEach([&](const auto& frames) {
            frames.value.ForEach([&](const auto& granted) { std::construct_at(entries.buffer + entries.size++, granted.value); });
        });
        return entries;
    });
}

template<typename Optional>
void SetSeconds(Optional& optional, bool hasValue, double value) {
    optional.hasValue = hasValue;
    optional.value = value;
}

}  // namespace

namespace NKWebKit::NetworkAbi {

std::optional<double> ClientSideCookieCap(const void* self, const WtfAbi::URL& firstParty, std::optional<std::uint64_t> page) {
    return WithSession(self, [&](const auto& session) -> std::optional<double> {
        const auto& cap = session.ageCapForClientSideCookies;
        if (!cap.hasValue) return std::nullopt;
        const auto* const navigated = page ? session.navigatedToWithLinkDecoration.Find(*page) : nullptr;
        if (!navigated) return cap.value;
        const String domain = RegistrableDomainOf(firstParty);
        const bool isSame = domain.impl ? SameText(navigated->value, domain) : navigated->value.impl && EqualsText(navigated->value.impl, NullOrigin, sizeof(NullOrigin) - 1);
        return isSame ? session.ageCapForClientSideCookiesShort.value : cap.value;
    });
}

}  // namespace NKWebKit::NetworkAbi

extern "C" {

void APS5_VABI _ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE(void* self, std::uint64_t sessionID) {
    Construct(self, sessionID);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSessionC2EN3PAL9SessionIDE(void* self, std::uint64_t sessionID) {
    Construct(self, sessionID);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSessionD1Ev(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSessionD2Ev(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession32setResourceLoadStatisticsEnabledEb(void* self, bool enabled) {
    WithSession(self, [=](auto& session) { session.isResourceLoadStatisticsEnabled = enabled; });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession29resourceLoadStatisticsEnabledEv(const void* self) {
    return WithSession(self, [](const auto& session) { return session.isResourceLoadStatisticsEnabled; });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession44setResourceLoadStatisticsDebugLoggingEnabledEb(void* self, bool enabled) {
    WithSession(self, [=](auto& session) { session.isResourceLoadStatisticsDebugLoggingEnabled = enabled; });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession41resourceLoadStatisticsDebugLoggingEnabledEv(const void* self) {
    return WithSession(self, [](const auto& session) { return session.isResourceLoadStatisticsDebugLoggingEnabled; });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession28shouldBlockThirdPartyCookiesERKNS_17RegistrableDomainE(const void* self, const NKWebKit::WtfAbi::String* domain) {
    return WithSession(self, [&](const auto& session) { return BlocksThirdPartyCookies(session, Checked(domain)); });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession55shouldBlockThirdPartyCookiesButKeepFirstPartyCookiesForERKNS_17RegistrableDomainE(const void* self, const NKWebKit::WtfAbi::String* domain) {
    return WithSession(self, [&](const auto& session) {
        return session.isResourceLoadStatisticsEnabled && !IsEmptyDomain(Checked(domain)) && session.domainsToBlockButKeepCookiesFor.Find(domain->impl);
    });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession33hasHadUserInteractionAsFirstPartyERKNS_17RegistrableDomainE(const void* self, const NKWebKit::WtfAbi::String* domain) {
    return WithSession(self, [&](const auto& session) { return HadUserInteraction(session, Checked(domain)); });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession18shouldBlockCookiesERKN3WTF3URLES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS5_INS6_INS_18PageIdentifierTypeEEEEENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* self, const NKWebKit::WtfAbi::URL* firstPartyForCookies, const NKWebKit::WtfAbi::URL* resource, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool relaxThirdPartyCookieBlocking) {
    return BlocksCookies(Legacy(self), Checked(firstPartyForCookies), Checked(resource), Checked(frame), Checked(page), relaxThirdPartyCookieBlocking);
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession18shouldBlockCookiesERKNS_15ResourceRequestEN3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS5_INS6_INS_18PageIdentifierTypeEEEEENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* self, const NKWebKit::WebCoreAbi::LegacyResourceRequestBase* request, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool relaxThirdPartyCookieBlocking) {
    return BlocksCookies(Legacy(self), FirstPartyOf(Checked(request)), request->url, Checked(frame), Checked(page), relaxThirdPartyCookieBlocking);
}

NKWebKit::WebCoreAbi::ReturnedPair APS5_VABI _ZN7WebCore21NetworkStorageSession14maxAgeCacheCapERKNS_15ResourceRequestE(void* first, void* second, const void* third) {
    switch (NKWebKit::ProgramWebKitVersion()) {
        case NKWebKit::WebKitVersion::V610: {
            auto& result = Checked(static_cast<LegacyOptionalSeconds*>(first));
            const auto& session = Legacy(second);
            result.hasValue = CapsCacheAge(session, Checked(static_cast<const LegacyResourceRequestBase*>(third)));
            if (result.hasValue) result.value = session.cacheMaxAgeCapForPrevalentResources.value;
            return {reinterpret_cast<std::uint64_t>(first), 0};
        }
        case NKWebKit::WebKitVersion::V613: {
            const auto& session = Checked(static_cast<const NetworkStorageSession*>(first));
            const bool caps = CapsCacheAge(session, Checked(static_cast<const LegacyResourceRequestBase*>(second)));
            return {caps ? std::bit_cast<std::uint64_t>(session.cacheMaxAgeCapForPrevalentResources.value) : 0, caps};
        }
        case NKWebKit::WebKitVersion::V616:
            break;
    }
    NotImplemented_nid_no_patch("WebCore::NetworkStorageSession::maxAgeCacheCap of a program for 9.00 or later");
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession29setAgeCapForClientSideCookiesEN3WTF8OptionalINS1_7SecondsEEE(void* self, const NKWebKit::NetworkAbi::LegacyOptionalSeconds* seconds) {
    constexpr double shortCapDivisor = 7;
    const auto cap = Checked(seconds);
    auto& session = Legacy(self);
    SetSeconds(session.ageCapForClientSideCookies, cap.hasValue, cap.value);
    SetSeconds(session.ageCapForClientSideCookiesShort, cap.hasValue, cap.value / shortCapDivisor);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession38setCacheMaxAgeCapForPrevalentResourcesEN3WTF7SecondsE(void* self, double seconds) {
    WithSession(self, [&](auto& session) { SetSeconds(session.cacheMaxAgeCapForPrevalentResources, true, seconds); });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession40resetCacheMaxAgeCapForPrevalentResourcesEv(void* self) {
    WithSession(self, [](auto& session) { session.cacheMaxAgeCapForPrevalentResources.hasValue = false; });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession45setPrevalentDomainsToBlockAndDeleteCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, const NKWebKit::WtfAbi::StringVector* domains) {
    WithSession(self, [&](auto& session) { Replace(session.domainsToBlockAndDeleteCookiesFor, domains); });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession43setPrevalentDomainsToBlockButKeepCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, const NKWebKit::WtfAbi::StringVector* domains) {
    WithSession(self, [&](auto& session) { Replace(session.domainsToBlockButKeepCookiesFor, domains); });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession41setDomainsWithUserInteractionAsFirstPartyERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, const NKWebKit::WtfAbi::StringVector* domains) {
    WithSession(self, [&](auto& session) { Replace(session.domainsWithUserInteractionAsFirstParty, domains); });
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession16hasStorageAccessERKNS_17RegistrableDomainES3_N3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS6_INS_18PageIdentifierTypeEEE(const void* self, const NKWebKit::WtfAbi::String* resourceDomain, const NKWebKit::WtfAbi::String* firstPartyDomain, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, std::uint64_t page) {
    return HasStorageAccess(Legacy(self), Checked(resourceDomain), Checked(firstPartyDomain), Checked(frame), page);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession18grantStorageAccessERKNS_17RegistrableDomainES3_N3WTF8OptionalINS4_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS6_INS_18PageIdentifierTypeEEE(void* self, const NKWebKit::WtfAbi::String* resourceDomain, const NKWebKit::WtfAbi::String* firstPartyDomain, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, std::uint64_t page) {
    auto& session = Legacy(self);
    const auto& resource = Checked(resourceDomain);
    const auto& firstParty = Checked(firstPartyDomain);
    if (Checked(frame).engaged) {
        session.framesGrantedStorageAccess.Add(page).entry->value.Add(frame->value).entry->value = resource;
    } else if (!IsEmptyDomain(firstParty)) {
        session.pagesGrantedStorageAccess.Add(page).entry->value.Add(firstParty.impl).entry->value = resource;
    }
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession27removeStorageAccessForFrameEN3WTF16ObjectIdentifierINS_19FrameIdentifierTypeEEENS2_INS_18PageIdentifierTypeEEE(void* self, std::uint64_t frame, std::uint64_t page) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) NotImplemented_nid_no_patch("WebCore::NetworkStorageSession::removeStorageAccessForFrame with a process identifier");
    WithSession(self, [=]<typename Session>(Session& session) {
        if constexpr (!std::is_same_v<Session, NetworkStorageSession616>) {
            if (auto* const frames = session.framesGrantedStorageAccess.Find(page)) Remove(frames->value, frame);
        }
    });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession46clearPageSpecificDataForResourceLoadStatisticsEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE(void* self, std::uint64_t page) {
    WithSession(self, [=](auto& session) {
        Remove(session.pagesGrantedStorageAccess, page);
        Remove(session.framesGrantedStorageAccess, page);
        if (!session.navigationWithLinkDecorationTestMode) Remove(session.navigatedToWithLinkDecoration, page);
    });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession22removeAllStorageAccessEv(void* self) {
    WithSession(self, []<typename Session>(Session& session) {
        session.pagesGrantedStorageAccess.Destroy();
        session.framesGrantedStorageAccess.Destroy();
        if constexpr (requires { session.pairsGrantedCrossPageStorageAccess; }) session.pairsGrantedCrossPageStorageAccess.Destroy();
    });
}

NKWebKit::WtfAbi::StringVector APS5_VABI _ZNK7WebCore21NetworkStorageSession26getAllStorageAccessEntriesEv(const void* self) {
    return StorageAccessEntries(self);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession59didCommitCrossSiteLoadWithDataTransferFromPrevalentResourceERKNS_17RegistrableDomainEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE(void* self, const NKWebKit::WtfAbi::String* toDomain, std::uint64_t page) {
    const auto& domain = Checked(toDomain);
    WithSession(self, [&](auto& session) {
        const auto added = session.navigatedToWithLinkDecoration.Add(page);
        if (added.isNewEntry) added.entry->value = domain;
    });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession47resetCrossSiteLoadsWithLinkDecorationForTestingEv(void* self) {
    WithSession(self, [](auto& session) {
        session.navigatedToWithLinkDecoration.Destroy();
        session.navigationWithLinkDecorationTestMode = true;
    });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession31setThirdPartyCookieBlockingModeENS_28ThirdPartyCookieBlockingModeE(void* self, std::uint8_t mode) {
    WithSession(self, [&](auto& session) {
        session.thirdPartyCookieBlockingMode = static_cast<decltype(session.thirdPartyCookieBlockingMode)>(mode);
    });
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession18setAppBoundDomainsEON3WTF7HashSetINS_17RegistrableDomainENS1_11DefaultHashIS3_EENS1_10HashTraitsIS3_EEEE(void* self, void* domains) {
    Legacy(self).appBoundDomains = std::move(Checked(static_cast<LegacyDomains*>(domains)));
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession20resetAppBoundDomainsEv(void* self) {
    Legacy(self).appBoundDomains.Destroy();
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession29setAllCookiesToSameSiteStrictERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvvEEE(void*, const NKWebKit::WtfAbi::String*, NKWebKit::WtfAbi::CompletionHandler<>* completionHandler) {
    Checked(completionHandler).Call();
}

void APS5_VABI _ZNK7WebCore21NetworkStorageSession10hasCookiesERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvbEEE(const void*, const NKWebKit::WtfAbi::String*, NKWebKit::WtfAbi::CompletionHandler<bool>* completionHandler) {
    Checked(completionHandler).Call(false);
}

}
