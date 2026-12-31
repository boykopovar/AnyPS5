/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2015-2021 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLDocumentParser.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <utility>

namespace NKWebKit::Html {

DocumentParser::DocumentParser(Dom::Document& document)
    : document(&document), treeBuilder(document, tokenizer) {}

void DocumentParser::BeginPlainText() {
    if (std::exchange(hasBegunPlainText, true)) return;
    const Dom::NewAttribute style{Markup::NameForNode(Markup::NodeName::styleAttr), WtfAbi::AtomFrom(u"word-wrap: break-word; white-space: pre-wrap;")};
    treeBuilder.ConstructTree(Token(TokenType::StartTag, TagName::pre, {style}));
    treeBuilder.KeepLeadingNewline();
    tokenizer.SetPlaintextState();
}

void DocumentParser::Append(std::u16string_view text) {
    input.Append(text);
    pumpTokenizer();
}

void DocumentParser::Finish() {
    if (input.IsClosed()) return;
    input.Close();
    pumpTokenizer();
}

void DocumentParser::pumpTokenizer() {
    while (RawToken* rawToken = tokenizer.NextToken(input)) {
        Token token(std::move(*rawToken));
        rawToken->Clear();
        const bool removesBody = token.Type() == TokenType::StartTag && token.Tag() == TagName::frameset;
        treeBuilder.ConstructTree(std::move(token));
        if (titleMayHaveChanged && (removesBody || isInTitle())) titleMayHaveChanged();
    }
}

bool DocumentParser::isInTitle() {
    const Dom::Element* element = treeBuilder.OpenTextElement();
    return element && Dom::HasElementName(*element, Dom::ElementName::HTML_title);
}

Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, bool isScriptingEnabled) {
    return ParseDocument(text, {true, isScriptingEnabled, {}}, {});
}

Dom::Ref<Dom::Document> ParseDocument(std::u16string_view text, const Dom::ParserEnvironment& environment, const WtfAbi::URL& url) {
    Dom::Ref<Dom::Document> document = Dom::CreateDocument(true, environment, url);
    DocumentParser parser(*document);
    parser.Append(text);
    parser.Finish();
    return document;
}

Dom::Ref<Dom::Document> CreateTextDocument(const Dom::ParserEnvironment& environment, const WtfAbi::URL& url) {
    Dom::Ref<Dom::Document> document = Dom::CreateDocument(true, environment, url);
    document->documentClasses |= WebCoreAbi::DocumentClassText;
    Dom::SetCompatibilityMode(*document, Dom::CompatibilityMode::Quirks);
    document->compatibilityModeLocked = true;
    return document;
}

}
