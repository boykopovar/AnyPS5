// Derived from Source/WebCore/platform/network/ProxyServer.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/ProxyServerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::ProxyAbi::ProxyServer;
using NKWebKit::ProxyAbi::ProxyServerVector;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool Readable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (source == nullptr) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

template <typename T>
bool CopyIn(T& out, const void* source) {
    if (!Readable(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

constexpr std::size_t MaxStringLength = std::numeric_limits<std::int32_t>::max();

struct Builder {
    std::u16string text;
    bool is8Bit = true;

    void Append(std::u16string_view characters) {
        if (characters.size() > MaxStringLength - text.size()) throw std::length_error("WebCore::toString: longer than WTF::String::MaxLength");
        text.append(characters);
    }

    void Append(const StringView& view) {
        if (!view.length) return;
        if (view.length > MaxStringLength - text.size()) throw std::length_error("WebCore::toString: longer than WTF::String::MaxLength");
        if (view.is8Bit) {
            const auto* characters = static_cast<const unsigned char*>(view.data);
            for (unsigned index = 0; index < view.length; ++index) text.push_back(characters[index]);
            return;
        }
        const auto* characters = static_cast<const char16_t*>(view.data);
        if (is8Bit && !(view.length == 1 && characters[0] <= 0xFF)) is8Bit = false;
        text.append(characters, view.length);
    }

    void AppendGuest(const void* source, unsigned length, bool sourceIs8Bit) {
        if (!length) return;
        if (length > MaxStringLength - text.size()) throw std::length_error("WebCore::toString: longer than WTF::String::MaxLength");
        constexpr unsigned ChunkLength = 4096;
        if (sourceIs8Bit) {
            unsigned char characters[ChunkLength];
            for (unsigned offset = 0; offset < length; offset += ChunkLength) {
                const unsigned count = std::min(ChunkLength, length - offset);
                const int savedErrno = errno;
                const bool copied = GuestCopyIn_nid_no_patch(characters, static_cast<const unsigned char*>(source) + offset, count);
                errno = savedErrno;
                if (!copied) throw std::invalid_argument("WebCore::toString: unreadable proxy server host characters");
                for (unsigned index = 0; index < count; ++index) text.push_back(characters[index]);
            }
            return;
        }
        char16_t characters[ChunkLength];
        for (unsigned offset = 0; offset < length; offset += ChunkLength) {
            const unsigned count = std::min(ChunkLength, length - offset);
            const int savedErrno = errno;
            const bool copied = GuestCopyIn_nid_no_patch(characters, static_cast<const char16_t*>(source) + offset, count * sizeof(char16_t));
            errno = savedErrno;
            if (!copied) throw std::invalid_argument("WebCore::toString: unreadable proxy server host characters");
            if (is8Bit && !(count == 1 && characters[0] <= 0xFF)) is8Bit = false;
            text.append(characters, count);
        }
    }
};

void AppendProxyServer(Builder& builder, const ProxyServer& proxyServer) {
    switch (proxyServer.type) {
    case NKWebKit::ProxyAbi::ProxyTypeDirect:
        builder.Append(u"DIRECT");
        return;
    case NKWebKit::ProxyAbi::ProxyTypeHTTP:
    case NKWebKit::ProxyAbi::ProxyTypeHTTPS:
        builder.Append(u"PROXY");
        break;
    case NKWebKit::ProxyAbi::ProxyTypeSOCKS:
        builder.Append(u"SOCKS");
        break;
    }
    builder.Append(u" ");
    if (proxyServer.hostName) {
        StringImpl impl{};
        if (!CopyIn(impl, proxyServer.hostName))
            throw std::invalid_argument("WebCore::toString: unreadable proxy server host");
        if (impl.length > MaxStringLength - builder.text.size())
            throw std::length_error("WebCore::toString: longer than WTF::String::MaxLength");
        if (impl.length && !impl.data)
            throw std::invalid_argument("WebCore::toString: proxy server host has no characters");
        const bool is8BitHost = (impl.hashAndFlags & 4) != 0;
        const std::size_t unit = is8BitHost ? sizeof(std::uint8_t) : sizeof(std::uint16_t);
        const std::size_t bytes = static_cast<std::size_t>(impl.length) * unit;
        const ErrnoGuard savedErrno;
        if (bytes != 0 && !Readable(impl.data, bytes))
            throw std::invalid_argument("WebCore::toString: unreadable proxy server host characters");
        builder.AppendGuest(impl.data, impl.length, is8BitHost);
    }
    builder.Append(u":");
    const std::string port = std::to_string(proxyServer.port);
    builder.Append(std::u16string(port.begin(), port.end()));
}

String MakeString(const Builder& builder) {
    if (!builder.is8Bit) return _ZN3WTF10StringImpl6createEPKDsj(builder.text.data(), static_cast<unsigned>(builder.text.size()));
    std::string narrow;
    narrow.reserve(builder.text.size());
    for (const char16_t character : builder.text) narrow.push_back(static_cast<char>(static_cast<unsigned char>(character)));
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(narrow.data()), static_cast<unsigned>(narrow.size()));
}

}

extern "C" {

String APS5_VABI _ZN7WebCore8toStringERKN3WTF6VectorINS_11ProxyServerELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE(const ProxyServerVector* proxyServers) {
    if (!proxyServers) throw std::invalid_argument("WebCore::toString: null proxy server vector");
    ProxyServerVector vector{};
    if (!CopyIn(vector, proxyServers))
        throw std::invalid_argument("WebCore::toString: unreadable proxy server vector");
    Builder builder;
    if (!vector.size) {
        builder.Append(u"DIRECT");
        return MakeString(builder);
    }
    if (!vector.buffer) throw std::invalid_argument("WebCore::toString: null proxy server buffer");
    const auto address = reinterpret_cast<std::uintptr_t>(vector.buffer);
    for (unsigned index = 0; index < vector.size; ++index) {
        if (index) builder.Append(u"; ");
        const auto offset = static_cast<std::size_t>(index) * sizeof(ProxyServer);
        if (offset > std::numeric_limits<std::uintptr_t>::max() - address)
            throw std::invalid_argument("WebCore::toString: unreadable proxy server");
        ProxyServer server{};
        if (!CopyIn(server, reinterpret_cast<const void*>(address + offset)))
            throw std::invalid_argument("WebCore::toString: unreadable proxy server");
        AppendProxyServer(builder, server);
    }
    return MakeString(builder);
}

}
