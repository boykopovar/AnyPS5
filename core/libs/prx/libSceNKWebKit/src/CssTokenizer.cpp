// Copyright 2015 The Chromium Authors. All rights reserved.
// Copyright (C) 2016-2021 Apple Inc. All rights reserved.
//
// Derived from Source/WebCore/css/parser/CSSTokenizer.cpp@5b9a715490246c58c0957c2d1e8102c5f965d98f
// Derived from Source/WebCore/css/parser/CSSTokenizer.cpp@43f3e97af583e463b214bdee5b6277e568522d2e
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//    * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//    * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//    * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Copyright 2014 The Chromium Authors. All rights reserved.
// Copyright (C) 2016 Apple Inc. All rights reserved.
//
// Derived from Source/WebCore/css/parser/CSSTokenizerInputStream.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//    * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//    * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//    * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <limits>

namespace NKWebKit::Css {

namespace {

constexpr unsigned UnitsPerTokenGuess = 3;
constexpr unsigned LongestEscape = 6;
constexpr unsigned LongestRangeNumber = 6;
constexpr char32_t LastCodePoint = 0x10ffff;

bool IsSurrogate(char32_t character) { return (character & ~char32_t{0x7ff}) == 0xd800; }

bool IsUnprintable(char16_t unit) {
    return unit <= 0x8 || unit == 0xb || (unit >= 0xe && unit <= 0x1f) || unit == 0x7f;
}

bool EndsUrlFastPath(char16_t unit) {
    return unit <= ' ' || unit == '\\' || unit == '"' || unit == '\'' || unit == '(' || unit == 0x7f;
}

WtfAbi::String Preprocess(const WtfAbi::String& source) {
    const TextView text(source);
    std::u16string units;
    for (unsigned index = 0; index < text.length; ++index) {
        const char16_t unit = text[index];
        const bool isLead = (unit & 0xfc00) == 0xd800 && index + 1 < text.length && (text[index + 1] & 0xfc00) == 0xdc00;
        const bool isTrail = (unit & 0xfc00) == 0xdc00 && index && (text[index - 1] & 0xfc00) == 0xd800;
        if (unit && (!IsSurrogate(unit) || isLead || isTrail)) continue;
        if (units.empty()) units = text.Units();
        units[index] = ReplacementCharacter;
    }
    return units.empty() ? source : WtfAbi::MakeString(units);
}

double ParseNumber(const TextView& text) {
    bool isValid = false;
    const double number = text.is8Bit
        ? _ZN3WTF18charactersToDoubleEPKhmPb(static_cast<const unsigned char*>(text.data), text.length, &isValid)
        : _ZN3WTF18charactersToDoubleEPKDsmPb(static_cast<const char16_t*>(text.data), text.length, &isValid);
    return isValid ? number : 0;
}

void AppendCharacter(std::u16string& units, char32_t character) {
    if (character <= std::numeric_limits<char16_t>::max()) {
        units += static_cast<char16_t>(character);
        return;
    }
    units += static_cast<char16_t>(0xd7c0 + (character >> 10));
    units += static_cast<char16_t>(0xdc00 | (character & 0x3ff));
}

unsigned HexDigitValue(char16_t unit) {
    return IsAsciiDigit(unit) ? unit - '0' : (unit | 0x20) - 'a' + 10;
}

}

Tokenizer::Tokenizer(const WtfAbi::String& source) : input(Preprocess(source)) {
    text = TextView(input);
    if (input.impl != source.impl) strings.push_back(input);
    tokens.reserve(text.length / UnitsPerTokenGuess);
    for (Token token = nextToken(); token.Type() != TokenType::EndOfFile; token = nextToken()) {
        if (token.Type() != TokenType::Comment) tokens.push_back(token);
    }
}

char16_t Tokenizer::consume() {
    const char16_t unit = peek();
    if (position < text.length) ++position;
    return unit;
}

bool Tokenizer::consumeIfNext(char16_t unit) {
    if (peek() != unit) return false;
    ++position;
    return true;
}

unsigned Tokenizer::skipDigits(unsigned lookahead) const {
    while (IsAsciiDigit(peek(lookahead))) ++lookahead;
    return lookahead;
}

void Tokenizer::skipSpace() {
    while (IsSpace(peek())) ++position;
}

void Tokenizer::skipOneSpace() {
    if (peek() == '\r' && peek(1) == '\n') position += 2;
    else if (IsSpace(peek())) ++position;
}

void Tokenizer::skipComment() {
    for (char16_t unit = consume(); unit;) {
        const bool mayEnd = unit == '*';
        unit = consume();
        if (mayEnd && unit == '/') return;
    }
}

TextView Tokenizer::take(unsigned length) {
    const TextView part = text.Part(position, length);
    position += length;
    return part;
}

TextView Tokenizer::keep(const std::u16string& units) {
    return TextView(strings.emplace_back(WtfAbi::MakeString(units)));
}

bool Tokenizer::startsNumber(char16_t first, unsigned lookahead) const {
    if (first == '+' || first == '-') return IsAsciiDigit(peek(lookahead)) || (peek(lookahead) == '.' && IsAsciiDigit(peek(lookahead + 1)));
    return first == '.' && IsAsciiDigit(peek(lookahead));
}

bool Tokenizer::startsIdentifier(unsigned lookahead) const {
    const char16_t first = peek(lookahead);
    if (IsNameStart(first) || startsEscape(lookahead)) return true;
    return first == '-' && (IsNameStart(peek(lookahead + 1)) || peek(lookahead + 1) == '-' || startsEscape(lookahead + 1));
}

bool Tokenizer::startsUnicodeRange() const {
    const bool isRange = (peek() == 'u' || peek() == 'U') && peek(1) == '+' && (IsAsciiHexDigit(peek(2)) || peek(2) == '?');
    return isRange && ProgramWebKitVersion() == WebKitVersion::V610;
}

Token Tokenizer::startBlock(TokenType kind) {
    blocks.push_back(kind);
    return Token(kind, BlockType::Start);
}

Token Tokenizer::endBlock(TokenType kind, TokenType startKind) {
    if (blocks.empty() || blocks.back() != startKind) return Token(kind);
    blocks.pop_back();
    return Token(kind, BlockType::End);
}

Token Tokenizer::matchOrDelimiter(char16_t unit, TokenType match) {
    return consumeIfNext('=') ? Token(match) : Token::OfDelimiter(unit);
}

Token Tokenizer::nextToken() {
    const char16_t unit = peek();
    if (IsAsciiDigit(unit) || startsNumber(unit, 1)) return consumeNumeric();
    if (unit == '-' && peek(1) == '-' && peek(2) == '>') {
        position += 3;
        return Token(TokenType::CommentClose);
    }
    if (startsUnicodeRange()) return consumeUnicodeRange();
    if (startsIdentifier(0)) return consumeIdentifierLike();
    consume();
    switch (unit) {
    case '\0':
        return Token(TokenType::EndOfFile);
    case '\t':
    case '\n':
    case '\f':
    case '\r':
    case ' ':
        skipSpace();
        return Token(TokenType::Whitespace);
    case '"':
    case '\'':
        return consumeQuoted(unit);
    case '#':
        if (!IsNameUnit(peek()) && !startsEscape(0)) return Token::OfDelimiter(unit);
        {
            const HashType hash = startsIdentifier(0) ? HashType::Id : HashType::Unrestricted;
            return Token::OfHash(hash, consumeName());
        }
    case '@':
        return startsIdentifier(0) ? Token(TokenType::AtKeyword, consumeName()) : Token::OfDelimiter(unit);
    case '/':
        if (!consumeIfNext('*')) return Token::OfDelimiter(unit);
        skipComment();
        return Token(TokenType::Comment);
    case '<':
        if (peek() != '!' || peek(1) != '-' || peek(2) != '-') return Token::OfDelimiter(unit);
        position += 3;
        return Token(TokenType::CommentOpen);
    case '|':
        return consumeIfNext('|') ? Token(TokenType::Column) : matchOrDelimiter(unit, TokenType::DashMatch);
    case '*':
        return matchOrDelimiter(unit, TokenType::SubstringMatch);
    case '^':
        return matchOrDelimiter(unit, TokenType::PrefixMatch);
    case '$':
        return matchOrDelimiter(unit, TokenType::SuffixMatch);
    case '~':
        return matchOrDelimiter(unit, TokenType::IncludeMatch);
    case ',':
        return Token(TokenType::Comma);
    case ':':
        return Token(TokenType::Colon);
    case ';':
        return Token(TokenType::Semicolon);
    case '(':
        return startBlock(TokenType::LeftParenthesis);
    case '[':
        return startBlock(TokenType::LeftBracket);
    case '{':
        return startBlock(TokenType::LeftBrace);
    case ')':
        return endBlock(TokenType::RightParenthesis, TokenType::LeftParenthesis);
    case ']':
        return endBlock(TokenType::RightBracket, TokenType::LeftBracket);
    case '}':
        return endBlock(TokenType::RightBrace, TokenType::LeftBrace);
    default:
        return Token::OfDelimiter(unit);
    }
}

Token Tokenizer::consumeNumeric() {
    const char16_t first = peek();
    const NumericSign sign = first == '+' ? NumericSign::Plus : first == '-' ? NumericSign::Minus : NumericSign::None;
    NumericType kind = NumericType::Integer;
    unsigned length = skipDigits(sign == NumericSign::None ? 0 : 1);
    if (peek(length) == '.' && IsAsciiDigit(peek(length + 1))) {
        kind = NumericType::Number;
        length = skipDigits(length + 2);
    }
    if (peek(length) == 'E' || peek(length) == 'e') {
        const char16_t next = peek(length + 1);
        const unsigned digits = length + (next == '+' || next == '-' ? 2 : 1);
        if (IsAsciiDigit(peek(digits))) {
            kind = NumericType::Number;
            length = skipDigits(digits);
        }
    }
    const TextView number = take(length);
    Token token = Token::OfNumber(ParseNumber(number), kind, sign, number);
    if (startsIdentifier(0)) token.ConvertToDimension(consumeName());
    else if (consumeIfNext('%')) token.ConvertToPercentage();
    return token;
}

Token Tokenizer::consumeIdentifierLike() {
    const TextView name = consumeName();
    if (!consumeIfNext('(')) return Token(TokenType::Ident, name);
    if (EqualsIgnoringAsciiCase(name, "url")) {
        skipSpace();
        if (peek() != '"' && peek() != '\'') return consumeUrl();
    }
    blocks.push_back(TokenType::LeftParenthesis);
    return Token(TokenType::Function, name, BlockType::Start);
}

Token Tokenizer::consumeQuoted(char16_t quote) {
    unsigned length = 0;
    while (peek(length) && peek(length) != quote && peek(length) != '\\' && !IsNewLine(peek(length))) ++length;
    if (peek(length) == quote) {
        const TextView value = take(length);
        ++position;
        return Token(TokenType::String, value);
    }
    if (IsNewLine(peek(length))) {
        position += length;
        return Token(TokenType::BadString);
    }
    std::u16string units;
    while (!IsNewLine(peek())) {
        const char16_t unit = consume();
        if (unit == quote || !unit) return Token(TokenType::String, keep(units));
        if (unit != '\\') units += unit;
        else if (IsNewLine(peek())) skipOneSpace();
        else if (peek()) AppendCharacter(units, consumeEscape());
    }
    return Token(TokenType::BadString);
}

Token Tokenizer::consumeUrl() {
    unsigned length = 0;
    while (peek(length) != ')' && !EndsUrlFastPath(peek(length))) ++length;
    if (peek(length) == ')') {
        const TextView value = take(length);
        ++position;
        return Token(TokenType::Url, value);
    }
    std::u16string units;
    while (true) {
        const char16_t unit = consume();
        if (unit == ')' || !unit) return Token(TokenType::Url, keep(units));
        if (IsSpace(unit)) {
            skipSpace();
            if (consumeIfNext(')') || !peek()) return Token(TokenType::Url, keep(units));
            break;
        }
        if (unit == '"' || unit == '\'' || unit == '(' || IsUnprintable(unit)) break;
        if (unit != '\\') units += unit;
        else if (!IsNewLine(peek())) AppendCharacter(units, consumeEscape());
        else break;
    }
    for (char16_t unit = consume(); unit && unit != ')'; unit = consume()) {
        if (unit == '\\' && !IsNewLine(peek())) consumeEscape();
    }
    return Token(TokenType::BadUrl);
}

Token Tokenizer::consumeUnicodeRange() {
    position += 2;
    unsigned remaining = consumeHexDigits(LongestRangeNumber);
    if (remaining && peek() == '?') {
        for (; remaining && peek() == '?'; --remaining) ++position;
    } else if (peek() == '-' && IsAsciiHexDigit(peek(1))) {
        ++position;
        consumeHexDigits(LongestRangeNumber);
    }
    return Token(TokenType::UnicodeRange);
}

unsigned Tokenizer::consumeHexDigits(unsigned limit) {
    for (; limit && IsAsciiHexDigit(peek()); --limit) ++position;
    return limit;
}

TextView Tokenizer::consumeName() {
    unsigned length = 0;
    while (IsNameUnit(peek(length))) ++length;
    if (peek(length) != '\\') return take(length);
    std::u16string units;
    while (true) {
        if (IsNameUnit(peek())) {
            units += consume();
        } else if (startsEscape(0)) {
            ++position;
            AppendCharacter(units, consumeEscape());
        } else {
            return keep(units);
        }
    }
}

char32_t Tokenizer::consumeEscape() {
    const char16_t unit = consume();
    if (!unit) return ReplacementCharacter;
    if (!IsAsciiHexDigit(unit)) return unit;
    char32_t character = HexDigitValue(unit);
    for (unsigned digits = 1; digits < LongestEscape && IsAsciiHexDigit(peek()); ++digits) character = character * 16 + HexDigitValue(consume());
    skipOneSpace();
    return !character || IsSurrogate(character) || character > LastCodePoint ? ReplacementCharacter : character;
}

}
