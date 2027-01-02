// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/TextResourceDecoder.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/parser/HTMLMetaCharsetParser.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/PAL/pal/text/TextCodecLatin1.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/PAL/pal/text/TextCodecUTF8.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/PAL/pal/text/TextCodecUTF16.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/html/parser/HTMLMetaCharsetParser.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/text/TextCodecUTF8.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/text/TextCodecUTF16.cpp
/*
    Copyright (C) 1999 Lars Knoll (knoll@mpi-hd.mpg.de)
    Copyright (C) 2003-2017 Apple Inc. All rights reserved.
    Copyright (C) 2005, 2006, 2007 Alexey Proskuryakov (ap@nypop.com)

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    along with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/
/*
 * Copyright (C) 2010 Google Inc. All Rights Reserved.
 * Copyright (C) 2015-2017 Apple Inc. All rights reserved.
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
/*
 * Copyright (C) 2004-2017 Apple Inc. All rights reserved.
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
/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/HtmlTokenizer.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace NKWebKit {

namespace {

using namespace std::string_view_literals;

constexpr char16_t kReplacement = 0xfffd;
constexpr std::size_t kNotFound = std::u16string_view::npos;
constexpr std::size_t kUnconditionallyCheckedLength = 1024;
constexpr std::size_t kShortestDeclaration = 8;
constexpr std::size_t kLongestMark = 3;

constexpr std::array<char16_t, 32> kWindows1252 = {
    0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
    0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178,
};

struct EncodingName {
    std::u16string_view name;
    Encoding encoding;
};

constexpr EncodingName kEncodingNames[] = {
    {u"windows-1252", Encoding::Windows1252}, {u"ansi_x3.4-1968", Encoding::Windows1252}, {u"ascii", Encoding::Windows1252},
    {u"cp1252", Encoding::Windows1252}, {u"cp819", Encoding::Windows1252}, {u"csisolatin1", Encoding::Windows1252},
    {u"ibm819", Encoding::Windows1252}, {u"iso-8859-1", Encoding::Windows1252}, {u"iso-ir-100", Encoding::Windows1252},
    {u"iso8859-1", Encoding::Windows1252}, {u"iso88591", Encoding::Windows1252}, {u"iso_8859-1", Encoding::Windows1252},
    {u"iso_8859-1:1987", Encoding::Windows1252}, {u"l1", Encoding::Windows1252}, {u"latin1", Encoding::Windows1252},
    {u"us-ascii", Encoding::Windows1252}, {u"x-cp1252", Encoding::Windows1252},
    {u"utf-8", Encoding::Utf8}, {u"utf8", Encoding::Utf8}, {u"unicode-1-1-utf-8", Encoding::Utf8}, {u"unicode11utf8", Encoding::Utf8},
    {u"unicode20utf8", Encoding::Utf8}, {u"x-unicode20utf8", Encoding::Utf8},
    {u"utf-16le", Encoding::Utf16LittleEndian}, {u"utf-16", Encoding::Utf16LittleEndian}, {u"iso-10646-ucs-2", Encoding::Utf16LittleEndian},
    {u"ucs-2", Encoding::Utf16LittleEndian}, {u"unicode", Encoding::Utf16LittleEndian}, {u"csunicode", Encoding::Utf16LittleEndian},
    {u"unicodefeff", Encoding::Utf16LittleEndian},
    {u"utf-16be", Encoding::Utf16BigEndian}, {u"unicodefffe", Encoding::Utf16BigEndian},
};

constexpr std::u16string_view kReplacedEncodings[] = {u"csiso2022kr", u"hz-gb-2312", u"iso-2022-cn", u"iso-2022-cn-ext", u"iso-2022-kr", u"replacement"};
constexpr std::u16string_view kHeadElements[] = {u"base", u"link", u"meta", u"noscript", u"object", u"script", u"style", u"title"};
constexpr std::u16string_view kRawTextElements[] = {u"iframe", u"noembed", u"noframes", u"style", u"xmp"};

bool IsSpace(char16_t character) {
    return character == u' ' || (character >= u'\t' && character <= u'\r' && character != u'\v');
}

std::u16string Lowered(std::u16string_view text) {
    std::u16string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
        [](char16_t character) { return character >= u'A' && character <= u'Z' ? static_cast<char16_t>(character + (u'a' - u'A')) : character; });
    return lowered;
}

Encoding EncodingOf(std::u16string_view name) {
    const auto lowered = Lowered(name);
    const auto* found = std::find_if(std::begin(kEncodingNames), std::end(kEncodingNames), [&](const EncodingName& known) { return known.name == lowered; });
    return found == std::end(kEncodingNames) ? Encoding::Unknown : found->encoding;
}

std::u16string DecodeWindows1252(std::span<const std::uint8_t> bytes) {
    std::u16string text;
    text.reserve(bytes.size());
    for (const auto byte : bytes) text.push_back(byte >= 0x80 && byte < 0xa0 ? kWindows1252[byte - 0x80] : byte);
    return text;
}

std::u16string DecodeUtf16(std::span<const std::uint8_t> bytes, bool bigEndian) {
    std::u16string text;
    text.reserve((bytes.size() + 1) / 2);
    for (std::size_t index = 0; index + 1 < bytes.size(); index += 2) {
        const unsigned low = bytes[index + (bigEndian ? 1 : 0)];
        const unsigned high = bytes[index + (bigEndian ? 0 : 1)];
        text.push_back(static_cast<char16_t>(high << 8 | low));
    }
    if (ProgramWebKitVersion() == WebKitVersion::V610) return text;
    const bool endsWithLeadSurrogate = !text.empty() && (text.back() & 0xfc00) == 0xd800;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if ((text[index] & 0xf800) != 0xd800) continue;
        if (text[index] < 0xdc00 && index + 1 < text.size() && (text[index + 1] & 0xfc00) == 0xdc00) ++index;
        else text[index] = kReplacement;
    }
    if (bytes.size() % 2 && !endsWithLeadSurrogate) text.push_back(kReplacement);
    return text;
}

std::size_t Utf8SequenceLength(std::uint8_t first) {
    if (first >= 0xc2 && first <= 0xdf) return 2;
    if (first >= 0xe0 && first <= 0xef) return 3;
    return first >= 0xf0 && first <= 0xf4 ? 4 : 0;
}

bool IsSecondUtf8Byte(std::uint8_t first, std::uint8_t second) {
    const std::uint8_t lowest = first == 0xe0 ? 0xa0 : first == 0xf0 ? 0x90 : 0x80;
    const std::uint8_t highest = first == 0xed ? 0x9f : first == 0xf4 ? 0x8f : 0xbf;
    return second >= lowest && second <= highest;
}

struct Utf8Sequence {
    std::uint32_t character = kReplacement;
    std::size_t length = 1;
    bool isValid = false;
};

Utf8Sequence FirstUtf8Sequence(std::span<const std::uint8_t> bytes) {
    const auto first = bytes.front();
    if (first < 0x80) return {first, 1, true};
    const auto length = Utf8SequenceLength(first);
    std::uint32_t character = first & (0x7fu >> length);
    std::size_t valid = 1;
    for (; valid < length && valid < bytes.size(); ++valid) {
        const auto next = bytes[valid];
        if (valid == 1 ? !IsSecondUtf8Byte(first, next) : (next & 0xc0) != 0x80) break;
        character = character << 6 | (next & 0x3f);
    }
    if (valid != length) return {kReplacement, valid};
    return {character, length, true};
}

void AppendCharacter(std::u16string& text, std::uint32_t character) {
    if (character < 0x10000) {
        text.push_back(static_cast<char16_t>(character));
        return;
    }
    text.push_back(static_cast<char16_t>(0xd7c0 + (character >> 10)));
    text.push_back(static_cast<char16_t>(0xdc00 | (character & 0x3ff)));
}

std::optional<std::uint8_t> Windows1252ByteOf(std::uint32_t character) {
    if (character < 0x80 || (character >= 0xa0 && character <= 0xff)) return static_cast<std::uint8_t>(character);
    const auto* found = std::ranges::find(kWindows1252, character);
    if (found == kWindows1252.end()) return std::nullopt;
    return static_cast<std::uint8_t>(0x80 + (found - kWindows1252.begin()));
}

struct QueryEncoding {
    const void* const* vtable;
};

struct EncodedQuery {
    char* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
};

std::string EncodeWindows1252(WtfAbi::StringView text, std::string_view entityStart, std::string_view entityEnd) {
    std::string bytes;
    for (unsigned index = 0; index < text.length; ++index) {
        std::uint32_t character = WtfAbi::CodeUnitAt(text, index);
        const std::uint32_t next = index + 1 < text.length ? WtfAbi::CodeUnitAt(text, index + 1) : 0;
        if ((character & 0xfc00) == 0xd800 && (next & 0xfc00) == 0xdc00) {
            character = 0x10000 + ((character & 0x3ff) << 10) + (next & 0x3ff);
            ++index;
        }
        if (const auto byte = Windows1252ByteOf(character)) bytes.push_back(static_cast<char>(*byte));
        else bytes.append(entityStart).append(std::to_string(character)).append(entityEnd);
    }
    return bytes;
}

std::string EncodeUtf16(std::u16string_view text, bool bigEndian) {
    std::string bytes;
    bytes.reserve(text.size() * 2);
    for (const char16_t unit : text) {
        const auto low = static_cast<char>(unit & 0xff);
        const auto high = static_cast<char>(unit >> 8);
        bytes.push_back(bigEndian ? high : low);
        bytes.push_back(bigEndian ? low : high);
    }
    return bytes;
}

void APS5_VABI EncodeQueryAsWindows1252(EncodedQuery* result, const QueryEncoding*, WtfAbi::StringView text) {
    const std::string bytes = EncodeWindows1252(text, "%26%23", "%3B");
    if (bytes.size() > std::numeric_limits<std::uint32_t>::max()) throw std::length_error("NKWebKit::EncodeQueryAsWindows1252 vector size overflow");
    const auto size = static_cast<std::uint32_t>(bytes.size());
    *result = {static_cast<char*>(_ZN3WTF10fastMallocEm(size)), size, size};
    std::ranges::copy(bytes, result->buffer);
}

std::size_t SkipControls(std::u16string_view text, std::size_t index) {
    while (index < text.size() && text[index] <= u' ') ++index;
    return index;
}

std::u16string ReadXmlEncoding(std::u16string_view declaration) {
    constexpr auto word = u"encoding"sv;
    auto index = declaration.find(word);
    if (index == kNotFound) return {};
    index = SkipControls(declaration, index + word.size());
    if (index == declaration.size() || declaration[index] != u'=') return {};
    index = SkipControls(declaration, index + 1);
    if (index == declaration.size() || (declaration[index] != u'"' && declaration[index] != u'\'')) return {};
    const auto last = declaration.find(declaration[index], index + 1);
    return last == kNotFound ? std::u16string() : std::u16string(declaration.substr(index + 1, last - index - 1));
}

std::u16string_view ExtractCharset(std::u16string_view value) {
    constexpr auto word = u"charset"sv;
    const auto lowered = Lowered(value);
    std::size_t index = 0;
    while ((index = lowered.find(word, index)) != kNotFound) {
        index = SkipControls(value, index + word.size());
        if (index == value.size() || value[index] != u'=') continue;
        index = SkipControls(value, index + 1);
        if (index == value.size()) break;
        if (value[index] == u'"' || value[index] == u'\'') {
            const auto last = value.find(value[index], index + 1);
            return last == kNotFound ? std::u16string_view() : value.substr(index + 1, last - index - 1);
        }
        auto last = index;
        while (last < value.size() && value[last] > u' ' && value[last] != u'"' && value[last] != u'\'' && value[last] != u';') ++last;
        return value.substr(index, last - index);
    }
    return {};
}

std::u16string EncodingFromMeta(const std::vector<Html::RawAttribute>& attributes) {
    const bool isFirstCharsetUsed = ProgramWebKitVersion() == WebKitVersion::V610;
    bool isContentType = false;
    bool hasCharset = false;
    std::u16string_view charset;
    for (const auto& attribute : attributes) {
        if (attribute.name == u"http-equiv") {
            isContentType = isContentType || WtfAbi::EqualLettersIgnoringASCIICase({attribute.value.data(), static_cast<unsigned>(attribute.value.size()), false}, "content-type");
        } else if (isFirstCharsetUsed && !charset.empty()) {
            continue;
        } else if (attribute.name == u"charset") {
            charset = attribute.value;
            hasCharset = true;
            if (!isFirstCharsetUsed) break;
        } else if (attribute.name == u"content") {
            charset = ExtractCharset(attribute.value);
            if (!charset.empty()) hasCharset = false;
        }
    }
    if (!hasCharset && !isContentType) return {};
    while (!charset.empty() && IsSpace(charset.front())) charset.remove_prefix(1);
    while (!charset.empty() && IsSpace(charset.back())) charset.remove_suffix(1);
    if (Lowered(charset) == u"x-user-defined") return u"windows-1252";
    return std::u16string(charset);
}

void EnterElement(Html::Tokenizer& tokenizer, std::u16string_view name) {
    if (name == u"textarea" || name == u"title") tokenizer.SetRcdataState();
    else if (name == u"plaintext") tokenizer.SetPlaintextState();
    else if (name == u"script") tokenizer.SetScriptDataState();
    else if (std::ranges::find(kRawTextElements, name) != std::end(kRawTextElements)) tokenizer.SetRawtextState();
}

bool StartsWith(std::span<const std::uint8_t> bytes, std::string_view mark) {
    return bytes.size() >= mark.size() && std::equal(mark.begin(), mark.end(), bytes.begin(), [](char expected, std::uint8_t byte) { return static_cast<std::uint8_t>(expected) == byte; });
}

std::size_t UnfinishedLengthOfUtf16(std::span<const std::uint8_t> bytes, bool bigEndian) {
    const std::size_t odd = bytes.size() % 2;
    if (ProgramWebKitVersion() == WebKitVersion::V610 || bytes.size() < 2) return odd;
    const auto high = bytes[bytes.size() - odd - (bigEndian ? 2 : 1)];
    return (high & 0xfc) == 0xd8 ? odd + 2 : odd;
}

std::size_t UnfinishedLength(std::span<const std::uint8_t> bytes, Encoding encoding) {
    switch (encoding) {
    case Encoding::Utf16LittleEndian: return UnfinishedLengthOfUtf16(bytes, false);
    case Encoding::Utf16BigEndian: return UnfinishedLengthOfUtf16(bytes, true);
    default: return 0;
    }
}

std::u16string EncodingInRule(std::span<const std::uint8_t> bytes) {
    constexpr auto start = "@charset \""sv;
    constexpr std::size_t longestIgnored = 13;
    if (bytes.size() <= longestIgnored || !StartsWith(bytes, start)) return {};
    const auto text = DecodeWindows1252(bytes);
    const auto end = text.find(u"\";", start.size());
    return end == text.find(u'"', start.size()) && end != kNotFound ? text.substr(start.size(), end - start.size()) : std::u16string();
}

}  // namespace

std::u16string Utf8Reader::Read(std::span<const std::uint8_t> bytes, bool isComplete) {
    const bool isUnfinishedOneError = ProgramWebKitVersion() == WebKitVersion::V610;
    std::u16string text;
    text.reserve(heldLength + bytes.size());
    const auto hold = [&](std::size_t length) {
        std::ranges::copy(bytes.first(length), held.begin() + heldLength);
        heldLength += length;
        bytes = bytes.subspan(length);
    };
    do {
        while (heldLength) {
            const auto needed = Utf8SequenceLength(held.front());
            if (needed > heldLength) hold(std::min(needed - heldLength, bytes.size()));
            const bool isShort = needed > heldLength;
            const auto sequence = FirstUtf8Sequence(std::span(held).first(heldLength));
            if (isShort && !isComplete && (isUnfinishedOneError || sequence.length == heldLength)) return text;
            AppendCharacter(text, sequence.character);
            heldLength -= isShort && isUnfinishedOneError ? heldLength : sequence.length;
            if (!sequence.isValid || sequence.length == 1) std::shift_left(held.begin(), held.end(), sequence.length);
        }
        while (!bytes.empty()) {
            const auto end = std::ranges::find_if(bytes, [](std::uint8_t byte) { return byte >= 0x80; });
            text.append(bytes.begin(), end);
            bytes = {end, bytes.end()};
            if (bytes.empty()) break;
            if (Utf8SequenceLength(bytes.front()) > bytes.size()) {
                hold(bytes.size());
                break;
            }
            const auto sequence = FirstUtf8Sequence(bytes);
            AppendCharacter(text, sequence.character);
            bytes = bytes.subspan(sequence.length);
        }
    } while (heldLength);
    return text;
}

std::optional<std::u16string> Decode(std::span<const std::uint8_t> bytes, Encoding encoding) {
    switch (encoding) {
    case Encoding::Windows1252: return DecodeWindows1252(bytes);
    case Encoding::Utf8: return Utf8Reader().Read(bytes, true);
    case Encoding::Utf16LittleEndian: return DecodeUtf16(bytes, false);
    case Encoding::Utf16BigEndian: return DecodeUtf16(bytes, true);
    case Encoding::Unknown: break;
    }
    return std::nullopt;
}

std::string Encode(std::u16string_view text, std::u16string_view knownEncoding) {
    switch (EncodingOf(knownEncoding)) {
    case Encoding::Windows1252: return EncodeWindows1252({text.data(), static_cast<unsigned>(text.size()), false}, "&#", ";");
    case Encoding::Utf16LittleEndian: return EncodeUtf16(text, false);
    case Encoding::Utf16BigEndian: return EncodeUtf16(text, true);
    default: return EncodeUtf8(text);
    }
}

std::u16string_view KnownNameOf(Encoding encoding) {
    switch (encoding) {
    case Encoding::Windows1252: return u"windows-1252";
    case Encoding::Utf8: return u"UTF-8";
    case Encoding::Utf16LittleEndian: return u"UTF-16LE";
    case Encoding::Utf16BigEndian: return u"UTF-16BE";
    case Encoding::Unknown: break;
    }
    return {};
}

class DocumentDecoder::MetaSearch {
public:
    std::optional<std::u16string> Continue(std::span<const std::uint8_t> piece) {
        input.Append(DecodeWindows1252(piece));
        length += piece.size();
        while (auto* token = tokenizer.NextToken(input)) {
            const bool isStart = token->type == Html::TokenType::StartTag;
            if (isStart || token->type == Html::TokenType::EndTag) {
                const auto& name = token->data;
                if (isStart) {
                    EnterElement(tokenizer, name);
                    if (name == u"meta") {
                        if (auto encoding = EncodingFromMeta(token->attributes); !encoding.empty()) return encoding;
                    }
                }
                if (std::ranges::find(kHeadElements, name) == std::end(kHeadElements) && !(isStart && (name == u"html" || name == u"head"))) isInHead = false;
            }
            token->Clear();
            if (!isInHead && length - input.Length() >= kUnconditionallyCheckedLength) return u"";
        }
        return std::nullopt;
    }

private:
    Html::InputStream input;
    Html::Tokenizer tokenizer;
    std::size_t length = 0;
    bool isInHead = true;
};

DocumentDecoder::DocumentDecoder(std::u16string name, std::u16string defaultEncoding, bool isMarkup)
    : isMarkup(isMarkup) {
    if (!name.empty()) {
        const auto known = EncodingOf(name);
        encoding = {std::move(name), known, false, known != Encoding::Unknown};
        return;
    }
    const auto known = defaultEncoding.empty() ? Encoding::Windows1252 : EncodingOf(defaultEncoding);
    encoding = {std::move(defaultEncoding), known, true, known == Encoding::Windows1252 || known == Encoding::Utf8};
}

DocumentDecoder::~DocumentDecoder() = default;

std::u16string DocumentDecoder::Read(std::span<const std::uint8_t> bytes, bool isComplete) {
    if (const auto piece = bytes.subspan(seenLength); !piece.empty()) {
        if (!hasCheckedMark) useMark(bytes);
        hasDecided = hasDecided || !isMarkup || !encoding.isDefault || useDeclared(bytes, piece);
        seenLength = bytes.size();
    }
    hasDecided = hasDecided || isComplete;
    if (!hasDecided || !encoding.isSupported) return {};
    auto unread = bytes.subspan(readLength);
    if (encoding.decodedAs == Encoding::Utf8) {
        readLength = bytes.size();
        return utf8.Read(unread, isComplete);
    }
    if (!isComplete) unread = unread.first(unread.size() - UnfinishedLength(unread, encoding.decodedAs));
    readLength += unread.size();
    return *Decode(unread, encoding.decodedAs);
}

void DocumentDecoder::useMark(std::span<const std::uint8_t> bytes) {
    const auto start = hasDecided ? seenLength : 0;
    const auto searched = bytes.subspan(start);
    const auto useMarked = [&](std::u16string name, Encoding known, std::size_t markLength) {
        encoding = {std::move(name), known};
        readLength = start + markLength;
        utf8 = {};
        hasCheckedMark = true;
    };
    if (StartsWith(searched, "\xef\xbb\xbf")) useMarked(u"UTF-8", Encoding::Utf8, 3);
    else if (StartsWith(searched, "\xff\xfe")) useMarked(u"UTF-16LE", Encoding::Utf16LittleEndian, 2);
    else if (StartsWith(searched, "\xfe\xff")) useMarked(u"UTF-16BE", Encoding::Utf16BigEndian, 2);
    else hasCheckedMark = searched.size() >= kLongestMark;
}

bool DocumentDecoder::useDeclared(std::span<const std::uint8_t> bytes, std::span<const std::uint8_t> piece) {
    if (!metaSearch) {
        if (bytes.size() < kShortestDeclaration) return false;
        if (StartsWith(bytes, "<\0?\0x\0"sv)) {
            encoding = {u"UTF-16LE", Encoding::Utf16LittleEndian};
            return true;
        }
        if (StartsWith(bytes, "\0<\0?\0x"sv)) {
            encoding = {u"UTF-16BE", Encoding::Utf16BigEndian};
            return true;
        }
        if (StartsWith(bytes, "<?xml")) {
            const auto unsearched = seenLength < kShortestDeclaration ? bytes : piece;
            const auto end = std::ranges::find(unsearched, '>');
            if (end == unsearched.end()) return false;
            if (auto declared = ReadXmlEncoding(DecodeWindows1252(bytes.first(bytes.size() - (unsearched.end() - end)))); !declared.empty()) use(std::move(declared));
        }
        metaSearch = std::make_unique<MetaSearch>();
    }
    auto found = metaSearch->Continue(piece);
    if (!found) return false;
    if (!found->empty()) use(std::move(*found));
    return true;
}

void DocumentDecoder::use(std::u16string declared) {
    const auto known = EncodingOf(declared);
    const bool isUtf16 = known == Encoding::Utf16LittleEndian || known == Encoding::Utf16BigEndian;
    encoding = {std::move(declared), isUtf16 ? Encoding::Utf8 : known, false, known != Encoding::Unknown};
}

std::optional<std::u16string> DecodePlainAscii(std::span<const std::uint8_t> bytes, std::u16string_view encoding) {
    const auto known = EncodingOf(encoding);
    const bool isReplaced = std::ranges::find(kReplacedEncodings, Lowered(encoding)) != std::end(kReplacedEncodings);
    if (isReplaced || known == Encoding::Utf16LittleEndian || known == Encoding::Utf16BigEndian) return std::nullopt;
    const auto isPlain = [](std::uint8_t byte) { return (byte >= 0x20 && byte < 0x7f) || byte == '\t' || byte == '\n' || byte == '\f' || byte == '\r'; };
    if (!std::ranges::all_of(bytes, isPlain)) return std::nullopt;
    return std::u16string(bytes.begin(), bytes.end());
}

DecodedSheet DecodeSheet(std::span<const std::uint8_t> bytes, const std::u16string& encoding, const std::u16string& defaultEncoding) {
    auto name = encoding.empty() ? EncodingInRule(bytes) : encoding;
    if (encoding.empty()) {
        const auto declared = EncodingOf(name);
        if (declared == Encoding::Utf16LittleEndian || declared == Encoding::Utf16BigEndian) name = KnownNameOf(Encoding::Utf8);
    }
    DocumentDecoder decoder(name.empty() ? defaultEncoding : name, {}, false);
    auto text = decoder.Read(bytes, true);
    const auto& used = decoder.KnownEncoding();
    if (used.isSupported) return {std::u16string(KnownNameOf(used.decodedAs)), std::move(text)};
    return {used.name, DecodePlainAscii(bytes, used.name)};
}

const void* QueryEncodingOf(std::u16string_view knownEncoding) {
    static const void* const vtable[] = {reinterpret_cast<const void*>(&EncodeQueryAsWindows1252)};
    static constexpr QueryEncoding windows1252{vtable};
    return knownEncoding == KnownNameOf(Encoding::Windows1252) ? &windows1252 : nullptr;
}

}  // namespace NKWebKit
