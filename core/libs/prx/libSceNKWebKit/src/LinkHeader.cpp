// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/LinkHeader.cpp
/*
 * Copyright 2015 The Chromium Authors. All rights reserved.
 * Copyright (C) 2016 Akamai Technologies Inc. All rights reserved.
 * Copyright (C) 2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/LinkHeader.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"

#include <algorithm>
#include <iterator>
#include <optional>

namespace NKWebKit {

namespace {

constexpr std::u16string_view kKnownNames[] = {u"rel", u"anchor", u"crossorigin", u"title", u"media", u"type", u"rev", u"hreflang", u"as", u"imagesrcset", u"imagesizes"};
constexpr std::u16string_view kNamesFrom616[] = {u"nonce", u"referrerpolicy", u"fetchpriority"};

bool IsBlank(char16_t unit) {
    return unit == u' ' || unit == u'\t';
}

bool IsValueEnd(char16_t unit) {
    return unit == u';' || unit == u',';
}

bool IsNameUnit(char16_t unit) {
    return (unit >= u'^' && unit <= u'z') || (unit >= u'A' && unit <= u'Z') || (unit >= u'0' && unit <= u'9') || (unit >= u'!' && unit <= u'$') || unit == u'&' || unit == u'+' || unit == u'-' || unit == u'.';
}

bool IsKnown(std::u16string_view name) {
    if (std::ranges::find(kKnownNames, name) != std::end(kKnownNames)) return true;
    return ProgramWebKitVersion() == WebKitVersion::V616 && std::ranges::find(kNamesFrom616, name) != std::end(kNamesFrom616);
}

class HeaderReader {
public:
    explicit HeaderReader(std::u16string_view text) : text(text) {}

    bool AtEnd() const { return position == text.size(); }

    std::optional<HeaderLink> Next() {
        HeaderLink link;
        const bool isValid = readAddress(link) && readParameters(link);
        while (!AtEnd() && !skip(u',')) ++position;
        return isValid ? std::optional(std::move(link)) : std::nullopt;
    }

private:
    bool skip(char16_t unit) {
        if (AtEnd() || text[position] != unit) return false;
        ++position;
        return true;
    }

    template<typename TCheck>
    std::u16string_view takeWhile(TCheck isTaken) {
        const auto start = position;
        while (!AtEnd() && isTaken(text[position])) ++position;
        return text.substr(start, position - start);
    }

    bool readAddress(HeaderLink& link) {
        takeWhile(IsBlank);
        if (!skip(u'<')) return false;
        takeWhile(IsBlank);
        link.address = takeWhile([](char16_t unit) { return unit != u'>'; });
        return skip(u'>');
    }

    bool readParameters(HeaderLink& link) {
        while (!AtEnd()) {
            takeWhile(IsBlank);
            if (!skip(u';')) return AtEnd() || text[position] == u',';
            takeWhile(IsBlank);
            if (AtEnd() || text[position] == u',') return true;
            const auto name = Lowered(takeWhile(IsNameUnit));
            takeWhile(IsBlank);
            const bool hasValue = skip(u'=');
            takeWhile(IsBlank);
            if (!hasValue && (IsKnown(name) || !(AtEnd() || IsValueEnd(text[position])))) return false;
            std::u16string_view value;
            if (!readValue(value) && IsKnown(name)) return false;
            if (!set(link, name, value)) return false;
        }
        return true;
    }

    bool readValue(std::u16string_view& value) {
        const auto start = position;
        const char16_t quote = AtEnd() ? u'\0' : text[position];
        const bool isQuoted = quote == u'"' || quote == u'\'';
        bool isClosed = false;
        if (isQuoted) {
            ++position;
            while (!isClosed && !AtEnd()) {
                takeWhile([quote](char16_t unit) { return unit != quote; });
                const bool isEscaped = text[position - 1] == u'\\';
                isClosed = skip(quote) && !isEscaped;
            }
        } else {
            takeWhile([](char16_t unit) { return !IsBlank(unit) && !IsValueEnd(unit); });
        }
        const auto end = position;
        takeWhile(IsBlank);
        if ((!isClosed && start == end) || !(AtEnd() || IsValueEnd(text[position]))) return false;
        value = text.substr(start + isQuoted, end - start - isQuoted - isClosed);
        return !isQuoted || isClosed;
    }

    static bool set(HeaderLink& link, std::u16string_view name, std::u16string_view value) {
        if (name == u"anchor") return false;
        if (name == u"rel" && !link.hasRelation) {
            link.relation = value;
            link.hasRelation = true;
        } else if (name == u"crossorigin") {
            link.crossOrigin = value;
            link.isCrossOrigin = true;
        } else if (name == u"as") {
            link.destination = value;
        } else if (name == u"type") {
            link.mimeType = value;
        } else if (name == u"media") {
            link.media = value;
        } else if (name == u"nonce" && IsKnown(name)) {
            link.nonce = value;
        } else if (name == u"referrerpolicy" && IsKnown(name)) {
            link.referrerPolicy = value;
        }
        return true;
    }

    std::u16string_view text;
    std::size_t position = 0;
};

}  // namespace

std::vector<HeaderLink> ReadLinkHeader(std::u16string_view header) {
    std::vector<HeaderLink> links;
    for (HeaderReader reader(header); !reader.AtEnd();) {
        if (auto link = reader.Next(); link && !link->address.empty() && !link->relation.empty()) links.push_back(std::move(*link));
    }
    return links;
}

}  // namespace NKWebKit
