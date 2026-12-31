/*
 * Copyright (C) 2013 Google, Inc. All Rights Reserved.
 * Copyright (C) 2015-2021 Apple Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLToken.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2013 Google, Inc. All Rights Reserved.
 * Copyright (C) 2015 Apple Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/AtomHTMLToken.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlToken.hpp"

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace NKWebKit::Html {

void RawToken::Clear() {
    type = TokenType::Uninitialized;
    data.clear();
    isSelfClosing = false;
    attributes.clear();
    doctype = {};
}

Token::Token(RawToken&& token) : type(token.type) {
    switch (type) {
    case TokenType::Doctype:
        name = WtfAbi::AtomFrom(token.data);
        doctype = std::move(token.doctype);
        break;
    case TokenType::StartTag:
    case TokenType::EndTag: {
        isSelfClosing = token.isSelfClosing;
        tagName = Markup::FindTagName(token.data);
        if (tagName == TagName::Unknown) name = WtfAbi::AtomFrom(token.data);
        std::unordered_set<const WtfAbi::StringImpl*> seen;
        for (const RawAttribute& attribute : token.attributes) {
            if (attribute.name.empty()) continue;
            Markup::Name attributeName(WtfAbi::String(), WtfAbi::AtomFrom(attribute.name), WtfAbi::String());
            if (seen.insert(attributeName.LocalName()).second)
                attributes.push_back({std::move(attributeName), WtfAbi::AtomFrom(attribute.value)});
            else
                hasDuplicateAttribute = true;
        }
        break;
    }
    case TokenType::Comment:
    case TokenType::Character:
        characters = std::move(token.data);
        break;
    case TokenType::Uninitialized:
    case TokenType::EndOfFile:
        break;
    }
}

Token::Token(TokenType tokenType, TagName tag, std::vector<Dom::NewAttribute> tagAttributes)
    : type(tokenType), tagName(tag), attributes(std::move(tagAttributes)) {}

const WtfAbi::String& Token::Name() const {
    return name.impl ? name : Markup::TagNameString(tagName);
}

const Dom::NewAttribute* Token::FindAttribute(Markup::NodeName attributeName) const {
    const WebCore::QualifiedNameImpl& wanted = *Markup::NameForNode(attributeName).Get();
    const auto found = std::find_if(attributes.begin(), attributes.end(), [&](const Dom::NewAttribute& attribute) { return Markup::NamesMatch(*attribute.name.Get(), wanted); });
    return found == attributes.end() ? nullptr : &*found;
}

}
