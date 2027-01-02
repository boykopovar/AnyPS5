// Derived from WebKit/WebKit/Source/WebCore/page/SecurityOrigin.cpp@7dba47c0816064cba98c0aae6bb92ffd683eac85
/*
 * Copyright (C) 2007-2019 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WTF/wtf/URL.cpp@7dba47c0816064cba98c0aae6bb92ffd683eac85
/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Research In Motion Limited. All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityPolicyExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::OptionalPort;
using NKWebKit::WebCoreAbi::SecurityOrigin;
using NKWebKit::WebCoreAbi::SecurityOriginView;
using NKWebKit::WebCoreAbi::StorageBlockingPolicy;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

constexpr unsigned MaximumURLSize = 0x04000000;
constexpr std::uint32_t AlwaysAllowFromThirdParty = 0;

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

SecurityOriginView LoadOrigin(const SecurityOrigin* origin, unsigned char* storage, const char* caller) {
    if (!origin) throw std::invalid_argument("null WebCore::SecurityOrigin");
    const std::size_t size = NKWebKit::WebCoreAbi::WithSecurityOriginLayout([]<typename TOrigin>(std::type_identity<TOrigin>) { return sizeof(TOrigin); });
    CopyGuestInBytes(storage, origin, size, caller);
    return NKWebKit::WebCoreAbi::ViewSecurityOrigin(*reinterpret_cast<const SecurityOrigin*>(storage));
}

const URL& LoadURL(const URL* url, unsigned char* storage, const char* caller) {
    if (!url) throw std::invalid_argument("null WTF::URL");
    CopyGuestInBytes(storage, url, sizeof(URL), caller);
    return *reinterpret_cast<const URL*>(storage);
}

StringView ReadStringView(const StringImpl* impl, const char* caller) {
    if (!impl) return {nullptr, 0, true};
    const void* const data = ReadGuest(&impl->data, caller);
    const unsigned length = ReadGuest(&impl->length, caller);
    const unsigned flags = ReadGuest(&impl->hashAndFlags, caller);
    return {data, length, !!(flags & 4)};
}

std::vector<char16_t> LoadPrefixUnits(const StringView& view, unsigned count, const char* caller) {
    std::vector<char16_t> units(count);
    if (!count) return units;
    if (!view.data) GuestFault_nid_no_patch(caller);
    if (view.is8Bit) {
        std::vector<unsigned char> raw(count);
        CopyGuestInBytes(raw.data(), view.data, count, caller);
        for (unsigned i = 0; i < count; ++i) units[i] = raw[i];
    } else {
        CopyGuestInBytes(units.data(), view.data, static_cast<std::size_t>(count) * sizeof(char16_t), caller);
    }
    return units;
}

bool Equal(const String& a, const String& b) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(a.impl, b.impl);
}

bool EqualPorts(OptionalPort a, OptionalPort b) {
    return a.hasValue == b.hasValue && (!a.hasValue || a.value == b.value);
}

bool EqualsLiteral(const String& string, const char* literal, const char* caller) {
    if (!string.impl) return false;
    const auto view = ReadStringView(string.impl, caller);
    const auto length = static_cast<unsigned>(std::strlen(literal));
    if (view.length != length) return false;
    const auto units = LoadPrefixUnits(view, length, caller);
    for (unsigned i = 0; i < length; ++i) {
        if (units[i] != static_cast<unsigned char>(literal[i])) return false;
    }
    return true;
}

bool HasASCIICaseInsensitivePrefix(const StringView& view, const char* lowercaseLetters, const char* caller) {
    const auto length = static_cast<unsigned>(std::strlen(lowercaseLetters));
    if (!view.data || view.length < length) return false;
    const auto units = LoadPrefixUnits(view, length, caller);
    for (unsigned i = 0; i < length; ++i) {
        char16_t unit = units[i];
        if (unit >= u'A' && unit <= u'Z') unit = static_cast<char16_t>(unit + (u'a' - u'A'));
        if (unit != static_cast<unsigned char>(lowercaseLetters[i])) return false;
    }
    return true;
}

String ToString(const StringView& view) {
    if (!view.data) return String();
    if (view.is8Bit) return _ZN3WTF10StringImpl6createEPKhj(static_cast<const unsigned char*>(view.data), view.length);
    return _ZN3WTF10StringImpl6createEPKDsj(static_cast<const char16_t*>(view.data), view.length);
}

bool ProtocolIs(const URL& url, const char* protocol) {
    return _ZNK3WTF3URL10protocolIsENS_10StringViewE(&url, {protocol, static_cast<unsigned>(std::strlen(protocol)), true});
}

bool IsLocalFile(const URL& url) {
    return ProtocolIs(url, "file");
}

bool PassesFileCheck(const SecurityOriginView& origin, const SecurityOriginView& other) {
    return !origin.enforcesFilePathSeparation && !other.enforcesFilePathSeparation;
}

bool IsSameSchemeHostPort(const SecurityOriginView& origin, const SecurityOriginView& other) {
    const auto& first = origin.data;
    const auto& second = other.data;
    if (!Equal(first.protocol, second.protocol) || !Equal(first.host, second.host) || !EqualPorts(first.port, second.port)) return false;
    if (origin.isLocal && !PassesFileCheck(origin, other)) return false;
    return true;
}

bool IsAccessAllowed(const SecurityOrigin& activeOrigin, const URL& url) {
    const auto targetOrigin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&url);
    return NKWebKit::WebCoreAbi::SecurityPolicyIsAccessAllowed(activeOrigin, *targetOrigin);
}

bool CanRequest(const SecurityOrigin* self, const URL& url, const char* caller) {
    alignas(SecurityOrigin) unsigned char originStorage[sizeof(SecurityOrigin)]{};
    const auto origin = LoadOrigin(self, originStorage, caller);
    if (origin.universalAccess) return true;
    if (ProtocolIs(url, "blob")) NotImplemented_nid_no_patch(caller);
    if (origin.isUnique) return false;
    const auto targetOrigin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&url);
    alignas(SecurityOrigin) unsigned char targetStorage[sizeof(SecurityOrigin)]{};
    const auto target = LoadOrigin(targetOrigin.get(), targetStorage, caller);
    if (target.isUnique) return false;
    if (IsSameSchemeHostPort(origin, target)) return true;
    if (NKWebKit::WebCoreAbi::SecurityPolicyIsAccessAllowed(*self, *targetOrigin)) return true;
    return false;
}

bool IsFeedWithNestedProtocolInHTTPFamily(const URL& url, const char* caller) {
    const auto string = ReadStringView(url.impl, caller);
    if (!HasASCIICaseInsensitivePrefix(string, "feed", caller)) return false;
    return HasASCIICaseInsensitivePrefix(string, "feed://", caller)
        || HasASCIICaseInsensitivePrefix(string, "feed:http:", caller)
        || HasASCIICaseInsensitivePrefix(string, "feed:https:", caller)
        || HasASCIICaseInsensitivePrefix(string, "feeds:http:", caller)
        || HasASCIICaseInsensitivePrefix(string, "feeds:https:", caller)
        || HasASCIICaseInsensitivePrefix(string, "feedsearch:http:", caller)
        || HasASCIICaseInsensitivePrefix(string, "feedsearch:https:", caller);
}

}

extern "C" {

bool APS5_VABI _ZNK7WebCore14SecurityOrigin9canAccessERKS0_(const SecurityOrigin* self, const SecurityOrigin* other) {
    alignas(SecurityOrigin) unsigned char originStorage[sizeof(SecurityOrigin)]{};
    alignas(SecurityOrigin) unsigned char targetStorage[sizeof(SecurityOrigin)]{};
    const auto origin = LoadOrigin(self, originStorage, __func__);
    const auto target = LoadOrigin(other, targetStorage, __func__);
    if (origin.universalAccess) return true;
    if (self == other) return true;
    if (origin.isUnique || target.isUnique) return false;
    const auto& originData = origin.data;
    const auto& targetData = target.data;
    bool canAccess = false;
    if (Equal(originData.protocol, targetData.protocol)) {
        if (!origin.domainWasSetInDOM && !target.domainWasSetInDOM) {
            if (Equal(originData.host, targetData.host) && EqualPorts(originData.port, targetData.port)) canAccess = true;
        } else if (origin.domainWasSetInDOM && target.domainWasSetInDOM) {
            if (Equal(origin.domain, target.domain)) canAccess = true;
        }
    }
    if (canAccess && origin.isLocal) canAccess = PassesFileCheck(origin, target);
    return canAccess;
}

bool APS5_VABI _ZNK7WebCore14SecurityOrigin10canRequestERKN3WTF3URLE(const SecurityOrigin* self, const URL* url) {
    alignas(URL) unsigned char urlStorage[sizeof(URL)]{};
    return CanRequest(self, LoadURL(url, urlStorage, __func__), __func__);
}

bool APS5_VABI _ZNK7WebCore14SecurityOrigin10canDisplayERKN3WTF3URLE(const SecurityOrigin* self, const URL* target) {
    alignas(SecurityOrigin) unsigned char originStorage[sizeof(SecurityOrigin)]{};
    alignas(URL) unsigned char urlStorage[sizeof(URL)]{};
    const auto origin = LoadOrigin(self, originStorage, __func__);
    const auto& url = LoadURL(target, urlStorage, __func__);
    if (origin.universalAccess) return true;
    if (url.pathEnd > MaximumURLSize) return false;
    if (EqualsLiteral(origin.data.protocol, "file", __func__) && IsLocalFile(url)) {
        const auto path = _ZNK3WTF3URL14fileSystemPathEv(&url);
        if (!_ZN3WTF14FileSystemImpl19filesHaveSameVolumeERKNS_6StringES3_(origin.filePath, path)) return false;
    }
    if (IsFeedWithNestedProtocolInHTTPFamily(url, __func__)) return true;
    const auto protocol = ToString(_ZNK3WTF3URL8protocolEv(&url));
    if (NKWebKit::WebCoreAbi::CanDisplayOnlyIfCanRequest(protocol.impl)) return CanRequest(self, url, __func__);
    if (NKWebKit::WebCoreAbi::ShouldTreatURLSchemeAsDisplayIsolated(protocol.impl))
        return _ZN3WTF22equalIgnoringASCIICaseEPKNS_10StringImplES2_(origin.data.protocol.impl, protocol.impl) || IsAccessAllowed(*self, url);
    if (!NKWebKit::WebCoreAbi::SecurityPolicyRestrictAccessToLocal()) return true;
    if (IsLocalFile(url)) {
        const auto path = _ZNK3WTF3URL14fileSystemPathEv(&url);
        if (Equal(path, origin.filePath)) return true;
    }
    if (_ZN7WebCore20LegacySchemeRegistry27shouldTreatURLSchemeAsLocalERKN3WTF6StringE(protocol))
        return origin.canLoadLocalResources || IsAccessAllowed(*self, url);
    return true;
}

bool APS5_VABI _ZNK7WebCore14SecurityOrigin16canAccessStorageEPKS0_NS0_25ShouldAllowFromThirdPartyE(const SecurityOrigin* self, const SecurityOrigin* topOrigin, std::uint32_t shouldAllowFromThirdParty) {
    alignas(SecurityOrigin) unsigned char originStorage[sizeof(SecurityOrigin)]{};
    const auto origin = LoadOrigin(self, originStorage, __func__);
    if (!origin.storageBlockingPolicy) NotImplemented_nid_no_patch(__func__);
    if (origin.isUnique) return false;
    if (origin.isLocal && !origin.needsStorageAccessFromFileURLsQuirk && !origin.universalAccess && shouldAllowFromThirdParty != AlwaysAllowFromThirdParty) return false;
    if (origin.storageBlockingPolicy == StorageBlockingPolicy::BlockAll) return false;
    if (!topOrigin) return true;
    alignas(SecurityOrigin) unsigned char topStorage[sizeof(SecurityOrigin)]{};
    const auto top = LoadOrigin(topOrigin, topStorage, __func__);
    if (top.storageBlockingPolicy == StorageBlockingPolicy::BlockAll) return false;
    if (shouldAllowFromThirdParty == AlwaysAllowFromThirdParty) return true;
    if (origin.universalAccess) return true;
    const bool blocksThirdParty = origin.storageBlockingPolicy == StorageBlockingPolicy::BlockThirdParty || top.storageBlockingPolicy == StorageBlockingPolicy::BlockThirdParty;
    return !blocksThirdParty || _ZNK7WebCore14SecurityOrigin14isSameOriginAsERKS0_(topOrigin, self);
}

}
