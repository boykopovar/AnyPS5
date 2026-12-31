/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
 * Copyright (C) 2009 Torch Mobile, Inc. http://www.torchmobile.com/
 * Copyright (C) 2013 Google, Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/InputStreamPreprocessor.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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
    Copyright (C) 2004-2016 Apple Inc. All rights reserved.

    Derived from Source/WebCore/platform/text/SegmentedString.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138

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

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"

namespace NKWebKit::Html {

namespace {

constexpr std::size_t CompactionThreshold = 1u << 16;
constexpr char16_t ReplacementCharacter = 0xfffd;

}

void InputStream::Append(std::u16string_view newText) {
    if (position >= CompactionThreshold) {
        text.erase(0, position);
        position = 0;
    }
    text += newText;
}

void InputStream::Close() {
    if (isClosed) return;
    text += u'\0';
    isClosed = true;
}

template <typename TEqual>
MatchResult InputStream::advancePast(std::string_view literal, TEqual equal) {
    if (literal.size() > Length()) return MatchResult::NotEnoughCharacters;
    for (std::size_t index = 0; index < literal.size(); ++index) {
        if (!equal(text[position + index], literal[index])) return MatchResult::DidNotMatch;
    }
    position += literal.size();
    return MatchResult::DidMatch;
}

MatchResult InputStream::AdvancePast(std::string_view literal) {
    return advancePast(literal, [](char16_t character, char expected) { return character == static_cast<unsigned char>(expected); });
}

MatchResult InputStream::AdvancePastIgnoringCase(std::string_view lowercaseLetters) {
    return advancePast(lowercaseLetters, [](char16_t character, char expected) { return (character | 0x20) == static_cast<unsigned char>(expected); });
}

bool InputPreprocessor::Peek(InputStream& source, bool skipNullCharacters) {
    for (;;) {
        if (source.IsEmpty()) return false;
        current = source.Current();
        if (current == u'\n' && skipNextNewline) {
            skipNextNewline = false;
            source.Advance();
            if (source.IsEmpty()) return false;
            current = source.Current();
        }
        if (current == u'\r') {
            current = u'\n';
            skipNextNewline = true;
            return true;
        }
        skipNextNewline = false;
        if (current || source.IsAtEndOfFile()) return true;
        if (!skipNullCharacters) {
            current = ReplacementCharacter;
            return true;
        }
        source.Advance();
    }
}

bool InputPreprocessor::Advance(InputStream& source, bool skipNullCharacters) {
    source.Advance();
    return Peek(source, skipNullCharacters);
}

}
