// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyDirectiveList.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicySource.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicySourceList.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicySourceListDirective.cpp
/*
 * Copyright (C) 2011 Google, Inc. All rights reserved.
 * Copyright (C) 2013-2018 Apple Inc. All rights reserved.
 * Copyright (C) 2016-2017 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/ContentPolicyMatch.hpp"

#include "prx/libSceNKWebKit/include/PalCryptoDigestExports.hpp"
#include "prx/libSceNKWebKit/include/UrlHelpers.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <array>

namespace NKWebKit::ContentPolicy {

namespace {

using WtfAbi::StringView;

constexpr std::initializer_list<Directive> ScriptDirectives = {Directive::ScriptSource, Directive::DefaultSource};
constexpr std::initializer_list<Directive> ScriptElementDirectives = {Directive::ScriptSourceElement, Directive::ScriptSource, Directive::DefaultSource};
constexpr std::initializer_list<Directive> ScriptAttributeDirectives = {Directive::ScriptSourceAttribute, Directive::ScriptSource, Directive::DefaultSource};
constexpr std::initializer_list<Directive> StyleDirectives = {Directive::StyleSource, Directive::DefaultSource};
constexpr std::initializer_list<Directive> StyleElementDirectives = {Directive::StyleSourceElement, Directive::StyleSource, Directive::DefaultSource};
constexpr std::initializer_list<Directive> StyleAttributeDirectives = {Directive::StyleSourceAttribute, Directive::StyleSource, Directive::DefaultSource};

constexpr unsigned EscapeLength = 3;

Answer AnswerOf(bool isAllowed) {
    return isAllowed ? Answer::Allowed : Answer::Blocked;
}

int HexValue(char16_t unit) {
    if (IsDigit(unit)) return unit - '0';
    const char16_t lower = WtfAbi::ToASCIILower(unit);
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

std::optional<std::uint8_t> ReadEscape(Cursor text) {
    if (text.Remaining() < EscapeLength || !text.Skip('%')) return std::nullopt;
    const StringView digits = text.Rest();
    const int high = HexValue(WtfAbi::CodeUnitAt(digits, 0));
    const int low = HexValue(WtfAbi::CodeUnitAt(digits, 1));
    if (high < 0 || low < 0) return std::nullopt;
    return static_cast<std::uint8_t>(high << 4 | low);
}

PAL::CryptoDigest::Algorithm DigestFunction(DigestAlgorithm algorithm) {
    switch (algorithm) {
        case DigestAlgorithm::Sha256: return PAL::CryptoDigest::Algorithm::SHA_256;
        case DigestAlgorithm::Sha384: return PAL::CryptoDigest::Algorithm::SHA_384;
        default: return PAL::CryptoDigest::Algorithm::SHA_512;
    }
}

Digest DigestOf(std::string_view content, DigestAlgorithm algorithm) {
    const PAL::CryptoDigestPtr digest = _ZN3PAL12CryptoDigest6createENS0_9AlgorithmE(DigestFunction(algorithm));
    _ZN3PAL12CryptoDigest8addBytesEPKvm(digest.get(), content.data(), content.size());
    const WtfAbi::Vector<std::uint8_t> bytes = _ZN3PAL12CryptoDigest11computeHashEv(digest.get());
    return {algorithm, {bytes.begin(), bytes.end()}};
}

bool HasDigest(const SourceList& list, const Digest& digest) {
    return std::ranges::find(list.digests, digest) != list.digests.end();
}

bool HasDigestOf(const SourceList& list, std::string_view content) {
    return std::ranges::any_of(list.digests, [&](const Digest& digest) { return digest == DigestOf(content, digest.algorithm); });
}

bool HasNonce(const SourceList& list, std::u16string_view nonce) {
    while (!nonce.empty() && IsHTMLSpace(nonce.front())) nonce.remove_prefix(1);
    while (!nonce.empty() && IsHTMLSpace(nonce.back())) nonce.remove_suffix(1);
    return !nonce.empty() && std::ranges::find(list.nonces, nonce) != list.nonces.end();
}

const SourceList* FindList(const Policy& policy, std::initializer_list<Directive> directives) {
    for (const Directive directive : directives) {
        const auto found = policy.sourceLists.find(directive);
        if (found != policy.sourceLists.end()) return &found->second;
    }
    return nullptr;
}

bool IsHttpFamily(std::string_view scheme) {
    return scheme == "http" || scheme == "https";
}

bool IsUpgrade(std::string_view from, std::string_view to, bool isOwn) {
    if (from == "http" && to == "https") return true;
    if (from == "ws" && (to == "wss" || IsHttpFamily(to))) return true;
    if (from == "wss" && to == "https") return true;
    return isOwn && (to == "https" || to == "wss" || (from == "http" && to == "ws"));
}

bool IsDefaultPort(std::uint16_t port, std::string_view scheme) {
    return _ZN3WTF24isDefaultPortForProtocolEtNS_10StringViewE(port, {scheme.data(), static_cast<std::uint32_t>(scheme.size()), true});
}

bool IsSubdomain(std::string_view host, std::string_view domain) {
    return host.size() > domain.size() && host.ends_with(domain) && host[host.size() - domain.size() - 1] == '.';
}

bool MatchesHost(const Source& source, const Address& address) {
    const WebKitVersion version = ProgramWebKitVersion();
    if (!source.matchesSubdomains) return address.host == source.host;
    if (version == WebKitVersion::V616 && source.host.empty()) return true;
    if (version == WebKitVersion::V610 && address.host == source.host) return true;
    return IsSubdomain(address.host, source.host);
}

bool MayUpgradePort(const Source& source, const Address& address) {
    constexpr std::uint16_t httpPort = 80;
    constexpr std::uint16_t httpsPort = 443;
    if (ProgramWebKitVersion() != WebKitVersion::V616)
        return source.port == httpPort && (address.port ? address.port == httpsPort : address.scheme == "https");
    const bool isSecure = address.port ? address.port == httpsPort : address.scheme == "https" || address.scheme == "wss";
    const bool isUpgradable = source.port == httpPort || (source.scheme == "http" && (!source.port || source.port == httpsPort));
    return isSecure && isUpgradable;
}

bool MatchesPort(const Source& source, const Address& address) {
    if (source.matchesAnyPort || address.port == source.port || MayUpgradePort(source, address)) return true;
    if (address.port && source.port) return false;
    return IsDefaultPort(address.port ? *address.port : *source.port, address.scheme);
}

bool MatchesPath(const Source& source, const Address& address) {
    if (source.path.empty() || address.isRedirected) return true;
    return source.path.back() == '/' ? address.path.starts_with(source.path) : address.path == source.path;
}

}  // namespace

std::u16string DecodePath(const StringView& path) {
    std::u16string decoded;
    std::vector<std::uint8_t> escapedBytes;
    const auto addEscapedBytes = [&] {
        if (escapedBytes.empty()) return;
        decoded += *Decode(escapedBytes, Encoding::Utf8);
        escapedBytes.clear();
    };
    for (Cursor text(path); !text.AtEnd();) {
        const std::optional<std::uint8_t> byte = ReadEscape(text);
        if (byte) {
            escapedBytes.push_back(*byte);
            text.SkipCount(EscapeLength);
            continue;
        }
        addEscapedBytes();
        decoded.push_back(WtfAbi::CodeUnitAt(text.Rest(), 0));
        text.SkipCount(1);
    }
    addEscapedBytes();
    return decoded;
}

Address AddressOf(const WtfAbi::URL& url) {
    return {
        !url.impl || !url.impl->length,
        LowercaseAscii(_ZNK3WTF3URL8protocolEv(&url)),
        LowercaseAscii(_ZNK3WTF3URL4hostEv(&url)),
        WtfAbi::PortOf(url),
        DecodePath(_ZNK3WTF3URL4pathEv(&url)),
    };
}

void UpgradeScheme(WtfAbi::URL& url) {
    const auto replace = [&](const char* scheme, std::string_view secureScheme) {
        if (!_ZNK3WTF3URL10protocolIsEPKc(&url, scheme)) return false;
        _ZN3WTF3URL11setProtocolENS_10StringViewE(&url, {secureScheme.data(), static_cast<unsigned>(secureScheme.size()), true});
        return true;
    };
    if (!replace("http", "https")) replace("ws", "wss");
}

bool MatchesIntegrity(const WtfAbi::StringView& metadata, std::string_view content) {
    const auto digests = ReadWholeIntegrity(metadata);
    if (digests.empty()) return true;
    const auto strongest = std::ranges::max(digests, {}, &Digest::algorithm).algorithm;
    return std::ranges::find(digests, DigestOf(content, strongest)) != digests.end();
}

bool PolicySet::ChecksScriptsEarly() const {
    return std::ranges::any_of(m_policies, [](const auto& policy) {
        const SourceList* const list = FindList(*policy, ScriptElementDirectives);
        return list && list->isStrictDynamic;
    });
}

Answer PolicySet::AllowsEarlyScript(const Address& address, std::u16string_view nonce, std::string_view content) const {
    const bool isBefore616 = ProgramWebKitVersion() != WebKitVersion::V616;
    return askEnforced(ScriptElementDirectives, [&](const SourceList& list) {
        if (HasDigestOf(list, content) || HasNonce(list, nonce)) return Answer::Allowed;
        if (address.isEmpty) return AnswerOf(!isBefore616 && list.AllowsInline());
        return isBefore616 || !list.isStrictDynamic ? match(list, address) : Answer::Blocked;
    });
}

bool PolicySet::AllowsInlineScript(std::u16string_view nonce, std::string_view content) const {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return allowsInlineBefore613(ScriptDirectives, nonce, content);
    return askEnforced(ScriptElementDirectives, [&](const SourceList& list) { return AnswerOf(list.AllowsInline() || HasNonce(list, nonce) || HasDigestOf(list, content)); }) == Answer::Allowed;
}

bool PolicySet::AllowsHandler(std::string_view content) const {
    return askEnforced(ScriptAttributeDirectives, [&](const SourceList& list) { return AnswerOf(list.AllowsInline() || (list.allowsUnsafeHashes && HasDigestOf(list, content))); }) == Answer::Allowed;
}

bool PolicySet::AllowsStyleElement(std::u16string_view nonce, std::string_view content) const {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return allowsInlineBefore613(StyleDirectives, nonce, content);
    return askEnforced(StyleElementDirectives, [&](const SourceList& list) { return AnswerOf(list.AllowsInline() || HasNonce(list, nonce) || HasDigestOf(list, content)); }) == Answer::Allowed;
}

bool PolicySet::AllowsStyleAttribute(std::u16string_view nonce, std::string_view content) const {
    const bool isBefore613 = ProgramWebKitVersion() == WebKitVersion::V610;
    return askEnforced(StyleAttributeDirectives, [&](const SourceList& list) {
        if (list.AllowsInline()) return Answer::Allowed;
        return AnswerOf(!isBefore613 && (HasNonce(list, nonce) || (list.allowsUnsafeHashes && HasDigestOf(list, content))));
    }) == Answer::Allowed;
}

Answer PolicySet::AllowsScript(const Address& address, std::u16string_view nonce, std::span<const Digest> integrity) const {
    if (ChecksScriptsEarly() || bypasses(address) || allowsNonce(ScriptElementDirectives, nonce)) return Answer::Allowed;
    const WebKitVersion version = ProgramWebKitVersion();
    return askEnforced(version == WebKitVersion::V616 ? ScriptElementDirectives : ScriptDirectives, [&](const SourceList& list) {
        const bool isNamed = HasNonce(list, nonce) || (!integrity.empty() && std::ranges::all_of(integrity, [&](const Digest& digest) { return HasDigest(list, digest); }));
        return version != WebKitVersion::V610 && isNamed ? Answer::Allowed : match(list, address);
    });
}

Answer PolicySet::AllowsStyleSheet(const Address& address, std::u16string_view nonce) const {
    if (bypasses(address) || allowsNonce(StyleElementDirectives, nonce)) return Answer::Allowed;
    const bool isBefore613 = ProgramWebKitVersion() == WebKitVersion::V610;
    return askEnforced(StyleDirectives, [&](const SourceList& list) { return !isBefore613 && HasNonce(list, nonce) ? Answer::Allowed : match(list, address); });
}

Answer PolicySet::AllowsImage(const Address& address) const {
    return allowsFile(address, Directive::ImageSource, {"data"});
}

Answer PolicySet::AllowsFont(const Address& address) const {
    return allowsFile(address, Directive::FontSource, {});
}

Answer PolicySet::AllowsMedia(const Address& address) const {
    return allowsFile(address, Directive::MediaSource, {"data", "blob"});
}

Answer PolicySet::AllowsConnection(const Address& address) const {
    return allowsFile(address, Directive::ConnectSource, {});
}

Answer PolicySet::allowsFile(const Address& address, Directive directive, std::initializer_list<std::string_view> schemesOfStar) const {
    if (bypasses(address)) return Answer::Allowed;
    Answer result = Answer::Allowed;
    const bool isOfStar = std::ranges::find(schemesOfStar, address.scheme) != schemesOfStar.end();
    for (const auto& policy : m_policies) {
        if (policy->type != HeaderType::Enforce) continue;
        const SourceList* const list = FindList(*policy, {directive, Directive::DefaultSource});
        if (!list || (isOfStar && list->allowsStar && policy->sourceLists.contains(directive))) continue;
        const Answer answer = match(*list, address);
        if (answer == Answer::Blocked) return answer;
        if (answer == Answer::Unknown) result = answer;
    }
    return result;
}

bool PolicySet::BlocksMixedContent() const {
    return std::ranges::any_of(m_policies, [](const auto& policy) { return policy->type == HeaderType::Enforce && policy->Has(Directive::BlockAllMixedContent); });
}

Answer PolicySet::AllowsBase(const Address& address) const {
    if (bypasses(address)) return Answer::Allowed;
    return askEnforced({Directive::BaseURI}, [&](const SourceList& list) { return match(list, address); });
}

template<typename TCheck>
Answer PolicySet::askEnforced(Directives directives, TCheck check) const {
    Answer result = Answer::Allowed;
    for (const auto& policy : m_policies) {
        if (policy->type != HeaderType::Enforce) continue;
        const SourceList* const list = FindList(*policy, directives);
        const Answer answer = list ? check(*list) : Answer::Allowed;
        if (answer == Answer::Blocked) return answer;
        if (answer == Answer::Unknown) result = answer;
    }
    return result;
}

bool PolicySet::allowsInlineBefore613(Directives directives, std::u16string_view nonce, std::string_view content) const {
    const auto allows = [&](auto isAllowed) { return askEnforced(directives, [&](const SourceList& list) { return AnswerOf(isAllowed(list)); }) == Answer::Allowed; };
    const auto allowsDigest = [&](DigestAlgorithm algorithm) {
        const Digest digest = DigestOf(content, algorithm);
        return allows([&](const SourceList& list) { return HasDigest(list, digest); });
    };
    constexpr std::array algorithms = {DigestAlgorithm::Sha256, DigestAlgorithm::Sha384, DigestAlgorithm::Sha512};
    if (allowsNonce(directives, nonce) || (!content.empty() && std::ranges::any_of(algorithms, allowsDigest))) return true;
    return allows([](const SourceList& list) { return list.AllowsInline(); });
}

bool PolicySet::allowsNonce(Directives directives, std::u16string_view nonce) const {
    if (std::ranges::all_of(nonce, IsHTMLSpace)) return false;
    return askEnforced(directives, [&](const SourceList& list) { return AnswerOf(HasNonce(list, nonce)); }) == Answer::Allowed;
}

bool PolicySet::bypasses(const Address& address) const {
    const bool ignoresCase = ProgramWebKitVersion() != WebKitVersion::V616;
    return std::ranges::any_of(bypassingSchemes, [&](const std::string& scheme) {
        return (ignoresCase ? LowercaseAscii({scheme.data(), static_cast<unsigned>(scheme.size()), true}) : scheme) == address.scheme;
    });
}

Answer PolicySet::match(const SourceList& list, const Address& address) const {
    if (address.isEmpty || (address.scheme.empty() && ProgramWebKitVersion() == WebKitVersion::V616)) return Answer::Blocked;
    if (list.allowsStar && (IsHttpFamily(address.scheme) || address.scheme == "ws" || address.scheme == "wss")) return Answer::Allowed;

    const auto needsOwnAddress = [&](const Source& source) { return source.scheme.empty(); };
    const auto matches = [&](const Source& source) { return (ownAddress || !needsOwnAddress(source)) && matchesSource(source, address, false); };
    if (std::ranges::any_of(list.sources, matches)) return Answer::Allowed;
    if (!ownAddress) return list.allowsStar || list.allowsSelf || std::ranges::any_of(list.sources, needsOwnAddress) ? Answer::Unknown : Answer::Blocked;

    if (list.allowsStar && address.scheme == ownAddress->scheme) return Answer::Allowed;
    if (!list.allowsSelf) return Answer::Blocked;
    return AnswerOf(matchesSource({ownAddress->scheme, ownAddress->host, {}, ownAddress->port, false, false}, address, true));
}

bool PolicySet::matchesSource(const Source& source, const Address& address, bool isOwn) const {
    if (!matchesScheme(source, address, isOwn)) return false;
    const bool isSchemeOnly = source.host.empty() && !(source.matchesSubdomains && ProgramWebKitVersion() == WebKitVersion::V616);
    return isSchemeOnly || (MatchesHost(source, address) && MatchesPort(source, address) && MatchesPath(source, address));
}

bool PolicySet::matchesScheme(const Source& source, const Address& address, bool isOwn) const {
    const std::string& scheme = source.scheme.empty() ? ownAddress->scheme : source.scheme;
    if (scheme == address.scheme) return true;
    return ProgramWebKitVersion() == WebKitVersion::V616 ? IsUpgrade(scheme, address.scheme, isOwn) : scheme == "http" && IsHttpFamily(address.scheme);
}

}  // namespace NKWebKit::ContentPolicy
