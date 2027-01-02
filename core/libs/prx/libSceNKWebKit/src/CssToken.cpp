// Copyright 2014 The Chromium Authors. All rights reserved.
// Copyright (C) 2016-2021 Apple Inc. All rights reserved.
//
// Derived from Source/WebCore/css/parser/CSSParserToken.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
// Derived from Source/WebCore/css/parser/CSSParserTokenRange.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/CssToken.hpp"

namespace NKWebKit::Css {

namespace {

constexpr unsigned LongestMergedNumber = 15;

TextView JoinIfAdjacent(const TextView& left, const TextView& right) {
    const std::size_t size = std::size_t{left.length} * (left.is8Bit ? 1 : 2);
    if (left.is8Bit != right.is8Bit || static_cast<const unsigned char*>(left.data) + size != right.data) return {};
    return WtfAbi::StringView{left.data, left.length + right.length, left.is8Bit};
}

}

Token::Token(TokenType kind, BlockType block)
    : type(static_cast<std::uint32_t>(kind)), blockType(static_cast<std::uint32_t>(block)), numericType(0), numericSign(0)
    , nonUnitPrefixLength(0), valueIs8Bit(0), valueLength(0), valueData(nullptr), numericValue(0) {}

Token::Token(TokenType kind, const TextView& text, BlockType block) : Token(kind, block) {
    setText(text);
}

Token Token::OfDelimiter(char16_t unit) {
    Token token(TokenType::Delimiter);
    token.delimiter = unit;
    return token;
}

Token Token::OfHash(HashType hash, const TextView& text) {
    Token token(TokenType::Hash);
    token.setText(text);
    token.hashType = static_cast<std::uint32_t>(hash);
    return token;
}

Token Token::OfNumber(double number, NumericType kind, NumericSign sign, const TextView& originalText) {
    Token token(TokenType::Number);
    token.setText(originalText);
    token.numericType = static_cast<std::uint32_t>(kind);
    token.numericSign = static_cast<std::uint32_t>(sign);
    token.numericValue = number;
    return token;
}

void Token::setText(const TextView& text) {
    valueLength = text.length;
    valueIs8Bit = text.is8Bit;
    valueData = text.data;
}

void Token::ConvertToDimension(const TextView& unitText) {
    const TextView number = Value();
    const TextView joined = number.length <= LongestMergedNumber ? JoinIfAdjacent(number, unitText) : TextView();
    type = static_cast<std::uint32_t>(TokenType::Dimension);
    nonUnitPrefixLength = joined.data ? number.length : 0;
    setText(joined.data ? joined : unitText);
}

void Token::ConvertToPercentage() {
    type = static_cast<std::uint32_t>(TokenType::Percentage);
}

const Token& TokenRange::EndToken() {
    static const Token end(TokenType::EndOfFile);
    return end;
}

const Token& TokenRange::ConsumeIncludingWhitespace() {
    const Token& token = Consume();
    ConsumeWhitespace();
    return token;
}

void TokenRange::ConsumeWhitespace() {
    while (Peek().Type() == TokenType::Whitespace) ++first;
}

unsigned TokenRange::skipComponentValue() {
    unsigned depth = 0;
    do {
        const BlockType block = Consume().Block();
        if (block == BlockType::Start) ++depth;
        else if (block == BlockType::End) --depth;
    } while (depth && first < last);
    return depth;
}

TokenRange TokenRange::ConsumeBlock() {
    const Token* begin = first + 1;
    const bool isOpen = skipComponentValue();
    return TokenRange(begin, isOpen ? first : first - 1);
}

void TokenRange::ConsumeComponentValue() {
    skipComponentValue();
}

}
