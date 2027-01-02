// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/css/parser/CSSParserImpl.cpp
// Copyright 2014 The Chromium Authors. All rights reserved.
// Copyright (C) 2016-2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/SheetImports.hpp"

#include "prx/libSceNKWebKit/src/CssSelectorParser.hpp"
#include "prx/libSceNKWebKit/src/CssSelectorQuery.hpp"
#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/DocumentFiles.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

using Css::EqualsIgnoringAsciiCase;
using Css::Token;
using Css::TokenRange;
using Css::TokenType;

enum class Allowed : std::uint8_t { Charset, LayerStatement, Import, Namespace, Regular };
enum class Validity : std::uint8_t { Valid, Invalid, Unknown };

std::optional<Css::TextView> ConsumeStringOrAddress(TokenRange& range) {
    const auto& token = range.Peek();
    if (token.Type() == TokenType::String || token.Type() == TokenType::Url) return range.ConsumeIncludingWhitespace().Value();
    if (token.Type() != TokenType::Function || !EqualsIgnoringAsciiCase(token.Value(), "url")) return std::nullopt;
    auto contents = range.ConsumeBlock();
    const auto& address = contents.ConsumeIncludingWhitespace();
    if (address.Type() == TokenType::BadString || !contents.AtEnd()) return std::nullopt;
    return address.Value();
}

bool IsCharset(TokenRange prelude) {
    return prelude.ConsumeIncludingWhitespace().Type() == TokenType::String && prelude.AtEnd();
}

bool IsNamespace(TokenRange prelude) {
    if (prelude.Peek().Type() == TokenType::Ident) prelude.ConsumeIncludingWhitespace();
    return ConsumeStringOrAddress(prelude) && prelude.AtEnd();
}

bool ConsumeLayerName(TokenRange& range) {
    while (range.Consume().Type() == TokenType::Ident) {
        if (!range.Peek().IsDelimiter(u'.')) {
            range.ConsumeWhitespace();
            return true;
        }
        range.Consume();
    }
    return false;
}

bool IsLayerList(TokenRange prelude) {
    while (ConsumeLayerName(prelude)) {
        if (prelude.AtEnd()) return true;
        if (prelude.ConsumeIncludingWhitespace().Type() != TokenType::Comma) return false;
    }
    return false;
}

Validity ValidityOfBlockRule(const Css::TextView& name, const TokenRange& prelude) {
    if (EqualsIgnoringAsciiCase(name, "media")) return Validity::Valid;
    if (EqualsIgnoringAsciiCase(name, "font-face")) return prelude.AtEnd() ? Validity::Valid : Validity::Invalid;
    return Validity::Unknown;
}

bool IsStyledByBlockRule(const Css::TextView& name, const TokenRange& prelude) {
    const auto isOneOf = [&](std::initializer_list<std::string_view> names) {
        return std::ranges::any_of(names, [&](std::string_view known) { return EqualsIgnoringAsciiCase(name, known); });
    };
    if (isOneOf({"font-face"})) return ValidityOfBlockRule(name, prelude) == Validity::Valid;
    if (isOneOf({"-webkit-keyframes", "keyframes", "page", "supports"})) return true;
    if (ProgramWebKitVersion() == WebKitVersion::V610) return false;
    if (isOneOf({"font-palette-values", "layer"})) return true;
    return ProgramWebKitVersion() == WebKitVersion::V616 && isOneOf({"container", "counter-style", "font-feature-values", "property"});
}

bool MayApply(TokenRange media) {
    if (media.AtEnd()) return true;
    while (!media.AtEnd()) {
        const auto& first = media.ConsumeIncludingWhitespace();
        if (first.Type() != TokenType::Ident || !(media.AtEnd() || media.Peek().Type() == TokenType::Comma) || !IsOtherMedium(Lowered(first.Value().Units()))) return true;
        if (!media.AtEnd()) media.ConsumeIncludingWhitespace();
    }
    return false;
}

bool HasDeclaration(TokenRange block) {
    while (!block.AtEnd()) {
        if (block.Peek().Type() == TokenType::LeftBrace) {
            if (ProgramWebKitVersion() == WebKitVersion::V616) return true;
            while (!block.AtEnd() && block.Peek().Type() != TokenType::Semicolon) block.ConsumeComponentValue();
            continue;
        }
        const bool isName = block.ConsumeIncludingWhitespace().Type() == TokenType::Ident;
        if (!isName || block.Peek().Type() != TokenType::Colon) continue;
        block.ConsumeIncludingWhitespace();
        if (!block.AtEnd() && block.Peek().Type() != TokenType::Semicolon) return true;
    }
    return false;
}

bool IsNamePart(const Css::Selector& part) {
    return part.Match() == Css::MatchType::Tag || part.Match() == Css::MatchType::Id || part.Match() == Css::MatchType::Class;
}

std::size_t CountOf(const Css::SelectorList& list) {
    std::size_t count = 0;
    for (const auto* selector = list.First(); selector; selector = Css::SelectorList::NextInList(selector)) ++count;
    return count;
}

bool HasOnlyNames(const Css::SelectorList& list) {
    for (const auto* selector = list.First(); selector; selector = Css::SelectorList::NextInList(selector)) {
        for (const auto* part = selector; part; part = part->Next()) {
            if (!IsNamePart(*part)) return false;
        }
    }
    return true;
}

class StyleChange {
public:
    explicit StyleChange(Dom::Document& document) : document(document) {
        context.isQuirky = Dom::InQuirksMode(document);
        for (const auto* node = Dom::FirstChild(document); node; node = Dom::NextInTree(*node, nullptr)) ++nodes;
    }

    bool IsMadeBy(TokenRange range, bool applies, int depth) {
        constexpr int kDeepestMedia = 64;
        if (depth > kDeepestMedia) return true;
        bool mayNameLayers = depth == 0;
        while (!range.AtEnd()) {
            const auto type = range.Peek().Type();
            if (type == TokenType::Whitespace || type == TokenType::CommentOpen || type == TokenType::CommentClose) {
                range.Consume();
                continue;
            }
            const bool isAtRule = type == TokenType::AtKeyword;
            const auto name = isAtRule ? range.ConsumeIncludingWhitespace().Value() : Css::TextView();
            const auto* start = range.Begin();
            while (!range.AtEnd() && range.Peek().Type() != TokenType::LeftBrace && !(isAtRule && range.Peek().Type() == TokenType::Semicolon)) range.ConsumeComponentValue();
            const TokenRange prelude(start, range.Begin());
            if (range.AtEnd() || range.Peek().Type() == TokenType::Semicolon) {
                range.Consume();
                if (isAtRule && EqualsIgnoringAsciiCase(name, "layer") && IsLayerList(prelude) && !mayNameLayers && ProgramWebKitVersion() != WebKitVersion::V610) return true;
                if (isAtRule && endsLayerNames(name, prelude)) mayNameLayers = false;
                continue;
            }
            const auto block = range.ConsumeBlock();
            if (isAtRule && EqualsIgnoringAsciiCase(name, "media")) {
                if (IsMadeBy(block, applies && MayApply(prelude), depth + 1)) return true;
                mayNameLayers = false;
            } else if (isAtRule) {
                if (IsStyledByBlockRule(name, prelude)) return true;
            } else if (const auto selectors = Css::SelectorParser::Parse(prelude, context); !selectors.IsEmpty()) {
                if (applies && HasDeclaration(block) && mayMatchElement(selectors)) return true;
                mayNameLayers = false;
            }
        }
        return false;
    }

private:
    static bool endsLayerNames(const Css::TextView& name, TokenRange prelude) {
        return EqualsIgnoringAsciiCase(name, "import") ? ConsumeStringOrAddress(prelude).has_value() : EqualsIgnoringAsciiCase(name, "namespace") && IsNamespace(prelude);
    }

    bool mayMatchElement(const Css::SelectorList& selectors) {
        constexpr std::size_t kMostSteps = 2000000;
        const std::size_t cost = nodes * CountOf(selectors);
        if (!HasOnlyNames(selectors) || cost > kMostSteps - steps) return true;
        steps += cost;
        return !Css::FindElements(document, selectors, true).empty();
    }

    Dom::Document& document;
    Css::SelectorContext context;
    std::size_t nodes{};
    std::size_t steps{};
};

class RuleReader {
public:
    explicit RuleReader(SheetFiles& files) : files(files) {}

    void Read(TokenRange range) {
        while (!range.AtEnd()) {
            switch (range.Peek().Type()) {
            case TokenType::Whitespace:
                range.ConsumeWhitespace();
                break;
            case TokenType::CommentOpen:
            case TokenType::CommentClose:
                range.Consume();
                break;
            case TokenType::AtKeyword:
                readAtRule(range);
                break;
            default:
                readStyleRule(range);
            }
        }
    }

private:
    void readAtRule(TokenRange& range) {
        const auto name = range.ConsumeIncludingWhitespace().Value();
        const auto* start = range.Begin();
        while (!range.AtEnd() && range.Peek().Type() != TokenType::LeftBrace && range.Peek().Type() != TokenType::Semicolon) range.ConsumeComponentValue();
        const TokenRange prelude(start, range.Begin());
        if (range.AtEnd() || range.Peek().Type() == TokenType::Semicolon) {
            range.Consume();
            return readStatement(name, prelude);
        }
        auto block = range.ConsumeBlock();
        keepAddresses(block);
        endImports(ValidityOfBlockRule(name, prelude));
    }

    void readStatement(const Css::TextView& name, TokenRange prelude) {
        const bool hasLayers = ProgramWebKitVersion() != WebKitVersion::V610;
        if (allowed == Allowed::Charset && EqualsIgnoringAsciiCase(name, "charset")) {
            if (IsCharset(prelude)) allowed = hasLayers ? Allowed::LayerStatement : Allowed::Import;
        } else if (allowed <= Allowed::Import && EqualsIgnoringAsciiCase(name, "import")) {
            readImport(prelude);
        } else if (allowed <= Allowed::Namespace && EqualsIgnoringAsciiCase(name, "namespace")) {
            if (IsNamespace(prelude)) allowed = Allowed::Namespace;
        } else if (hasLayers && EqualsIgnoringAsciiCase(name, "layer") && IsLayerList(prelude)) {
            allowed = allowed <= Allowed::LayerStatement ? Allowed::LayerStatement : Allowed::Regular;
        }
    }

    void readImport(TokenRange prelude) {
        const auto address = ConsumeStringOrAddress(prelude);
        if (!address) return;
        if (isUnsure) {
            files.mayImportMore = true;
            return;
        }
        files.imports.push_back(address->Units());
        allowed = Allowed::Import;
    }

    void readStyleRule(TokenRange& range) {
        const auto* start = range.Begin();
        while (!range.AtEnd() && range.Peek().Type() != TokenType::LeftBrace) range.ConsumeComponentValue();
        if (range.AtEnd()) return;
        const TokenRange prelude(start, range.Begin());
        keepAddresses(range.ConsumeBlock());
        if (allowed != Allowed::Regular) endImports(Css::SelectorParser::Parse(prelude, {}).First() ? Validity::Valid : Validity::Unknown);
    }

    void endImports(Validity validity) {
        if (validity == Validity::Valid) allowed = Allowed::Regular;
        if (validity == Validity::Unknown) isUnsure = true;
    }

    void keepAddresses(TokenRange range) {
        while (!range.AtEnd()) {
            const auto& token = range.Consume();
            const bool isAddress = token.Type() == TokenType::Url || token.Type() == TokenType::String;
            if (isAddress && token.Value().length) files.others.push_back(token.Value().Units());
        }
    }

    SheetFiles& files;
    Allowed allowed = Allowed::Charset;
    bool isUnsure{};
};

}  // namespace

SheetFiles FilesOfSheet(const WtfAbi::String& text) {
    SheetFiles files;
    const Css::Tokenizer tokenizer(text);
    RuleReader(files).Read(tokenizer.Range());
    return files;
}

bool MayChangeStyle(const WtfAbi::String& text, Dom::Document& document) {
    const Css::Tokenizer tokenizer(text);
    return StyleChange(document).IsMadeBy(tokenizer.Range(), true, 0);
}

}  // namespace NKWebKit
