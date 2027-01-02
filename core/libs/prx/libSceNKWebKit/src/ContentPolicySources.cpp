// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicySourceList.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/ResourceCryptographicDigest.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/SubresourceIntegrity.cpp
/*
 * Copyright (C) 2011 Google, Inc. All rights reserved.
 * Copyright (C) 2013-2018 Apple Inc. All rights reserved.
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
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

#include "prx/libSceNKWebKit/src/ContentPolicyReader.hpp"
#include "prx/libSceNKWebKit/src/ContentPolicyMatch.hpp"
#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <array>
#include <limits>
#include <optional>
#include <utility>

namespace NKWebKit::ContentPolicy {

namespace {

using JsonAbi::MakeString;
using WtfAbi::EqualLettersIgnoringASCIICase;
using WtfAbi::String;
using WtfAbi::StringView;

struct DigestName {
    std::string_view text;
    DigestAlgorithm algorithm;
};

struct EncodedDigest {
    DigestAlgorithm algorithm{};
    StringView text;
    unsigned padding{};
};

constexpr auto DigestNames = std::to_array<DigestName>({
    {"sha256", DigestAlgorithm::Sha256},
    {"sha384", DigestAlgorithm::Sha384},
    {"sha512", DigestAlgorithm::Sha512},
});

bool IsDigestUnit(char16_t unit) {
    return IsNameUnit(unit) || unit == '+' || unit == '/' || unit == '_';
}

bool IsNonceUnit(char16_t unit) {
    return IsDigestUnit(unit) || unit == '=';
}

bool IsSchemeUnit(char16_t unit) {
    return IsNameUnit(unit) || unit == '+' || unit == '.';
}

bool IsPathUnit(char16_t unit) {
    return unit != '?' && unit != '#';
}

bool IsHostEnd(char16_t unit) {
    return unit == ':' || unit == '/';
}

bool IsVisibleAscii(char16_t unit) {
    return unit >= 0x21 && unit <= 0x7e;
}

template<typename TPredicate>
bool HasUnit(const StringView& text, TPredicate predicate) {
    Cursor rest(text);
    rest.SkipWhile([&](char16_t unit) { return !predicate(unit); });
    return !rest.AtEnd();
}

bool IsDecodableDigest(const StringView& encoded, unsigned padding) {
    const unsigned length = encoded.length;
    if (!length || length % 4 == 1) return false;
    if (!HasUnit(encoded, [](char16_t unit) { return unit == '+' || unit == '/'; })) return true;
    if (HasUnit(encoded, [](char16_t unit) { return unit == '-' || unit == '_'; })) return false;
    return !padding || (length + padding) % 4 == 0 || ProgramWebKitVersion() != WebKitVersion::V610;
}

std::uint8_t DigestUnitValue(char16_t unit) {
    if (unit >= 'A' && unit <= 'Z') return static_cast<std::uint8_t>(unit - 'A');
    if (unit >= 'a' && unit <= 'z') return static_cast<std::uint8_t>(unit - 'a' + 26);
    if (IsDigit(unit)) return static_cast<std::uint8_t>(unit - '0' + 52);
    return unit == '+' || unit == '-' ? 62 : 63;
}

std::optional<EncodedDigest> ReadEncodedDigest(Cursor& text) {
    for (const DigestName& name : DigestNames) {
        if (!text.SkipWord(name.text)) continue;
        if (!text.Skip('-')) return std::nullopt;
        const unsigned start = text.Position();
        text.SkipWhile(IsDigestUnit);
        const StringView encoded = text.From(start);
        const unsigned padding = text.Skip('=') + text.Skip('=');
        if (text.Position() == start) return std::nullopt;
        return EncodedDigest{name.algorithm, encoded, padding};
    }
    return std::nullopt;
}

std::optional<Digest> DecodeDigest(const EncodedDigest& encoded) {
    if (!IsDecodableDigest(encoded.text, encoded.padding)) return std::nullopt;
    Digest digest{encoded.algorithm, {}};
    std::uint32_t bits = 0;
    unsigned bitCount = 0;
    for (unsigned index = 0; index < encoded.text.length; ++index) {
        bits = bits << 6 | DigestUnitValue(WtfAbi::CodeUnitAt(encoded.text, index));
        bitCount += 6;
        if (bitCount < 8) continue;
        bitCount -= 8;
        digest.bytes.push_back(static_cast<std::uint8_t>(bits >> bitCount));
    }
    return digest;
}

std::optional<std::u16string> ReadNonce(Cursor text) {
    if (!text.SkipWord("'nonce-")) return std::nullopt;
    const unsigned start = text.Position();
    text.SkipWhile(IsNonceUnit);
    if (text.Position() == start || !text.IsAt('\'')) return std::nullopt;
    return UnitsOf(text.From(start));
}

std::optional<Digest> ReadHash(Cursor text) {
    constexpr std::size_t maximumDigestLength = 64;
    if (!text.Skip('\'')) return std::nullopt;
    const std::optional<EncodedDigest> encoded = ReadEncodedDigest(text);
    if (!encoded || !text.IsAt('\'')) return std::nullopt;
    std::optional<Digest> digest = DecodeDigest(*encoded);
    if (digest && digest->bytes.size() > maximumDigestLength) return std::nullopt;
    return digest;
}

bool IsScheme(Cursor text) {
    if (!text.SkipOne(IsLetter)) return false;
    text.SkipWhile(IsSchemeUnit);
    return text.AtEnd();
}

std::optional<StringView> ReadHost(Cursor text, Source& source) {
    if (text.AtEnd()) return std::nullopt;
    if (text.Skip('*')) {
        source.matchesSubdomains = true;
        if (text.AtEnd()) return text.Rest();
        if (!text.Skip('.')) return std::nullopt;
    }
    const StringView host = text.Rest();
    while (!text.AtEnd()) {
        if (!text.SkipOne(IsNameUnit)) return std::nullopt;
        text.SkipWhile(IsNameUnit);
        if (!text.AtEnd() && !text.Skip('.')) return std::nullopt;
    }
    source.host = LowercaseAscii(host);
    return host;
}

bool ReadPort(Cursor text, Source& source) {
    if (text.Remaining() == 1 && text.IsAt('*')) {
        source.matchesAnyPort = true;
        return true;
    }
    if (text.AtEnd()) return false;
    unsigned port = 0;
    while (text.SkipOne(IsDigit)) {
        port = port * 10 + (WtfAbi::CodeUnitAt(text.From(text.Position() - 1), 0) - '0');
        if (port > std::numeric_limits<std::uint16_t>::max()) return false;
    }
    source.port = static_cast<std::uint16_t>(port);
    return text.AtEnd() && (port || ProgramWebKitVersion() == WebKitVersion::V610);
}

class SourceReader {
public:
    SourceReader(const String& directiveName, IPolicyHost& host)
        : m_directiveName(directiveName), m_host(host) {}

    SourceList Read(const StringView& value) {
        Cursor text(value);
        if (isNone(text)) return {};
        for (text.SkipWhile(IsSpace); !text.AtEnd(); text.SkipWhile(IsSpace)) {
            const unsigned start = text.Position();
            text.SkipWhile(IsNotSpace);
            readSource(text.From(start));
        }
        return std::move(m_list);
    }

private:
    static bool isNone(Cursor text) {
        text.SkipWhile(IsSpace);
        if (!text.SkipWord("'none'")) return false;
        text.SkipWhile(IsSpace);
        return text.AtEnd();
    }

    void readSource(const StringView& expression) {
        const Cursor text(expression);
        if (std::optional<std::u16string> nonce = ReadNonce(text)) {
            m_list.nonces.push_back(std::move(*nonce));
            return;
        }
        if (std::optional<Digest> digest = ReadHash(text)) {
            m_list.digests.push_back(std::move(*digest));
            return;
        }
        Source source;
        const std::optional<StringView> host = readExpression(text, source);
        if (!host) {
            const char* const note = EqualLettersIgnoringASCIICase(expression, "'none'") ? " Note that 'none' has no effect unless it is the only expression in the source list." : "";
            m_host.AddConsoleMessage(MakeString({"The source list for Content Security Policy directive '", m_directiveName, "' contains an invalid source: '", StringOf(expression), "'. It will be ignored.", note}));
            return;
        }
        if (IsReportedAsSource(*host)) {
            const String name = StringOf(*host);
            m_host.AddConsoleMessage(MakeString({"The Content Security Policy directive '", m_directiveName, "' contains '", name, "' as a source expression. Did you mean '", m_directiveName, " ...; ", name, "...' (note the semicolon)?"}));
        }
        if (!source.scheme.empty() || !source.host.empty()) m_list.sources.push_back(std::move(source));
    }

    std::optional<StringView> readExpression(Cursor text, Source& source) {
        const StringView noHost{};
        if (text.SkipWord("'none'")) return std::nullopt;
        if (text.Remaining() == 1 && text.IsAt('*')) {
            m_list.allowsStar = true;
            return noHost;
        }

        const bool hasLaterKeywords = ProgramWebKitVersion() != WebKitVersion::V610;
        if (hasLaterKeywords && text.SkipWord("'strict-dynamic'") && mayBeStrictDynamic()) {
            m_list.isStrictDynamic = true;
            m_list.allowsSelf = false;
            m_list.hasUnsafeInline = false;
            return noHost;
        }
        if (text.SkipWord("'self'")) {
            m_list.allowsSelf = !m_list.isStrictDynamic;
            return noHost;
        }
        if (text.SkipWord("'unsafe-inline'")) {
            m_list.hasUnsafeInline = !m_list.isStrictDynamic;
            return noHost;
        }
        if (text.SkipWord("'unsafe-eval'")) return noHost;
        if (hasLaterKeywords && text.SkipWord("'unsafe-hashes'")) {
            m_list.allowsUnsafeHashes = true;
            return noHost;
        }
        if (hasLaterKeywords && text.SkipWord("'report-sample'")) return noHost;
        if (m_list.isStrictDynamic) return noHost;
        return readAddress(text, source);
    }

    std::optional<StringView> readAddress(Cursor text, Source& source) {
        const auto isNotHostEnd = [](char16_t unit) { return !IsHostEnd(unit); };
        unsigned hostStart = text.Position();
        text.SkipWhile(isNotHostEnd);

        if (text.IsAt(':') && (text.Remaining() == 1 || text.IsAt('/', 1))) {
            const StringView scheme = text.From(hostStart);
            if (!IsScheme(Cursor(scheme))) return std::nullopt;
            source.scheme = LowercaseAscii(scheme);
            text.Skip(':');
            if (text.AtEnd()) return StringView{};
            if (!text.Skip('/') || !text.Skip('/') || text.AtEnd()) return std::nullopt;
            hostStart = text.Position();
            text.SkipWhile(isNotHostEnd);
        }

        const std::optional<StringView> host = ReadHost(Cursor(text.From(hostStart)), source);
        if (!host) return std::nullopt;
        if (text.Skip(':')) {
            const unsigned portStart = text.Position();
            text.SkipUntil('/');
            if (!ReadPort(Cursor(text.From(portStart)), source)) return std::nullopt;
        }
        source.path = readPath(text);
        return host;
    }

    std::u16string readPath(Cursor text) {
        const StringView written = text.Rest();
        const unsigned start = text.Position();
        text.SkipWhile(IsPathUnit);
        if (!text.AtEnd()) {
            const char* const note = text.IsAt('?') ? "The query component, including the '?', will be ignored." : "The fragment identifier, including the '#', will be ignored.";
            m_host.AddConsoleMessage(MakeString({"The source list for Content Security Policy directive '", m_directiveName, "' contains a source with an invalid path: '", StringOf(written), "'. ", note}));
        }
        return DecodePath(text.From(start));
    }

    bool mayBeStrictDynamic() const {
        const auto isNamed = [&](std::string_view name) { return WtfAbi::EqualsLiteral(m_directiveName.impl, name); };
        return isNamed("script-src") || isNamed("script-src-elem") || (ProgramWebKitVersion() == WebKitVersion::V616 && isNamed("default-src"));
    }

    const String& m_directiveName;
    IPolicyHost& m_host;
    SourceList m_list;
};

}  // namespace

SourceList ReadSources(const String& directiveName, const StringView& value, IPolicyHost& host) {
    return SourceReader(directiveName, host).Read(value);
}

std::vector<Digest> ReadWholeIntegrity(const StringView& metadata) {
    std::vector<Digest> digests;
    Cursor text(metadata);
    for (text.SkipWhile(IsHTMLSpace); !text.AtEnd(); text.SkipWhile(IsHTMLSpace)) {
        std::optional<EncodedDigest> encoded = ReadEncodedDigest(text);
        if (encoded && text.Skip('?')) text.SkipWhile(IsVisibleAscii);
        const unsigned end = text.Position();
        text.SkipWhile(IsNotHTMLSpace);
        if (!encoded || text.Position() != end) continue;
        digests.push_back(DecodeDigest(*encoded).value_or(Digest{encoded->algorithm, {}}));
    }
    return digests;
}

std::vector<Digest> ReadIntegrity(const StringView& metadata) {
    auto digests = ReadWholeIntegrity(metadata);
    std::erase_if(digests, [](const Digest& digest) { return digest.bytes.empty(); });
    return digests;
}

}  // namespace NKWebKit::ContentPolicy
