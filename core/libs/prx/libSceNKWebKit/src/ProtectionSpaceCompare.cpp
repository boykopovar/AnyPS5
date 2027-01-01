// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/ProtectionSpaceBase.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/curl/ProtectionSpaceCurl.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/curl/CertificateInfo.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2007 Apple Inc.  All rights reserved.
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
 * Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/ProtectionSpaceBase.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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
 *
 * Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/curl/ProtectionSpaceCurl.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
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
 *
 * Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/network/curl/CertificateInfo.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/ProtectionSpaceCompareExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::ByteVector;
using NKWebKit::WebCoreAbi::CertificateChain;
using NKWebKit::WebCoreAbi::CertificateInfo;
using NKWebKit::WebCoreAbi::ProtectionSpace;
using NKWebKit::WtfAbi::StringImpl;

struct RawCertificateInfo {
    int verificationError;
    CertificateChain certificateChain;
    ByteVector privateKey;
    StringImpl* privateKeyPassword;
};

struct RawProtectionSpace {
    StringImpl* host;
    StringImpl* realm;
    int port;
    std::uint8_t serverType;
    std::uint8_t authenticationScheme;
    bool isHashTableDeletedValue;
    RawCertificateInfo certificateInfo;
};

struct LegacyRawCertificateInfo {
    int verificationError;
    StringImpl* verificationErrorDescription;
    CertificateChain certificateChain;
};

struct RawCertificateInfoSdk400 {
    int verificationError;
    StringImpl* verificationErrorDescription;
    CertificateChain certificateChain;
    ByteVector privateKey;
    StringImpl* privateKeyPassword;
};

template<typename TCertificateInfo>
struct LegacyRawProtectionSpaceWith {
    StringImpl* host;
    int port;
    std::uint32_t serverType;
    StringImpl* realm;
    std::uint32_t authenticationScheme;
    bool isHashTableDeletedValue;
    TCertificateInfo certificateInfo;
};

using LegacyRawProtectionSpace = LegacyRawProtectionSpaceWith<LegacyRawCertificateInfo>;
using RawProtectionSpaceSdk400 = LegacyRawProtectionSpaceWith<RawCertificateInfoSdk400>;

static_assert(sizeof(RawCertificateInfo) == sizeof(CertificateInfo));
static_assert(offsetof(RawCertificateInfo, certificateChain) == offsetof(CertificateInfo, certificateChain));
static_assert(offsetof(RawCertificateInfo, privateKey) == offsetof(CertificateInfo, privateKey));
static_assert(offsetof(RawCertificateInfo, privateKeyPassword) == offsetof(CertificateInfo, privateKeyPassword));
static_assert(sizeof(RawProtectionSpace) == sizeof(ProtectionSpace));
static_assert(offsetof(RawProtectionSpace, host) == offsetof(ProtectionSpace, host));
static_assert(offsetof(RawProtectionSpace, realm) == offsetof(ProtectionSpace, realm));
static_assert(offsetof(RawProtectionSpace, port) == offsetof(ProtectionSpace, port));
static_assert(offsetof(RawProtectionSpace, serverType) == offsetof(ProtectionSpace, serverType));
static_assert(offsetof(RawProtectionSpace, authenticationScheme) == offsetof(ProtectionSpace, authenticationScheme));
static_assert(offsetof(RawProtectionSpace, isHashTableDeletedValue) == offsetof(ProtectionSpace, isHashTableDeletedValue));
static_assert(offsetof(RawProtectionSpace, certificateInfo) == offsetof(ProtectionSpace, certificateInfo));
static_assert(sizeof(LegacyRawProtectionSpace) == 64);
static_assert(offsetof(LegacyRawProtectionSpace, port) == 8);
static_assert(offsetof(LegacyRawProtectionSpace, serverType) == 12);
static_assert(offsetof(LegacyRawProtectionSpace, realm) == 16);
static_assert(offsetof(LegacyRawProtectionSpace, authenticationScheme) == 24);
static_assert(offsetof(LegacyRawProtectionSpace, isHashTableDeletedValue) == 28);
static_assert(offsetof(LegacyRawProtectionSpace, certificateInfo) == 32);
static_assert(offsetof(LegacyRawCertificateInfo, certificateChain) == 16);
static_assert(sizeof(RawProtectionSpaceSdk400) == 88);
static_assert(offsetof(RawProtectionSpaceSdk400, certificateInfo) == 32);
static_assert(offsetof(RawCertificateInfoSdk400, certificateChain) == 16);
static_assert(offsetof(RawCertificateInfoSdk400, privateKey) == 32);
static_assert(offsetof(RawCertificateInfoSdk400, privateKeyPassword) == 48);

enum ServerType : std::uint8_t {
    ProxyHTTP = 5,
    ProxyHTTPS = 6,
    ProxyFTP = 7,
    ProxySOCKS = 8,
};

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!source) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template<typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

struct ValidatedString {
    bool present = false;
    bool is8Bit = true;
    unsigned length = 0;
    const void* data = nullptr;
};

ValidatedString ReadGuestString(const StringImpl* impl) {
    if (!impl) return {};
    StringImpl copy{};
    if (!CopyIn(impl, copy)) throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable string");
    const bool is8Bit = (copy.hashAndFlags & 4u) != 0;
    const std::size_t unitSize = is8Bit ? 1u : 2u;
    if (copy.length > 0) {
        if (!copy.data || static_cast<std::size_t>(copy.length) > std::numeric_limits<std::size_t>::max() / unitSize)
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable string data");
        const std::size_t bytes = static_cast<std::size_t>(copy.length) * unitSize;
        if (!CheckReadable(copy.data, bytes))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable string data");
    }
    return {true, is8Bit, copy.length, copy.data};
}

bool EqualStrings(const StringImpl* aImpl, const StringImpl* bImpl) {
    if (!aImpl && !bImpl) return true;
    const ValidatedString a = ReadGuestString(aImpl);
    const ValidatedString b = (aImpl == bImpl) ? a : ReadGuestString(bImpl);
    if (!a.present || !b.present) return false;
    if (a.length != b.length) return false;
    if (a.length == 0 || aImpl == bImpl) return true;

    constexpr unsigned chunkUnits = 512;
    std::array<unsigned char, chunkUnits * 2> aBuf{};
    std::array<unsigned char, chunkUnits * 2> bBuf{};
    const std::size_t aUnit = a.is8Bit ? 1u : 2u;
    const std::size_t bUnit = b.is8Bit ? 1u : 2u;
    const auto aBase = reinterpret_cast<std::uintptr_t>(a.data);
    const auto bBase = reinterpret_cast<std::uintptr_t>(b.data);

    for (unsigned offset = 0; offset < a.length;) {
        const unsigned count = std::min(chunkUnits, a.length - offset);
        const std::size_t aBytes = static_cast<std::size_t>(count) * aUnit;
        const std::size_t bBytes = static_cast<std::size_t>(count) * bUnit;
        if (!CopyInBytes(aBuf.data(), reinterpret_cast<const void*>(aBase + static_cast<std::size_t>(offset) * aUnit), aBytes) ||
            !CopyInBytes(bBuf.data(), reinterpret_cast<const void*>(bBase + static_cast<std::size_t>(offset) * bUnit), bBytes))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable string data");
        if (a.is8Bit == b.is8Bit) {
            if (std::memcmp(aBuf.data(), bBuf.data(), aBytes) != 0) return false;
        } else {
            for (unsigned i = 0; i < count; ++i) {
                char16_t aChar = 0;
                char16_t bChar = 0;
                if (a.is8Bit) aChar = aBuf[i];
                else std::memcpy(&aChar, aBuf.data() + i * 2u, sizeof(aChar));
                if (b.is8Bit) bChar = bBuf[i];
                else std::memcpy(&bChar, bBuf.data() + i * 2u, sizeof(bChar));
                if (aChar != bChar) return false;
            }
        }
        offset += count;
    }
    return true;
}

void ValidateByteVector(const ByteVector& vec) {
    if (vec.size > vec.capacity) throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: invalid byte vector");
    if (vec.size > 0 && (!vec.buffer || !CheckReadable(vec.buffer, vec.size)))
        throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable byte vector");
}

bool EqualBytes(const ByteVector& a, const ByteVector& b) {
    ValidateByteVector(a);
    ValidateByteVector(b);
    if (a.size != b.size) return false;
    if (a.size == 0) return true;
    constexpr std::size_t chunkBytes = 4096;
    std::array<std::uint8_t, chunkBytes> aBuf{};
    std::array<std::uint8_t, chunkBytes> bBuf{};
    const auto aBase = reinterpret_cast<std::uintptr_t>(a.buffer);
    const auto bBase = reinterpret_cast<std::uintptr_t>(b.buffer);
    for (std::size_t offset = 0; offset < a.size;) {
        const std::size_t count = std::min(chunkBytes, static_cast<std::size_t>(a.size) - offset);
        if (!CopyInBytes(aBuf.data(), reinterpret_cast<const void*>(aBase + offset), count) ||
            !CopyInBytes(bBuf.data(), reinterpret_cast<const void*>(bBase + offset), count))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable byte vector");
        if (std::memcmp(aBuf.data(), bBuf.data(), count) != 0) return false;
        offset += count;
    }
    return true;
}

void ValidateCertificateChain(const CertificateChain& chain) {
    if (chain.size > chain.capacity) throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: invalid certificate chain");
    if (chain.size > 0) {
        if (!chain.buffer ||
            static_cast<std::size_t>(chain.size) > std::numeric_limits<std::size_t>::max() / sizeof(ByteVector))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable certificate chain");
        if (!CheckReadable(chain.buffer, static_cast<std::size_t>(chain.size) * sizeof(ByteVector)))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable certificate chain");
    }
}

bool EqualCertificateChains(const CertificateChain& a, const CertificateChain& b) {
    ValidateCertificateChain(a);
    ValidateCertificateChain(b);
    if (a.size != b.size) return false;
    const auto aBase = reinterpret_cast<std::uintptr_t>(a.buffer);
    const auto bBase = reinterpret_cast<std::uintptr_t>(b.buffer);
    for (unsigned i = 0; i < a.size; ++i) {
        ByteVector aElem{};
        ByteVector bElem{};
        const std::size_t offset = static_cast<std::size_t>(i) * sizeof(ByteVector);
        if (!CopyIn(reinterpret_cast<const void*>(aBase + offset), aElem) ||
            !CopyIn(reinterpret_cast<const void*>(bBase + offset), bElem))
            throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable certificate chain");
        if (!EqualBytes(aElem, bElem)) return false;
    }
    return true;
}

template<typename Info>
bool EqualCertificateInfos(const Info& a, const Info& b) {
    if (a.verificationError != b.verificationError || !EqualCertificateChains(a.certificateChain, b.certificateChain)) return false;
    if constexpr (requires { a.privateKey; }) return EqualBytes(a.privateKey, b.privateKey) && EqualStrings(a.privateKeyPassword, b.privateKeyPassword);
    return true;
}

bool IsProxy(std::uint32_t serverType) {
    return serverType == ProxyHTTP || serverType == ProxyHTTPS || serverType == ProxyFTP || serverType == ProxySOCKS;
}

template<typename Space>
bool Compare(const void* first, const void* second) {
    Space a{};
    Space b{};
    if (!CopyIn(first, a) || !CopyIn(second, b))
        throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare: unreadable protection space");
    if (!EqualStrings(a.host, b.host)) return false;
    if (a.port != b.port) return false;
    if (a.serverType != b.serverType) return false;
    if (!IsProxy(a.serverType) && !EqualStrings(a.realm, b.realm)) return false;
    if (a.authenticationScheme != b.authenticationScheme) return false;
    return EqualCertificateInfos(a.certificateInfo, b.certificateInfo);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZN7WebCore19ProtectionSpaceBase7compareERKNS_15ProtectionSpaceES3_(const ProtectionSpace* first, const ProtectionSpace* second) {
    if (!first || !second) throw std::invalid_argument("WebCore::ProtectionSpaceBase::compare requires two protection spaces");
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyRawProtectionSpace, RawProtectionSpaceSdk400, RawProtectionSpace, RawProtectionSpace>([&]<typename Space>(std::type_identity<Space>) {
        return Compare<Space>(first, second);
    });
}

}
