// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/UserContentURLPattern.cpp
/*
 * Copyright (C) 2009-2017 Apple Inc. All rights reserved.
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
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/UserContentURLPatternExports.hpp"
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace {

bool EqualLettersIgnoringASCIICase(std::u16string_view a, std::u16string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t index = 0; index < a.size(); ++index) {
        char16_t ca = a[index];
        char16_t cb = b[index];
        if (ca >= u'A' && ca <= u'Z') ca = static_cast<char16_t>(ca - u'A' + u'a');
        if (cb >= u'A' && cb <= u'Z') cb = static_cast<char16_t>(cb - u'A' + u'a');
        if (ca != cb) return false;
    }
    return true;
}

NKWebKit::Retained<NKWebKit::UserContentURLPattern> Parse(std::u16string_view pattern) {
    auto result = NKWebKit::Make<NKWebKit::UserContentURLPattern>();
    const auto schemeEnd = pattern.find(u"://");
    if (schemeEnd == std::u16string_view::npos) return result;
    result->scheme = std::u16string(pattern.substr(0, schemeEnd));
    const bool fileScheme = EqualLettersIgnoringASCIICase(result->scheme, u"file");
    const auto hostStart = schemeEnd + 3;
    if (!fileScheme && hostStart >= pattern.size()) return result;
    const auto pathStart = pattern.find(u'/', hostStart);
    if (pathStart == std::u16string_view::npos) return result;
    result->host = std::u16string(pattern.substr(hostStart, pathStart - hostStart));
    if (result->host == u"*") {
        result->host.clear();
        result->matchSubdomains = true;
    } else if (result->host.starts_with(u"*.")) {
        result->host.erase(0, 2);
        result->matchSubdomains = true;
    } else if (fileScheme && EqualLettersIgnoringASCIICase(result->host, u"localhost")) {
        result->host.clear();
    }
    if (result->host.find(u'*') != std::u16string::npos) return result;
    result->path = std::u16string(pattern.substr(pathStart));
    result->valid = true;
    return result;
}

bool WildcardMatchesPath(std::u16string_view pattern, std::u16string_view path) {
    std::size_t pIndex = 0;
    std::size_t pathIndex = 0;
    std::size_t starP = std::u16string_view::npos;
    std::size_t starPath = 0;
    while (pathIndex < path.size()) {
        if (pIndex < pattern.size() && pattern[pIndex] == u'*') {
            starP = pIndex++;
            starPath = pathIndex;
        } else if (pIndex < pattern.size() && pattern[pIndex] == path[pathIndex]) {
            ++pIndex;
            ++pathIndex;
        } else if (starP != std::u16string_view::npos) {
            pIndex = starP + 1;
            pathIndex = ++starPath;
        } else {
            return false;
        }
    }
    while (pIndex < pattern.size() && pattern[pIndex] == u'*') ++pIndex;
    return pIndex == pattern.size();
}

std::u16string Units(const NKWebKit::WtfAbi::StringView& view) {
    std::u16string text;
    text.reserve(view.length);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    return text;
}

bool MatchesHost(std::u16string_view host, std::u16string_view pattern, bool subdomains) {
    if (EqualLettersIgnoringASCIICase(host, pattern)) return true;
    if (!subdomains) return false;
    if (pattern.empty()) return true;
    if (host.size() <= pattern.size()) return false;
    const auto start = host.size() - pattern.size();
    return host[start - 1] == u'.' && EqualLettersIgnoringASCIICase(host.substr(start), pattern);
}

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;
using Pattern = NKWebKit::WtfAbi::UserContentURLPattern;

template<typename T>
T ReadPatternValue(const void* source) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    if (!source || !GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        throw std::invalid_argument("unreadable URL pattern field");
    return value;
}

String CopyPatternString(const StringImpl* source) {
    if (!source) return {};
    const auto header = ReadPatternValue<StringImpl>(source);
    const bool narrow = header.hashAndFlags & 4;
    const auto bytes = header.length * (narrow ? sizeof(unsigned char) : sizeof(char16_t));
    if (bytes) {
        if (!header.data) throw std::invalid_argument("null URL pattern text");
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(header.data, bytes);
        if (!GuestReadable_nid_no_patch(header.data, bytes))
            throw std::invalid_argument("unreadable URL pattern text");
    }
    void* data;
    String copy(NKWebKit::WtfAbi::TryCreateUninitialized(header.length, narrow, data));
    if (!copy.impl) throw std::bad_alloc();
    if (bytes && !GuestCopyIn_nid_no_patch(data, header.data, bytes))
        throw std::invalid_argument("unreadable URL pattern text");
    return copy;
}

std::u16string PatternText(const String& field) {
    const auto copy = CopyPatternString(ReadPatternValue<StringImpl*>(&field));
    return Units(NKWebKit::WtfAbi::ViewOf(copy.impl));
}

void CheckPatternStorage(const Pattern* self) {
    if (!self || reinterpret_cast<std::uintptr_t>(self) % alignof(Pattern))
        throw std::invalid_argument("invalid URL pattern");
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(self, sizeof(Pattern));
    if (!GuestReadable_nid_no_patch(self, sizeof(Pattern)))
        throw std::invalid_argument("unreadable URL pattern");
}

void CheckStringOwners(const Pattern& pattern) {
    StringImpl* owners[] = {pattern.scheme.impl, pattern.host.impl, pattern.path.impl};
    for (auto* owner : owners) {
        if (!owner) continue;
        const auto header = ReadPatternValue<StringImpl>(owner);
        const auto references = std::count(std::begin(owners), std::end(owners), owner);
        if (reinterpret_cast<std::uintptr_t>(owner) % alignof(StringImpl) ||
            header.refCount < 2u * references || !GuestWritable_nid_no_patch(owner, sizeof(unsigned)))
            throw std::invalid_argument("invalid URL pattern string owner");
    }
}

bool MatchesURL(const NKWebKit::UserContentURLPattern* pattern, const NKWebKit::URL* url) {
    if (!pattern || !pattern->valid || !url) return false;
    const NKWebKit::WtfAbi::String input = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(url->text.c_str()));
    const NKWebKit::WtfAbi::URL base{};
    NKWebKit::WtfAbi::URL parsed{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&parsed, &base, &input, nullptr);
    const NKWebKit::WtfAbi::String owner(parsed.impl);
    if (!(parsed.bits & 1)) return false;
    const std::u16string urlScheme = Units(_ZNK3WTF3URL8protocolEv(&parsed));
    const std::u16string urlHost = Units(_ZNK3WTF3URL4hostEv(&parsed));
    const std::u16string urlPath = Units(_ZNK3WTF3URL4pathEv(&parsed));
    if (pattern->scheme == u"*") {
        if (urlScheme != u"http" && urlScheme != u"https") return false;
    } else if (!EqualLettersIgnoringASCIICase(urlScheme, pattern->scheme)) {
        return false;
    }
    if (!MatchesHost(urlHost, pattern->host, pattern->matchSubdomains)) return false;
    return WildcardMatchesPath(pattern->path, urlPath);
}

}

extern "C" {
bool APS5_VABI _ZN7WebCore21UserContentURLPattern5parseERKN3WTF6StringE(Pattern* self, const String* input) {
    CheckPatternStorage(self);
    const auto source = CopyPatternString(ReadPatternValue<StringImpl*>(input));
    const auto text = Units(NKWebKit::WtfAbi::ViewOf(source.impl));
    const auto separator = text.find(u"://");
    if (separator == std::u16string::npos) return false;

    const GuestArena::HostWrite write(self, sizeof(Pattern));
    if (!write.Open() || !GuestWritable_nid_no_patch(self, sizeof(Pattern)))
        throw std::invalid_argument("unwritable URL pattern");
    CheckStringOwners(*self);
    const auto slice = [&](std::u16string_view part) {
        const auto start = static_cast<unsigned>(part.data() - text.data());
        return _ZN3WTF10StringImpl9substringEjj(source.impl, start, static_cast<unsigned>(part.size()));
    };

    const std::u16string_view pattern(text);
    const auto scheme = pattern.substr(0, separator);
    self->scheme = slice(scheme);
    auto path = pattern.substr(separator + 3);
    if (path.empty()) return false;
    if (!EqualLettersIgnoringASCIICase(scheme, u"file")) {
        const auto slash = path.find(u'/');
        if (slash == std::u16string_view::npos) return false;
        auto host = path.substr(0, slash);
        self->matchSubdomains = host == u"*" || host.starts_with(u"*.");
        if (self->matchSubdomains) host.remove_prefix(host.size() == 1 ? 1 : 2);
        self->host = slice(host);
        if (host.find(u'*') != std::u16string_view::npos) return false;
        path.remove_prefix(slash);
    }
    self->path = slice(path);
    return true;
}

bool APS5_VABI _ZNK7WebCore21UserContentURLPattern7matchesERKN3WTF3URLE(const Pattern* self, const URL* url) {
    CheckPatternStorage(self);
    if (ReadPatternValue<unsigned char>(&self->invalid)) return false;
    auto parsed = ReadPatternValue<URL>(url);
    const auto owner = CopyPatternString(parsed.impl);
    parsed.impl = owner.impl;
    const auto scheme = PatternText(self->scheme);
    if (scheme != u"*" && !EqualLettersIgnoringASCIICase(Units(_ZNK3WTF3URL8protocolEv(&parsed)), scheme)) return false;
    if (!EqualLettersIgnoringASCIICase(scheme, u"file") &&
        !MatchesHost(Units(_ZNK3WTF3URL4hostEv(&parsed)), PatternText(self->host), ReadPatternValue<unsigned char>(&self->matchSubdomains)))
        return false;
    return WildcardMatchesPath(PatternText(self->path), Units(_ZNK3WTF3URL4pathEv(&parsed)));
}

const void* APS5_VABI WKUserContentURLPatternCreate(const void* patternRef) {
    return NKWebKit::ToRef(Parse(NKWebKit::Cast<NKWebKit::String>(patternRef, __func__)->characters));
}

const void* APS5_VABI WKUserContentURLPatternCopyScheme(const void* urlPatternRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(NKWebKit::Cast<NKWebKit::UserContentURLPattern>(urlPatternRef, __func__)->scheme));
}

const void* APS5_VABI WKUserContentURLPatternCopyHost(const void* urlPatternRef) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(NKWebKit::Cast<NKWebKit::UserContentURLPattern>(urlPatternRef, __func__)->host));
}

bool APS5_VABI WKUserContentURLPatternIsValid(const void* urlPatternRef) {
    return NKWebKit::Cast<NKWebKit::UserContentURLPattern>(urlPatternRef, __func__)->valid;
}

bool APS5_VABI WKUserContentURLPatternMatchesSubdomains(const void* urlPatternRef) {
    return NKWebKit::Cast<NKWebKit::UserContentURLPattern>(urlPatternRef, __func__)->matchSubdomains;
}

bool APS5_VABI WKUserContentURLPatternMatchesURL(const void* urlPatternRef, const void* urlRef) {
    return MatchesURL(NKWebKit::Cast<NKWebKit::UserContentURLPattern>(urlPatternRef, __func__), NKWebKit::Cast<NKWebKit::URL>(urlRef, __func__));
}
}
