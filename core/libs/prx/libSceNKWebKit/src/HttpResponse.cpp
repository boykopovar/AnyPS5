// Derived from WebKit/WebKit/Source/WebCore/platform/network/HTTPParsers.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 * Copyright (C) 2006-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. http://www.torchmobile.com/
 * Copyright (C) 2009 Google Inc. All rights reserved.
 * Copyright (C) 2011 Apple Inc. All Rights Reserved.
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

// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/ResourceResponseCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <algorithm>

namespace NKWebKit {

namespace {

constexpr std::string_view kSpace = " \t\n\v\f\r";

char Lowered(char character) {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
}

bool IsControlOrSpace(char character) {
    return static_cast<unsigned char>(character) <= ' ';
}

bool IsQuote(char character) {
    return character == '"' || character == '\'';
}

bool IsNamed(std::string_view header, std::string_view name) {
    const auto end = header.find(':');
    return end != std::string_view::npos && EqualsIgnoringAsciiCase(StripSpace(header.substr(0, end)), name);
}

}  // namespace

std::string_view StripSpace(std::string_view text) {
    const auto start = text.find_first_not_of(kSpace);
    if (start == std::string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(kSpace) - start + 1);
}

bool EqualsIgnoringAsciiCase(std::string_view text, std::string_view other) {
    return std::ranges::equal(text, other, {}, &Lowered, &Lowered);
}

std::u16string Latin1Text(std::string_view text) {
    std::u16string wide;
    wide.reserve(text.size());
    for (const char character : text) wide.push_back(static_cast<unsigned char>(character));
    return wide;
}

std::string HttpResponse::Header(std::string_view name) const {
    for (auto header = headers.rbegin(); header != headers.rend(); ++header) {
        const std::string_view line = *header;
        if (IsNamed(line, name)) return std::string(StripSpace(line.substr(line.find(':') + 1)));
    }
    return {};
}

std::string HttpResponse::JoinedHeader(std::string_view name) const {
    std::string joined;
    for (const std::string_view line : headers) {
        if (!IsNamed(line, name)) continue;
        if (!joined.empty()) joined += ", ";
        joined += StripSpace(line.substr(line.find(':') + 1));
    }
    return joined;
}

bool HttpResponse::IsRedirect() const {
    if (statusCode <= 300 || statusCode >= 400 || (statusCode >= 304 && statusCode <= 306)) return false;
    return !Header("location").empty();
}

bool HttpResponse::HasEmptyLocation() const {
    if (statusCode != 301 && statusCode != 302 && statusCode != 303 && statusCode != 307 && statusCode != 308) return false;
    const auto isLocation = [](const std::string& header) { return IsNamed(header, "location"); };
    return std::any_of(headers.begin(), headers.end(), isLocation) && Header("location").empty();
}

bool HttpResponse::IsAttachment() const {
    const auto disposition = Header("content-disposition");
    return EqualsIgnoringAsciiCase(StripSpace(std::string_view(disposition).substr(0, disposition.find(';'))), "attachment");
}

std::string HttpResponse::MimeType() const {
    const auto type = Header("content-type");
    auto name = type.substr(0, type.find_first_of(", \t;"));
    std::ranges::transform(name, name.begin(), &Lowered);
    return EncodeUtf8(Latin1Text(name));
}

std::u16string HttpResponse::Encoding() const {
    constexpr std::string_view parameter = "charset";
    const auto type = Header("content-type");
    const auto isAt = [&type, parameter](std::size_t position) { return EqualsIgnoringAsciiCase(std::string_view(type).substr(position, parameter.size()), parameter); };
    const auto skip = [&type](std::size_t position, auto&& isSkipped) {
        while (position < type.size() && isSkipped(type[position])) ++position;
        return position;
    };
    for (std::size_t position = 0; position < type.size(); ++position) {
        if (!isAt(position)) continue;
        if (position == 0) return {};
        const char previous = type[position - 1];
        position += parameter.size();
        if (!IsControlOrSpace(previous) && previous != ';') {
            --position;
            continue;
        }
        position = skip(position, &IsControlOrSpace);
        if (position >= type.size() || type[position] != '=') continue;
        const auto start = skip(position + 1, [](char character) { return IsControlOrSpace(character) || IsQuote(character); });
        const auto end = skip(start, [](char character) { return !IsControlOrSpace(character) && !IsQuote(character) && character != ';'; });
        return Latin1Text(std::string_view(type).substr(start, end - start));
    }
    return {};
}

std::u16string HttpResponse::ContentLanguage() const {
    const auto header = std::ranges::find_if(headers, [](const std::string& line) { return IsNamed(line, "content-language"); });
    if (header == headers.end()) return {};
    const auto languages = std::string_view(*header).substr(header->find(':') + 1);
    return Latin1Text(StripSpace(languages.substr(0, languages.find(','))));
}

std::string HttpResponse::ContentEncoding() const {
    for (const std::string_view header : headers) {
        if (!IsNamed(header, "content-encoding")) continue;
        auto names = header.substr(header.find(':') + 1);
        while (!names.empty()) {
            const auto end = std::min(names.find(','), names.size());
            const auto name = StripSpace(names.substr(0, end));
            if (!name.empty() && !EqualsIgnoringAsciiCase(name, "identity") && !EqualsIgnoringAsciiCase(name, "none")) return std::string(name);
            names.remove_prefix(std::min(end + 1, names.size()));
        }
    }
    return {};
}

std::optional<std::u16string> HttpResponse::SuggestedFilename() const {
    const auto disposition = Header("content-disposition");
    std::string_view rest = disposition;
    while (!rest.empty()) {
        const auto part = rest.substr(0, rest.find(';'));
        rest.remove_prefix(std::min(part.size() + 1, rest.size()));
        const auto end = part.find('=');
        if (end == std::string_view::npos || StripSpace(part.substr(0, end)) != "filename") continue;
        auto name = StripSpace(part.substr(end + 1));
        const bool isWebKit616 = ProgramWebKitVersion() == WebKitVersion::V616;
        if (name.starts_with('"') && (name.size() > 1 || !isWebKit616)) name = name.substr(1, name.size() < 2 ? 0 : name.size() - 2);
        const auto decoded = isWebKit616 ? DecodeUtf8(name.data(), name.size()) : std::nullopt;
        return decoded ? *decoded : Latin1Text(name);
    }
    return std::nullopt;
}

}  // namespace NKWebKit
