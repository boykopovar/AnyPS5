/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
 * Copyright (C) 2009 Torch Mobile, Inc. http://www.torchmobile.com/
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLEntityParser.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLEntitySearch.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlEntities.hpp"

#include "prx/libSceNKWebKit/src/HtmlEntityNames.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <vector>

namespace NKWebKit::Html {

namespace {

constexpr char16_t WindowsLatin1Extension[32] = {
    0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
    0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178,
};

constexpr std::uint32_t MaximumCodePoint = 0x10ffff;
constexpr char16_t ReplacementCharacter = 0xfffd;

struct EntityEntry {
    std::string name;
    std::u16string characters;
};

bool IsDigit(char16_t character) { return character >= u'0' && character <= u'9'; }
bool IsLetter(char16_t character) { return (character | 0x20) >= u'a' && (character | 0x20) <= u'z'; }

int HexValue(char16_t character) {
    if (IsDigit(character)) return character - u'0';
    const char16_t lower = character | 0x20;
    return lower >= u'a' && lower <= u'f' ? lower - u'a' + 10 : -1;
}

void AppendCodePoint(std::u16string& text, std::uint32_t codePoint) {
    if (codePoint < 0x10000) {
        text += static_cast<char16_t>(codePoint);
        return;
    }
    text += static_cast<char16_t>(0xd7c0 + (codePoint >> 10));
    text += static_cast<char16_t>(0xdc00 | (codePoint & 0x3ff));
}

std::vector<EntityEntry> ParseEntityNames() {
    std::vector<EntityEntry> entries;
    std::string_view remaining = EntityNames;
    while (!remaining.empty()) {
        const std::string_view item = remaining.substr(0, remaining.find(' '));
        remaining.remove_prefix(item.size() + 1);
        const std::size_t separator = item.find_first_of("=?");
        const std::string name(item.substr(0, separator));
        std::u16string characters;
        for (const char *next = item.data() + separator, *end = item.data() + item.size(); next != end;) {
            std::uint32_t codePoint = 0;
            next = std::from_chars(next + 1, end, codePoint, 16).ptr;
            AppendCodePoint(characters, codePoint);
        }
        if (item[separator] == '?') entries.push_back({name, characters});
        entries.push_back({name + ';', characters});
    }
    std::sort(entries.begin(), entries.end(), [](const EntityEntry& left, const EntityEntry& right) { return left.name < right.name; });
    return entries;
}

const std::vector<EntityEntry>& Entities() {
    static const std::vector<EntityEntry> entries = ParseEntityNames();
    return entries;
}

class EntitySearch {
public:
    bool Advance(char16_t character) {
        if (character > 0x7f) return false;
        const char wanted = static_cast<char>(character);
        const std::size_t index = length;
        const auto characterAt = [index](const EntityEntry& entry) { return index < entry.name.size() ? entry.name[index] : '\0'; };
        const auto newFirst = std::partition_point(first, last, [&](const EntityEntry& entry) { return characterAt(entry) < wanted; });
        const auto newLast = std::partition_point(newFirst, last, [&](const EntityEntry& entry) { return characterAt(entry) == wanted; });
        if (newFirst == newLast || !wanted) return false;
        first = newFirst;
        last = newLast;
        ++length;
        if (first->name.size() == length) match = &*first;
        return true;
    }

    std::size_t Length() const { return length; }
    const EntityEntry* Match() const { return match; }

private:
    std::vector<EntityEntry>::const_iterator first{Entities().begin()};
    std::vector<EntityEntry>::const_iterator last{Entities().end()};
    std::size_t length{0};
    const EntityEntry* match{nullptr};
};

DecodedEntity NotEnoughCharacters(InputStream& source, std::size_t consumed) {
    source.PushBack(consumed);
    return {true, {}};
}

DecodedEntity NotAnEntity(InputStream& source, std::size_t consumed) {
    source.PushBack(consumed);
    return {};
}

DecodedEntity DecodeCodePoint(std::uint32_t codePoint) {
    DecodedEntity result;
    if (!codePoint || codePoint > MaximumCodePoint || (codePoint >= 0xd800 && codePoint <= 0xdfff)) result.characters = ReplacementCharacter;
    else if ((codePoint & ~0x1fu) == 0x80) result.characters = WindowsLatin1Extension[codePoint - 0x80];
    else AppendCodePoint(result.characters, codePoint);
    return result;
}

DecodedEntity ConsumeNumericEntity(InputStream& source, std::size_t consumed, int radix) {
    std::uint32_t codePoint = 0;
    for (int digit = HexValue(source.Current()); digit >= 0 && digit < radix; digit = HexValue(source.Current())) {
        codePoint = std::min<std::uint32_t>(codePoint * radix + digit, MaximumCodePoint + 1);
        source.Advance();
        ++consumed;
        if (source.IsEmpty()) return NotEnoughCharacters(source, consumed);
    }
    if (source.Current() == u';') source.Advance();
    return DecodeCodePoint(codePoint);
}

DecodedEntity ConsumeNamedEntity(InputStream& source, char16_t additionalAllowedCharacter) {
    EntitySearch search;
    char16_t character = 0;
    do {
        character = source.Current();
        if (!search.Advance(character)) break;
        source.Advance();
    } while (!source.IsEmpty());
    if (source.IsEmpty()) return NotEnoughCharacters(source, search.Length());
    if (!search.Match()) return NotAnEntity(source, search.Length());
    const EntityEntry& match = *search.Match();
    if (match.name.size() != search.Length()) {
        source.PushBack(search.Length() - match.name.size());
        character = source.Current();
    }
    const bool continuesAttributeValue = IsLetter(character) || IsDigit(character) || character == u'=';
    if (!match.name.ends_with(';') && additionalAllowedCharacter && continuesAttributeValue) return NotAnEntity(source, match.name.size());
    return {false, match.characters};
}

}

DecodedEntity ConsumeEntity(InputStream& source, char16_t additionalAllowedCharacter) {
    if (source.IsEmpty()) return {true, {}};
    if (IsLetter(source.Current())) return ConsumeNamedEntity(source, additionalAllowedCharacter);
    if (source.Current() != u'#') return {};
    source.Advance();
    if (source.IsEmpty()) return NotEnoughCharacters(source, 1);
    if (IsDigit(source.Current())) return ConsumeNumericEntity(source, 1, 10);
    if (source.Current() != u'x' && source.Current() != u'X') return NotAnEntity(source, 1);
    source.Advance();
    if (source.IsEmpty()) return NotEnoughCharacters(source, 2);
    if (HexValue(source.Current()) >= 0) return ConsumeNumericEntity(source, 2, 16);
    return NotAnEntity(source, 2);
}

}
