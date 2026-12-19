/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2014 University of Washington. All rights reserved.
 * Copyright (C) 2017-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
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
 *
 * Derived from Source/WTF/wtf/JSONValues.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/ApiBridgeExports.hpp"
#include "prx/libSceJsc/include/WtfJsonEscapeExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <stdexcept>

namespace {

using Jsc::WtfAbi::StringBuilder;
using Jsc::WtfAbi::StringView;

char LowerNibbleToASCIIHexDigit(std::uint8_t value) {
    std::uint8_t nibble = value & 0xF;
    return static_cast<char>(nibble + (nibble < 10 ? '0' : 'A' - 10));
}

char UpperNibbleToASCIIHexDigit(std::uint8_t value) {
    std::uint8_t nibble = value >> 4;
    return static_cast<char>(nibble + (nibble < 10 ? '0' : 'A' - 10));
}

template<std::size_t Count> void AppendLiteral(Jsc::StringBuilderAppendCharacters append, StringBuilder* builder, const char (&characters)[Count]) {
    append(builder, reinterpret_cast<const unsigned char*>(characters), Count - 1);
}

template<typename CharacterType> void EscapeString(Jsc::StringBuilderAppendCharacters append, StringBuilder* builder, const CharacterType* characters, unsigned length) {
    for (unsigned i = 0; i < length; ++i) {
        const char16_t codeUnit = characters[i];
        switch (codeUnit) {
        case '\b':
            AppendLiteral(append, builder, "\\b");
            continue;
        case '\f':
            AppendLiteral(append, builder, "\\f");
            continue;
        case '\n':
            AppendLiteral(append, builder, "\\n");
            continue;
        case '\r':
            AppendLiteral(append, builder, "\\r");
            continue;
        case '\t':
            AppendLiteral(append, builder, "\\t");
            continue;
        case '\\':
            AppendLiteral(append, builder, "\\\\");
            continue;
        case '"':
            AppendLiteral(append, builder, "\\\"");
            continue;
        }
        if (codeUnit >= 32 && codeUnit < 127 && codeUnit != '<' && codeUnit != '>') {
            const auto character = static_cast<unsigned char>(codeUnit);
            append(builder, &character, 1);
            continue;
        }
        const auto upper = static_cast<std::uint8_t>(codeUnit >> 8);
        const auto lower = static_cast<std::uint8_t>(codeUnit);
        const unsigned char escaped[] = {'\\', 'u',
            static_cast<unsigned char>(UpperNibbleToASCIIHexDigit(upper)), static_cast<unsigned char>(LowerNibbleToASCIIHexDigit(upper)),
            static_cast<unsigned char>(UpperNibbleToASCIIHexDigit(lower)), static_cast<unsigned char>(LowerNibbleToASCIIHexDigit(lower))};
        append(builder, escaped, sizeof(escaped));
    }
}

}

extern "C" {

void APS5_VABI _ZN3WTF8JSONImpl5Value12escapeStringERNS_13StringBuilderENS_10StringViewE(StringBuilder* builder, StringView string) {
    if (!builder) throw std::invalid_argument("WTF::JSONImpl::Value::escapeString: null builder");
    if (!string.length) return;
    if (!string.characters) throw std::invalid_argument("WTF::JSONImpl::Value::escapeString: null characters");
    const auto append = Jsc::BridgedAppendStringBuilderCharacters(__func__);
    if (string.is8Bit) EscapeString(append, builder, static_cast<const unsigned char*>(string.characters), string.length);
    else EscapeString(append, builder, static_cast<const char16_t*>(string.characters), string.length);
}

}
