// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicySourceList.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/ResourceCryptographicDigest.cpp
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
#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <limits>
#include <optional>

namespace NKWebKit::ContentPolicy {

namespace {

using JsonAbi::MakeString;
using WtfAbi::EqualLettersIgnoringASCIICase;
using WtfAbi::String;
using WtfAbi::StringView;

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

template<typename TPredicate>
bool HasUnit(const StringView& text, TPredicate predicate) {
    Cursor rest(text);
    rest.SkipWhile([&](char16_t unit) { return !predicate(unit); });
    return !rest.AtEnd();
}

bool IsDecodableDigest(const StringView& encoded, unsigned padding) {
    constexpr unsigned maximumDigestLength = 64;
    const unsigned length = encoded.length;
    if (!length || length % 4 == 1 || length - (length + 3) / 4 > maximumDigestLength) return false;
    if (!HasUnit(encoded, [](char16_t unit) { return unit == '+' || unit == '/'; })) return true;
    if (HasUnit(encoded, [](char16_t unit) { return unit == '-' || unit == '_'; })) return false;
    return !padding || (length + padding) % 4 == 0 || ProgramWebKitVersion() != WebKitVersion::V610;
}

bool IsNonceSource(Cursor text) {
    if (!text.SkipWord("'nonce-")) return false;
    const unsigned start = text.Position();
    text.SkipWhile(IsNonceUnit);
    return text.Position() != start && text.IsAt('\'');
}

bool IsHashSource(Cursor text) {
    if (!text.Skip('\'') || !(text.SkipWord("sha256") || text.SkipWord("sha384") || text.SkipWord("sha512")) || !text.Skip('-')) return false;
    const unsigned start = text.Position();
    text.SkipWhile(IsDigestUnit);
    const StringView encoded = text.From(start);
    const unsigned padding = text.Skip('=') + text.Skip('=');
    return IsDecodableDigest(encoded, padding) && text.IsAt('\'');
}

bool IsScheme(Cursor text) {
    if (!text.SkipOne(IsLetter)) return false;
    text.SkipWhile(IsSchemeUnit);
    return text.AtEnd();
}

std::optional<StringView> ReadHost(Cursor text) {
    if (text.AtEnd()) return std::nullopt;
    if (text.Skip('*')) {
        if (text.AtEnd()) return text.Rest();
        if (!text.Skip('.')) return std::nullopt;
    }
    const StringView host = text.Rest();
    while (!text.AtEnd()) {
        if (!text.SkipOne(IsNameUnit)) return std::nullopt;
        text.SkipWhile(IsNameUnit);
        if (!text.AtEnd() && !text.Skip('.')) return std::nullopt;
    }
    return host;
}

bool IsPort(Cursor text) {
    if (text.Remaining() == 1 && text.IsAt('*')) return true;
    if (text.AtEnd()) return false;
    unsigned port = 0;
    while (text.SkipOne(IsDigit)) {
        port = port * 10 + (WtfAbi::CodeUnitAt(text.From(text.Position() - 1), 0) - '0');
        if (port > std::numeric_limits<std::uint16_t>::max()) return false;
    }
    return text.AtEnd() && (port || ProgramWebKitVersion() == WebKitVersion::V610);
}

class SourceReader {
public:
    SourceReader(const String& directiveName, IPolicyHost& host)
        : m_directiveName(directiveName), m_host(host) {}

    void Read(const StringView& value) {
        Cursor text(value);
        if (isNone(text)) return;
        for (text.SkipWhile(IsSpace); !text.AtEnd(); text.SkipWhile(IsSpace)) {
            const unsigned start = text.Position();
            text.SkipWhile(IsNotSpace);
            readSource(text.From(start));
        }
    }

private:
    static bool isNone(Cursor text) {
        text.SkipWhile(IsSpace);
        if (!text.SkipWord("'none'")) return false;
        text.SkipWhile(IsSpace);
        return text.AtEnd();
    }

    void readSource(const StringView& source) {
        const Cursor text(source);
        if (IsNonceSource(text) || IsHashSource(text)) return;
        const std::optional<StringView> host = readExpression(text);
        if (!host) {
            const char* const note = EqualLettersIgnoringASCIICase(source, "'none'") ? " Note that 'none' has no effect unless it is the only expression in the source list." : "";
            m_host.AddConsoleMessage(MakeString({"The source list for Content Security Policy directive '", m_directiveName, "' contains an invalid source: '", StringOf(source), "'. It will be ignored.", note}));
        } else if (IsReportedAsSource(*host)) {
            const String name = StringOf(*host);
            m_host.AddConsoleMessage(MakeString({"The Content Security Policy directive '", m_directiveName, "' contains '", name, "' as a source expression. Did you mean '", m_directiveName, " ...; ", name, "...' (note the semicolon)?"}));
        }
    }

    std::optional<StringView> readExpression(Cursor text) {
        const StringView noHost{};
        if (text.SkipWord("'none'")) return std::nullopt;
        if (text.Remaining() == 1 && text.IsAt('*')) return noHost;

        const bool hasLaterKeywords = ProgramWebKitVersion() != WebKitVersion::V610;
        if (hasLaterKeywords && text.SkipWord("'strict-dynamic'") && isScriptDirective()) {
            m_isStrictDynamic = true;
            return noHost;
        }
        if (text.SkipWord("'self'") || text.SkipWord("'unsafe-inline'") || text.SkipWord("'unsafe-eval'")) return noHost;
        if (hasLaterKeywords && (text.SkipWord("'unsafe-hashes'") || text.SkipWord("'report-sample'"))) return noHost;
        if (m_isStrictDynamic) return noHost;
        return readAddress(text);
    }

    std::optional<StringView> readAddress(Cursor text) {
        const auto isNotHostEnd = [](char16_t unit) { return !IsHostEnd(unit); };
        unsigned hostStart = text.Position();
        text.SkipWhile(isNotHostEnd);

        if (text.IsAt(':') && (text.Remaining() == 1 || text.IsAt('/', 1))) {
            if (!IsScheme(Cursor(text.From(hostStart)))) return std::nullopt;
            text.Skip(':');
            if (text.AtEnd()) return StringView{};
            if (!text.Skip('/') || !text.Skip('/') || text.AtEnd()) return std::nullopt;
            hostStart = text.Position();
            text.SkipWhile(isNotHostEnd);
        }

        const std::optional<StringView> host = ReadHost(Cursor(text.From(hostStart)));
        if (!host) return std::nullopt;
        if (text.Skip(':')) {
            const unsigned portStart = text.Position();
            text.SkipUntil('/');
            if (!IsPort(Cursor(text.From(portStart)))) return std::nullopt;
        }
        checkPath(text);
        return host;
    }

    void checkPath(Cursor text) {
        const StringView path = text.Rest();
        text.SkipWhile(IsPathUnit);
        if (text.AtEnd()) return;
        const char* const note = text.IsAt('?') ? "The query component, including the '?', will be ignored." : "The fragment identifier, including the '#', will be ignored.";
        m_host.AddConsoleMessage(MakeString({"The source list for Content Security Policy directive '", m_directiveName, "' contains a source with an invalid path: '", StringOf(path), "'. ", note}));
    }

    bool isScriptDirective() const {
        return WtfAbi::EqualsLiteral(m_directiveName.impl, "script-src") || WtfAbi::EqualsLiteral(m_directiveName.impl, "script-src-elem");
    }

    const String& m_directiveName;
    IPolicyHost& m_host;
    bool m_isStrictDynamic{};
};

}  // namespace

void ReadSources(const String& directiveName, const StringView& value, IPolicyHost& host) {
    SourceReader(directiveName, host).Read(value);
}

}  // namespace NKWebKit::ContentPolicy
