/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CredentialStorage.cpp */
/*
 * Copyright (C) 2009 Apple Inc. All Rights Reserved.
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

/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/CredentialStorageCurl.cpp */
/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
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
#include "prx/libSceNKWebKit/include/CredentialStorageExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkStorageSessionAbi.hpp"

#include <cerrno>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using NKWebKit::NetworkAbi::CredentialStorage;
using NKWebKit::NetworkAbi::CredentialStorage616;
using NKWebKit::NetworkAbi::CredentialStorageSdk400;
using NKWebKit::NetworkAbi::LegacyCredentialStorage;
using NKWebKit::NetworkAbi::Origin616;
using NKWebKit::NetworkAbi::ProtectionSpace;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

constexpr std::size_t NotFound = ~std::size_t{0};

template<typename T>
T& Checked(T* pointer) {
    if (!pointer) throw std::invalid_argument("null argument of WebCore::CredentialStorage");
    return *pointer;
}

template<typename Operation>
decltype(auto) WithProgramStorage(const void* self, Operation operation) {
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyCredentialStorage, CredentialStorageSdk400, CredentialStorage, CredentialStorage616>([&]<typename Layout>(std::type_identity<Layout>) {
        return operation(Checked(static_cast<Layout*>(const_cast<void*>(self))));
    });
}

StringView Literal(std::string_view text) {
    return {text.data(), static_cast<unsigned>(text.size()), true};
}

bool IsText(const String& string, std::string_view expected) {
    if (!string.impl) return false;
    const StringView view = NKWebKit::WtfAbi::ViewOf(string.impl);
    if (view.length != expected.size()) return false;
    for (unsigned index = 0; index < view.length; ++index) {
        if (NKWebKit::WtfAbi::CodeUnitAt(view, index) != static_cast<unsigned char>(expected[index])) return false;
    }
    return true;
}

unsigned Length(const String& string) {
    return string.impl ? string.impl->length : 0;
}

String OriginText(const URL& url) {
    const StringView protocol = _ZNK3WTF3URL8protocolEv(&url);
    const String hostAndPort = _ZNK3WTF3URL11hostAndPortEv(&url);
    const StringView host = hostAndPort.impl ? NKWebKit::WtfAbi::ViewOf(hostAndPort.impl) : Literal("");
    const std::initializer_list<StringView> parts = {protocol, Literal("://"), host, Literal("/")};
    unsigned length = 0;
    bool is8Bit = true;
    for (const auto& part : parts) {
        length += part.length;
        is8Bit = is8Bit && part.is8Bit;
    }
    void* characters = nullptr;
    String origin(NKWebKit::WtfAbi::CreateUninitialized(length, is8Bit, characters));
    std::size_t offset = 0;
    for (const auto& part : parts) {
        for (unsigned index = 0; index < part.length; ++index, ++offset) {
            const char16_t unit = NKWebKit::WtfAbi::CodeUnitAt(part, index);
            if (is8Bit) static_cast<unsigned char*>(characters)[offset] = static_cast<unsigned char>(unit);
            else static_cast<char16_t*>(characters)[offset] = unit;
        }
    }
    return origin;
}

String Prefix(const StringImpl* string, unsigned length) {
    return string ? _ZN3WTF10StringImpl9substringEjj(string, 0, length) : String{};
}

unsigned PathStart(const URL& url) {
    return url.hostEnd + ((url.bits >> 3) & 7);
}

String Directory(const URL& url) {
    const unsigned pathStart = PathStart(url);
    String directory = Prefix(url.impl, url.pathEnd);
    if (Length(directory) <= pathStart + 1) return directory;
    const std::size_t slash = _ZN3WTF10StringImpl11reverseFindEDsj(directory.impl, u'/', ~0u);
    if (slash == NotFound) return directory;
    return Prefix(directory.impl, slash == pathStart ? pathStart + 1 : static_cast<unsigned>(slash));
}

String ParentDirectory(const String& directory, unsigned pathStart) {
    const std::size_t slash = directory.impl ? _ZN3WTF10StringImpl11reverseFindEDsj(directory.impl, u'/', Length(directory) - 2) : NotFound;
    if (slash == NotFound) throw std::invalid_argument("WebCore::CredentialStorage has credentials for an address without a path");
    return Prefix(directory.impl, slash == pathStart ? pathStart + 1 : static_cast<unsigned>(slash));
}

template<typename Storage>
const typename Storage::Space* DefaultSpace(const Storage& storage, const URL& url) {
    if (!storage.originsWithCredentials.Find(OriginText(url).impl)) return nullptr;
    const unsigned pathStart = PathStart(url);
    for (String directory = Directory(url);; directory = ParentDirectory(directory, pathStart)) {
        if (const auto* entry = storage.pathToDefaultProtectionSpace.Find(directory.impl)) return &entry->value;
        if (Length(directory) == pathStart + 1) return nullptr;
    }
}

template<typename Storage>
void Store(Storage& storage, const String& partition, const void* credential, const typename Storage::Space& space) {
    const auto& typedCredential = Checked(static_cast<const typename Storage::Credential*>(credential));
    storage.protectionSpaceToCredential.Add({partition.impl, &space}).entry->value = typedCredential;
}

template<typename Storage>
void Copy(void* result, const Storage& storage, const String& partition, const typename Storage::Space* space) {
    auto* const credential = &Checked(static_cast<typename Storage::Credential*>(result));
    const auto* const entry = space ? storage.protectionSpaceToCredential.Find({partition.impl, space}) : nullptr;
    if (entry) std::construct_at(credential, entry->value);
    else std::construct_at(credential);
}

template<typename Storage>
void Remove(Storage& storage, const String& partition, const typename Storage::Space& space) {
    if (auto* const entry = storage.protectionSpaceToCredential.Find({partition.impl, &space})) storage.protectionSpaceToCredential.Remove(entry);
}

template<typename Space, typename Tuple>
bool BelongsTo(const Space& space, const Tuple& origin) {
    constexpr int defaultPort = 80;
    const int port = origin.port.hasValue ? origin.port.value : defaultPort;
    if (space.port != port || !NKWebKit::NetworkAbi::SameText(space.host, origin.host)) return false;
    return (space.serverType == ProtectionSpace::ServerHTTP && IsText(origin.protocol, "http"))
        || (space.serverType == ProtectionSpace::ServerHTTPS && IsText(origin.protocol, "https"));
}

std::string_view ProtocolOf(std::uint32_t serverType) {
    switch (serverType) {
    case ProtectionSpace::ServerHTTP:
        return "http";
    case ProtectionSpace::ServerHTTPS:
        return "https";
    case ProtectionSpace::ServerFTP:
        return "ftp";
    case ProtectionSpace::ServerFTPS:
        return "ftps";
    default:
        return {};
    }
}

String CreateText(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

}  // namespace

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

}

extern "C" {

void APS5_VABI _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE(void* self, const String* partition, const void* credential, const void* protectionSpace, const URL* url) {
    WithProgramStorage(self, [&]<typename Storage>(Storage& storage) {
        const auto& space = Checked(static_cast<const typename Storage::Space*>(protectionSpace));
        const URL& address = Checked(url);
        Store(storage, Checked(partition), credential, space);
        if (NKWebKit::NetworkAbi::IsProxy(space) || space.authenticationScheme == ProtectionSpace::AuthenticationSchemeClientCertificateRequested) return;
        storage.originsWithCredentials.Add(OriginText(address).impl);
        if (space.authenticationScheme != ProtectionSpace::AuthenticationSchemeHTTPBasic && space.authenticationScheme != ProtectionSpace::AuthenticationSchemeDefault) return;
        storage.pathToDefaultProtectionSpace.Add(Directory(address).impl).entry->value = space;
    });
}

bool APS5_VABI _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE(void* self, const String* partition, const void* credential, const URL* url) {
    return WithProgramStorage(self, [&](auto& storage) {
        const auto* const space = DefaultSpace(storage, Checked(url));
        if (space) Store(storage, Checked(partition), credential, *space);
        return space != nullptr;
    });
}

void* APS5_VABI _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE(void* result, void* self, const String* partition, const void* protectionSpace) {
    WithProgramStorage(self, [&]<typename Storage>(Storage& storage) {
        Copy(result, storage, Checked(partition), &Checked(static_cast<const typename Storage::Space*>(protectionSpace)));
    });
    return result;
}

void* APS5_VABI _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE(void* result, void* self, const String* partition, const URL* url) {
    WithProgramStorage(self, [&](auto& storage) { Copy(result, storage, Checked(partition), DefaultSpace(storage, Checked(url))); });
    return result;
}

void APS5_VABI _ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE(void* self, const String* partition, const void* protectionSpace) {
    WithProgramStorage(self, [&]<typename Storage>(Storage& storage) {
        Remove(storage, Checked(partition), Checked(static_cast<const typename Storage::Space*>(protectionSpace)));
    });
}

void APS5_VABI _ZN7WebCore17CredentialStorage27removeCredentialsWithOriginERKNS_18SecurityOriginDataE(void* self, const void* origin) {
    WithProgramStorage(self, [&]<typename Storage>(Storage& storage) {
        const auto& data = Checked(static_cast<const typename Storage::SecurityOrigin*>(origin));
        if constexpr (std::is_same_v<typename Storage::SecurityOrigin, Origin616>) {
            if (data.index) return;
        }
        std::vector<std::pair<String, typename Storage::Space>> removed;
        storage.protectionSpaceToCredential.ForEach([&](const auto& entry) {
            if (BelongsTo(entry.key.space, NKWebKit::NetworkAbi::TupleOf(data))) removed.emplace_back(entry.key.partition, entry.key.space);
        });
        for (const auto& [partition, space] : removed) Remove(storage, partition, space);
    });
}

void** APS5_VABI _ZNK7WebCore17CredentialStorage22originsWithCredentialsEv(void** result, const void* self) {
    WithProgramStorage(self, [&]<typename Storage>(const Storage& storage) {
        typename Storage::SecurityOrigins origins;
        storage.protectionSpaceToCredential.ForEach([&](const auto& entry) {
            const auto& space = entry.key.space;
            const std::string_view protocol = ProtocolOf(space.serverType);
            if (protocol.empty()) return;
            typename Storage::SecurityOrigin origin{};
            auto& tuple = NKWebKit::NetworkAbi::TupleOf(origin);
            tuple.protocol = CreateText(protocol);
            tuple.host = space.host;
            tuple.port.value = static_cast<std::uint16_t>(space.port);
            tuple.port.hasValue = true;
            origins.Add(&origin);
        });
        Checked(result) = std::exchange(origins.table, nullptr);
    });
    return result;
}

void* APS5_VABI _ZN7WebCore17CredentialStorage24getFromPersistentStorageERKNS_15ProtectionSpaceE(void* result, const void*) {
    WithProgramStorage(result, [&]<typename Storage>(Storage&) { std::construct_at(static_cast<typename Storage::Credential*>(result)); });
    return result;
}

void APS5_VABI _ZN7WebCore17CredentialStorage16clearCredentialsEv(void* self) {
    if (!self) throw std::invalid_argument("null WebCore::CredentialStorage");
    const char* const caller = __func__;
    NKWebKit::NetworkAbi::WithNetworkLayout<LegacyCredentialStorage, CredentialStorageSdk400, CredentialStorage, CredentialStorage616>([&]<typename Layout>(std::type_identity<Layout>) {
        {
            const ErrnoGuard saved;
            if (!GuestWritable_nid_no_patch(self, sizeof(Layout)))
                GuestFault_nid_no_patch(caller);
        }
        auto& storage = *static_cast<Layout*>(self);
        storage.protectionSpaceToCredential.Destroy();
        storage.originsWithCredentials.Destroy();
        storage.pathToDefaultProtectionSpace.Destroy();
    });
}

void** APS5_VABI _ZN7WebCore17CredentialStorage29originsWithSessionCredentialsEv(void** result) {
    if (!result) throw std::invalid_argument("null WebCore::CredentialStorage result");
    void* const nullResult = nullptr;
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(result, &nullResult, sizeof(nullResult)))
        GuestFault_nid_no_patch(__func__);
    return result;
}

}
