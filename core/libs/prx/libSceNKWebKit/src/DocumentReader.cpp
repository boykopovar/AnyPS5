// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/TextResourceDecoder.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/html/parser/HTMLMetaCharsetParser.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/Document.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/PAL/pal/text/TextCodecLatin1.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/PAL/pal/text/TextCodecUTF8.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/PAL/pal/text/TextCodecUTF16.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 * Copyright (C) 2004-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008-2014 Google Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) Research In Motion Limited 2010-2011. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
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

#include "prx/libSceNKWebKit/src/DocumentReader.hpp"

#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

using namespace std::string_view_literals;

constexpr char16_t kReplacement = 0xfffd;
constexpr std::size_t kEnd = std::u16string_view::npos;

constexpr std::array<char16_t, 32> kWindows1252 = {
    0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
    0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178,
};

enum class Encoding { Unknown, Windows1252, Utf8, Utf16LittleEndian, Utf16BigEndian };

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

constexpr std::size_t kUnconditionallyCheckedLength = 1024;

constexpr std::u16string_view kHeadElements[] = {u"base", u"link", u"meta", u"noscript", u"object", u"script", u"style", u"title"};

constexpr std::u16string_view kElements[] = {
    u"a", u"abbr", u"acronym", u"address", u"article", u"aside", u"b", u"base", u"bdi", u"bdo", u"big", u"blockquote", u"body", u"br",
    u"caption", u"center", u"cite", u"code", u"col", u"colgroup", u"dd", u"del", u"dfn", u"dir", u"div", u"dl", u"dt", u"em",
    u"figcaption", u"figure", u"font", u"footer", u"h1", u"h2", u"h3", u"h4", u"h5", u"h6", u"head", u"header", u"hgroup", u"hr",
    u"html", u"i", u"ins", u"kbd", u"li", u"main", u"mark", u"menu", u"meta", u"nav", u"nobr", u"ol", u"p", u"pre", u"q", u"rb",
    u"rp", u"rt", u"rtc", u"ruby", u"s", u"samp", u"section", u"small", u"span", u"strike", u"strong", u"style", u"sub", u"sup",
    u"table", u"tbody", u"td", u"tfoot", u"th", u"thead", u"time", u"title", u"tr", u"tt", u"u", u"ul", u"var", u"wbr",
};

constexpr std::u16string_view kLatin1References[] = {
    u"nbsp", u"iexcl", u"cent", u"pound", u"curren", u"yen", u"brvbar", u"sect", u"uml", u"copy", u"ordf", u"laquo", u"not", u"shy",
    u"reg", u"macr", u"deg", u"plusmn", u"sup2", u"sup3", u"acute", u"micro", u"para", u"middot", u"cedil", u"sup1", u"ordm", u"raquo",
    u"frac14", u"frac12", u"frac34", u"iquest", u"Agrave", u"Aacute", u"Acirc", u"Atilde", u"Auml", u"Aring", u"AElig", u"Ccedil",
    u"Egrave", u"Eacute", u"Ecirc", u"Euml", u"Igrave", u"Iacute", u"Icirc", u"Iuml", u"ETH", u"Ntilde", u"Ograve", u"Oacute",
    u"Ocirc", u"Otilde", u"Ouml", u"times", u"Oslash", u"Ugrave", u"Uacute", u"Ucirc", u"Uuml", u"Yacute", u"THORN", u"szlig",
    u"agrave", u"aacute", u"acirc", u"atilde", u"auml", u"aring", u"aelig", u"ccedil", u"egrave", u"eacute", u"ecirc", u"euml",
    u"igrave", u"iacute", u"icirc", u"iuml", u"eth", u"ntilde", u"ograve", u"oacute", u"ocirc", u"otilde", u"ouml", u"divide",
    u"oslash", u"ugrave", u"uacute", u"ucirc", u"uuml", u"yacute", u"thorn", u"yuml",
};
static_assert(std::size(kLatin1References) == 96);

struct NamedReference {
    std::u16string_view name;
    char16_t character;
};

constexpr NamedReference kOpenReferences[] = {
    {u"amp", u'&'}, {u"AMP", u'&'}, {u"lt", u'<'}, {u"LT", u'<'}, {u"gt", u'>'}, {u"GT", u'>'},
    {u"quot", u'"'}, {u"QUOT", u'"'}, {u"COPY", 0xa9}, {u"REG", 0xae},
};

constexpr NamedReference kClosedReferences[] = {
    {u"apos", u'\''}, {u"ndash", 0x2013}, {u"mdash", 0x2014}, {u"lsquo", 0x2018}, {u"rsquo", 0x2019}, {u"ldquo", 0x201c},
    {u"rdquo", 0x201d}, {u"bull", 0x2022}, {u"hellip", 0x2026}, {u"euro", 0x20ac}, {u"trade", 0x2122},
};

bool IsSpace(char16_t character) {
    return character == u' ' || (character >= u'\t' && character <= u'\r' && character != u'\v');
}

bool IsDigit(char16_t character) {
    return character >= u'0' && character <= u'9';
}

char16_t Lower(char16_t character) {
    return character >= u'A' && character <= u'Z' ? static_cast<char16_t>(character - u'A' + u'a') : character;
}

bool IsLetter(char16_t character) {
    return Lower(character) >= u'a' && Lower(character) <= u'z';
}

std::u16string Lowered(std::u16string_view text) {
    std::u16string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), Lower);
    return lowered;
}

Encoding EncodingOf(std::u16string_view name) {
    const auto lowered = Lowered(name);
    const auto* found = std::find_if(std::begin(kEncodingNames), std::end(kEncodingNames), [&](const EncodingName& known) { return known.name == lowered; });
    return found == std::end(kEncodingNames) ? Encoding::Unknown : found->encoding;
}

[[noreturn]] void StopAtEncoding(std::u16string_view name, const std::string& caller) {
    NotImplemented_nid_no_patch((caller + ": the encoding \"" + EncodeUtf8(name) + "\"").c_str());
}

void AppendCodePoint(std::u16string& text, std::uint32_t codePoint) {
    if (codePoint < 0x10000) {
        text.push_back(static_cast<char16_t>(codePoint));
        return;
    }
    text.push_back(static_cast<char16_t>(0xd7c0 + (codePoint >> 10)));
    text.push_back(static_cast<char16_t>(0xdc00 | (codePoint & 0x3ff)));
}

std::u16string DecodeUtf16(const std::vector<std::uint8_t>& bytes, std::size_t first, bool bigEndian) {
    std::u16string text;
    text.reserve((bytes.size() - first + 1) / 2);
    for (std::size_t index = first; index + 1 < bytes.size(); index += 2) {
        const unsigned low = bytes[index + (bigEndian ? 1 : 0)];
        const unsigned high = bytes[index + (bigEndian ? 0 : 1)];
        text.push_back(static_cast<char16_t>(high << 8 | low));
    }
    const bool endsWithLeadSurrogate = !text.empty() && (text.back() & 0xfc00) == 0xd800;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if ((text[index] & 0xf800) != 0xd800) continue;
        if (text[index] < 0xdc00 && index + 1 < text.size() && (text[index + 1] & 0xfc00) == 0xdc00) ++index;
        else text[index] = kReplacement;
    }
    if ((bytes.size() - first) % 2 && !endsWithLeadSurrogate) text.push_back(kReplacement);
    return text;
}

std::u16string DecodeWindows1252(const std::vector<std::uint8_t>& bytes) {
    std::u16string text;
    text.reserve(bytes.size());
    for (const auto byte : bytes) text.push_back(byte >= 0x80 && byte < 0xa0 ? kWindows1252[byte - 0x80] : byte);
    return text;
}

class DocumentReader {
public:
    DocumentReader(std::u16string_view text, const std::string& caller, bool looksForEncoding)
        : text(text), caller(caller), looksForEncoding(looksForEncoding) {}

    std::optional<std::u16string> ReadTitle() {
        if (looksForEncoding) readXMLEncoding();
        while ((position = text.find(u'<', position)) != kEnd) readMarkup();
        if (!title || title->empty()) return std::nullopt;
        return canonicalTitle();
    }

    bool FoundEncoding() const { return foundEncoding; }
    bool IsReadAtEnd() const { return looksForEncoding && (insideHead || text.size() < kUnconditionallyCheckedLength); }

private:
    struct Attribute {
        std::u16string name;
        std::u16string value;
    };

    struct Tag {
        std::u16string name;
        std::vector<Attribute> attributes;
        bool complete = false;
    };

    struct OpenTable {
        std::u16string section;
        std::u16string cell;
    };

    [[noreturn]] void stop(std::u16string_view reason) const {
        NotImplemented_nid_no_patch((caller + ": a document with " + EncodeUtf8(reason)).c_str());
    }

    char16_t at(std::size_t index) const {
        return index < text.size() ? text[index] : u'\0';
    }

    void skipPast(std::u16string_view end) {
        const auto found = text.find(end, position);
        position = found == kEnd ? text.size() : found + end.size();
    }

    void readMarkup() {
        if (!insideHead && position >= kUnconditionallyCheckedLength) looksForEncoding = false;
        const auto next = at(position + 1);
        if (IsLetter(next)) {
            ++position;
            const auto tag = readTag();
            if (tag.complete) startElement(tag);
        } else if (next == u'/' && IsLetter(at(position + 2))) {
            position += 2;
            const auto tag = readTag();
            if (tag.complete) endElement(tag.name);
        } else if (text.substr(position, 4) == u"<!--") {
            position += 4;
            skipComment();
        } else if (next == u'!' || next == u'?' || (next == u'/' && position + 2 < text.size())) {
            skipPast(u">");
        } else {
            ++position;
        }
    }

    void skipComment() {
        if (at(position) == u'>') {
            ++position;
            return;
        }
        if (text.substr(position, 2) == u"->") {
            position += 2;
            return;
        }
        while ((position = text.find(u"--", position)) != kEnd) {
            if (at(position + 2) == u'>') {
                position += 3;
                return;
            }
            if (text.substr(position + 2, 2) == u"!>") {
                position += 4;
                return;
            }
            ++position;
        }
        position = text.size();
    }

    void skipSpaces() {
        while (position < text.size() && IsSpace(text[position])) ++position;
    }

    std::u16string readUntil(std::u16string_view ends) {
        const auto first = position;
        while (position < text.size() && !IsSpace(text[position]) && ends.find(text[position]) == kEnd) ++position;
        return std::u16string(text.substr(first, position - first));
    }

    Tag readTag() {
        Tag tag;
        tag.name = Lowered(readUntil(u"/>"));
        while (true) {
            while (position < text.size() && (IsSpace(text[position]) || text[position] == u'/')) ++position;
            if (position == text.size()) return tag;
            if (text[position] == u'>') {
                ++position;
                tag.complete = true;
                return tag;
            }
            Attribute attribute;
            attribute.name.push_back(text[position++]);
            attribute.name = Lowered(attribute.name + readUntil(u"/>="));
            skipSpaces();
            if (at(position) == u'=') {
                ++position;
                skipSpaces();
                attribute.value = readAttributeValue();
            }
            tag.attributes.push_back(std::move(attribute));
        }
    }

    std::u16string readAttributeValue() {
        const auto quote = at(position);
        if (quote != u'"' && quote != u'\'') return readUntil(u">");
        const auto first = position + 1;
        const auto last = text.find(quote, first);
        position = last == kEnd ? text.size() : last + 1;
        return std::u16string(text.substr(first, last == kEnd ? 0 : last - first));
    }

    void startElement(const Tag& tag) {
        if (std::find(std::begin(kElements), std::end(kElements), tag.name) == std::end(kElements)) stop(u"the element " + tag.name);
        for (const auto& attribute : tag.attributes) checkAttribute(tag, attribute);
        if (tag.name == u"meta" && looksForEncoding) readMetaEncoding(tag);
        if (tag.name != u"html" && tag.name != u"head") leaveHead(tag.name);
        if (tag.name == u"title") {
            insertTitle(readElementText(tag.name));
        } else if (tag.name == u"style") {
            CheckStyle(readElementText(tag.name), caller + ": a document");
        } else if (tag.name == u"table") {
            if (isDirectlyInTable()) closeTable();
            openTables.emplace_back();
        } else if (!openTables.empty()) {
            startTablePart(openTables.back(), tag.name);
        }
    }

    void endElement(const std::u16string& name) {
        leaveHead(name);
        if (openTables.empty()) return;
        auto& table = openTables.back();
        if (name == u"table") closeTable();
        else if (name == table.cell || (name == u"tr" && table.cell != u"caption")) table.cell.clear();
        else if (name == table.section) table = {};
    }

    static void startTablePart(OpenTable& table, const std::u16string& name) {
        if (name == u"tbody" || name == u"thead" || name == u"tfoot") table = {name, {}};
        else if (name == u"caption") table = {{}, name};
        else if (name == u"col" || name == u"colgroup") table = {};
        else if (name == u"tr" || name == u"td" || name == u"th") table = {table.section.empty() ? u"tbody" : table.section, name == u"tr" ? u"" : name};
    }

    bool isDirectlyInTable() const {
        return !openTables.empty() && openTables.back().cell.empty();
    }

    void closeTable() {
        openTables.pop_back();
        tablesAroundTitle = std::min(tablesAroundTitle, openTables.size());
    }

    void insertTitle(std::u16string_view content) {
        const bool goesBeforeTable = isDirectlyInTable();
        const auto tablesAround = openTables.size() - goesBeforeTable;
        if (title && !(goesBeforeTable && tablesAroundTitle > tablesAround)) return;
        title = content;
        tablesAroundTitle = tablesAround;
    }

    void leaveHead(std::u16string_view name) {
        if (std::find(std::begin(kHeadElements), std::end(kHeadElements), name) == std::end(kHeadElements)) insideHead = false;
    }

    void useDeclaredEncoding(std::u16string_view name) {
        if (EncodingOf(name) == Encoding::Unknown) StopAtEncoding(name, caller);
        foundEncoding = true;
    }

    void readXMLEncoding() {
        constexpr auto word = u"encoding"sv;
        const auto end = text.find(u'>');
        if (text.size() < 8 || !text.starts_with(u"<?xml") || end == kEnd) return;
        const auto declaration = text.substr(0, end);
        auto index = declaration.find(word);
        if (index == kEnd) return;
        index = skipControls(declaration, index + word.size());
        if (index == declaration.size() || declaration[index] != u'=') return;
        index = skipControls(declaration, index + 1);
        if (index == declaration.size() || (declaration[index] != u'"' && declaration[index] != u'\'')) return;
        const auto last = declaration.find(declaration[index], index + 1);
        if (last != kEnd && last > index + 1) useDeclaredEncoding(declaration.substr(index + 1, last - index - 1));
    }

    void readMetaEncoding(const Tag& tag) {
        std::optional<std::u16string_view> charset;
        std::u16string_view content;
        bool isContentType = false;
        for (const auto& attribute : tag.attributes) {
            if (attribute.name == u"charset") {
                charset = attribute.value;
                break;
            }
            if (attribute.name == u"content") content = attribute.value;
            else if (attribute.name == u"http-equiv" && Lowered(attribute.value) == u"content-type") isContentType = true;
        }
        if (!charset) {
            if (!isContentType) return;
            if (content.find(u'&') != kEnd) stop(u"a character reference in its content type");
            charset = extractCharset(content);
        }
        while (!charset->empty() && IsSpace(charset->front())) charset->remove_prefix(1);
        while (!charset->empty() && IsSpace(charset->back())) charset->remove_suffix(1);
        if (charset->empty()) return;
        useDeclaredEncoding(*charset);
        looksForEncoding = false;
    }

    static std::size_t skipControls(std::u16string_view value, std::size_t index) {
        while (index < value.size() && value[index] <= u' ') ++index;
        return index;
    }

    static std::u16string_view extractCharset(std::u16string_view value) {
        constexpr auto word = u"charset"sv;
        const auto lowered = Lowered(value);
        std::size_t index = 0;
        while ((index = lowered.find(word, index)) != kEnd) {
            index = skipControls(value, index + word.size());
            if (index == value.size() || value[index] != u'=') continue;
            index = skipControls(value, index + 1);
            if (index == value.size()) break;
            if (value[index] == u'"' || value[index] == u'\'') {
                const auto last = value.find(value[index], index + 1);
                return last == kEnd ? std::u16string_view() : value.substr(index + 1, last - index - 1);
            }
            auto last = index;
            while (last < value.size() && value[last] > u' ' && value[last] != u'"' && value[last] != u'\'' && value[last] != u';') ++last;
            return value.substr(index, last - index);
        }
        return {};
    }

    void checkAttribute(const Tag& tag, const Attribute& attribute) const {
        if (attribute.name.starts_with(u"on") || attribute.name == u"background" || attribute.name == u"manifest")
            stop(u"the attribute " + attribute.name);
        if (attribute.name == u"style") {
            if (attribute.value.find(u'&') != kEnd) stop(u"a character reference in a style");
            CheckStyle(attribute.value, caller + ": a document");
        }
        if (tag.name == u"meta" && attribute.name == u"http-equiv") {
            const auto value = Lowered(attribute.value);
            if (value != u"content-type" && value != u"content-language" && value != u"x-ua-compatible") stop(u"the http-equiv " + value);
        }
    }

    std::u16string_view readElementText(std::u16string_view name) {
        const auto first = position;
        while ((position = text.find(u"</", position)) != kEnd) {
            const auto after = position + 2 + name.size();
            if (Lowered(text.substr(position + 2, name.size())) == name && after < text.size() &&
                (IsSpace(text[after]) || text[after] == u'/' || text[after] == u'>')) return text.substr(first, position - first);
            position += 2;
        }
        position = text.size();
        return text.substr(first);
    }

    std::u16string canonicalTitle() const {
        const auto raw = decodeReferences(*title);
        std::u16string result;
        bool space = false;
        for (const auto character : raw) {
            if (IsSpace(character)) {
                space = true;
                continue;
            }
            if (std::exchange(space, false) && !result.empty()) result.push_back(u' ');
            result.push_back(character);
        }
        return result;
    }

    std::u16string decodeReferences(std::u16string_view source) const {
        std::u16string result;
        for (std::size_t index = 0; index < source.size();) {
            if (source[index] != u'&') {
                result.push_back(source[index] ? source[index] : kReplacement);
                ++index;
                continue;
            }
            const auto length = source.substr(index + 1, 1) == u"#" ? appendNumericReference(source.substr(index), result)
                                                                   : appendNamedReference(source.substr(index), result);
            if (!length) result.push_back(u'&');
            index += std::max<std::size_t>(length, 1);
        }
        return result;
    }

    static std::size_t appendNumericReference(std::u16string_view source, std::u16string& result) {
        const bool hexadecimal = source.size() > 2 && Lower(source[2]) == u'x';
        const std::size_t first = hexadecimal ? 3 : 2;
        std::size_t index = first;
        std::uint32_t value = 0;
        for (; index < source.size(); ++index) {
            const auto digit = Lower(source[index]);
            if (!IsDigit(digit) && !(hexadecimal && digit >= u'a' && digit <= u'f')) break;
            value = std::min<std::uint32_t>(value * (hexadecimal ? 16 : 10) + (IsDigit(digit) ? digit - u'0' : digit - u'a' + 10), 0x110000);
        }
        if (index == first) return 0;
        if (value == 0 || value > 0x10ffff || (value >= 0xd800 && value < 0xe000)) value = kReplacement;
        else if (value >= 0x80 && value < 0xa0) value = kWindows1252[value - 0x80];
        AppendCodePoint(result, value);
        return index + (index < source.size() && source[index] == u';');
    }

    std::size_t appendNamedReference(std::u16string_view source, std::u16string& result) const {
        std::size_t end = 1;
        while (end < source.size() && (IsLetter(source[end]) || IsDigit(source[end]))) ++end;
        const auto name = source.substr(1, end - 1);
        const bool closed = end < source.size() && source[end] == u';';
        if (closed) {
            for (const auto& reference : kClosedReferences) {
                if (reference.name != name) continue;
                result.push_back(reference.character);
                return end + 1;
            }
        }
        NamedReference longest{};
        for (const auto& reference : kOpenReferences)
            if (name.starts_with(reference.name) && reference.name.size() > longest.name.size()) longest = reference;
        for (std::size_t index = 0; index < std::size(kLatin1References); ++index)
            if (name.starts_with(kLatin1References[index]) && kLatin1References[index].size() > longest.name.size())
                longest = {kLatin1References[index], static_cast<char16_t>(0xa0 + index)};
        if (closed && !name.empty() && longest.name.size() != name.size()) stop(u"the character reference " + std::u16string(name));
        if (longest.name.empty()) return 0;
        result.push_back(longest.character);
        return 1 + longest.name.size() + (closed && longest.name.size() == name.size());
    }

    std::u16string_view text;
    const std::string& caller;
    std::size_t position = 0;
    std::optional<std::u16string_view> title;
    std::vector<OpenTable> openTables;
    std::size_t tablesAroundTitle = 0;
    bool insideHead = true;
    bool looksForEncoding;
    bool foundEncoding = false;
};

std::u16string Decode(const std::vector<std::uint8_t>& bytes, std::size_t first, Encoding encoding, const std::string& caller) {
    if (encoding == Encoding::Utf16LittleEndian) return DecodeUtf16(bytes, first, false);
    if (encoding == Encoding::Utf16BigEndian) return DecodeUtf16(bytes, first, true);
    if (encoding == Encoding::Windows1252) return DecodeWindows1252(bytes);
    if (first == bytes.size()) return {};
    const auto decoded = DecodeUtf8(reinterpret_cast<const char*>(bytes.data()) + first, bytes.size() - first);
    if (!decoded) NotImplemented_nid_no_patch((caller + ": a document that is not valid UTF-8").c_str());
    return *decoded;
}

}  // namespace

DocumentText ReadDocument(const std::vector<std::uint8_t>& bytes, const std::optional<std::u16string>& encoding, const std::string& caller) {
    const auto startsWith = [&](std::initializer_list<std::uint8_t> mark) {
        return bytes.size() >= mark.size() && std::equal(mark.begin(), mark.end(), bytes.begin());
    };
    const auto read = [&](std::size_t first, Encoding known) {
        const auto text = Decode(bytes, first, known, caller);
        return DocumentText{DocumentReader(text, caller, false).ReadTitle()};
    };
    if (startsWith({0xef, 0xbb, 0xbf})) return read(3, Encoding::Utf8);
    if (startsWith({0xff, 0xfe})) return read(2, Encoding::Utf16LittleEndian);
    if (startsWith({0xfe, 0xff})) return read(2, Encoding::Utf16BigEndian);

    if (encoding && !encoding->empty()) {
        const auto known = EncodingOf(*encoding);
        if (known == Encoding::Unknown) StopAtEncoding(*encoding, caller);
        return read(0, known);
    }
    if (bytes.size() >= 8 && startsWith({'<', 0, '?', 0, 'x', 0})) return read(0, Encoding::Utf16LittleEndian);
    if (bytes.size() >= 8 && startsWith({0, '<', 0, '?', 0, 'x'})) return read(0, Encoding::Utf16BigEndian);

    if (!std::all_of(bytes.begin(), bytes.end(), [](std::uint8_t byte) { return byte < 0x80; }))
        NotImplemented_nid_no_patch((caller + ": data without an encoding that is not plain ASCII").c_str());
    const auto text = DecodeWindows1252(bytes);
    DocumentReader reader(text, caller, true);
    auto title = reader.ReadTitle();
    return {std::move(title), !reader.FoundEncoding(), reader.IsReadAtEnd()};
}

void CheckStyle(std::u16string_view style, const std::string& caller) {
    const auto lowered = Lowered(style);
    for (const auto word : {u"\\"sv, u"@import"sv, u"url("sv, u"image-set("sv})
        if (lowered.find(word) != kEnd) NotImplemented_nid_no_patch((caller + " with the style text " + EncodeUtf8(word)).c_str());
}

void CheckDefaultEncoding(const std::u16string& encoding, const std::string& caller) {
    const auto known = EncodingOf(encoding);
    if (!encoding.empty() && known != Encoding::Windows1252 && known != Encoding::Utf8) StopAtEncoding(encoding, caller);
}

}  // namespace NKWebKit
