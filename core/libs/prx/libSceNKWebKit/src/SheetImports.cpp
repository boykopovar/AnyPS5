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

bool IsOneOf(const Css::TextView& text, std::initializer_list<std::string_view> names) {
    return std::ranges::any_of(names, [&](std::string_view name) { return EqualsIgnoringAsciiCase(text, name); });
}

bool IsCustomName(const Token& token) {
    return token.Type() == TokenType::Ident && !IsOneOf(token.Value(), {"initial", "inherit", "unset", "revert", "revert-layer", "default"});
}

bool IsDashedName(TokenRange prelude, std::size_t shortestLength) {
    const auto& token = prelude.ConsumeIncludingWhitespace();
    return token.Type() == TokenType::Ident && token.Value().length >= shortestLength && token.Value().Units().starts_with(u"--") && prelude.AtEnd();
}

bool IsLayerBlock(TokenRange prelude) {
    return prelude.AtEnd() || (ConsumeLayerName(prelude) && prelude.AtEnd());
}

bool IsKeyframes(TokenRange prelude, bool isPrefixed) {
    const auto& token = prelude.ConsumeIncludingWhitespace();
    if (!prelude.AtEnd()) return false;
    if (ProgramWebKitVersion() != WebKitVersion::V616) return token.Type() == TokenType::Ident || (isPrefixed && token.Type() == TokenType::String);
    return token.Type() == TokenType::String || (IsCustomName(token) && !EqualsIgnoringAsciiCase(token.Value(), "none"));
}

bool IsPage(TokenRange prelude) {
    if (prelude.Peek().Type() == TokenType::Ident) prelude.Consume();
    if (prelude.Peek().Type() == TokenType::Colon) {
        prelude.Consume();
        const auto& name = prelude.Consume();
        if (name.Type() != TokenType::Ident || !IsOneOf(name.Value(), {"first", "left", "right"})) return false;
    }
    prelude.ConsumeWhitespace();
    return prelude.AtEnd();
}

class SupportsCondition {
public:
    explicit SupportsCondition(TokenRange range) : range(range) {}

    bool IsValid() {
        const auto& first = range.Peek();
        const bool mayNegate = first.Type() == TokenType::Ident || (!is616 && first.Type() == TokenType::Function);
        const bool isNegated = mayNegate && EqualsIgnoringAsciiCase(first.Value(), "not");
        if (isNegated) return consumeWord() && consumeOperand(first.Type()) && isAtEnd();
        if (mayNegate && ProgramWebKitVersion() == WebKitVersion::V610) return false;

        std::string_view word;
        auto type = TokenType::Ident;
        while (consumeOperand(type)) {
            if (isAtEnd()) return true;
            const auto& token = range.Peek();
            type = token.Type();
            if (type != TokenType::Ident && (is616 || type != TokenType::Function)) return false;
            if (word.empty()) word = token.Value().length == 3 ? "and" : "or";
            if (!EqualsIgnoringAsciiCase(token.Value(), word) || !consumeWord()) return false;
        }
        return false;
    }

private:
    bool isAtEnd() {
        range.ConsumeWhitespace();
        return range.AtEnd();
    }

    bool consumeWord() {
        if (range.Peek().Type() == TokenType::Function) return true;
        range.Consume();
        const bool isSeparated = range.Peek().Type() == TokenType::Whitespace;
        range.ConsumeWhitespace();
        return isSeparated || !is616;
    }

    bool consumeOperand(TokenType wordType) {
        const auto& token = range.Peek();
        const bool isFunction = token.Type() == TokenType::Function;
        const bool isKnownFunction = isFunction && (is616 || (ProgramWebKitVersion() == WebKitVersion::V613 && EqualsIgnoringAsciiCase(token.Value(), "selector")));
        if (wordType == TokenType::Ident && token.Type() != TokenType::LeftParenthesis && !isKnownFunction) return false;
        range.ConsumeBlock();
        return true;
    }

    TokenRange range;
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
};

bool IsContainerQuery(TokenRange prelude) {
    const auto consumeOperand = [&] {
        if (prelude.Peek().Type() != TokenType::Function && prelude.Peek().Type() != TokenType::LeftParenthesis) return false;
        prelude.ConsumeBlock();
        prelude.ConsumeWhitespace();
        return true;
    };
    if (IsCustomName(prelude.Peek()) && !IsOneOf(prelude.Peek().Value(), {"none", "and", "or", "not"})) prelude.ConsumeIncludingWhitespace();
    if (prelude.Peek().Type() == TokenType::Ident && EqualsIgnoringAsciiCase(prelude.Peek().Value(), "not")) {
        prelude.ConsumeIncludingWhitespace();
        return consumeOperand() && prelude.AtEnd();
    }
    std::string_view word;
    while (consumeOperand()) {
        if (prelude.AtEnd()) return true;
        const auto& token = prelude.ConsumeIncludingWhitespace();
        if (token.Type() != TokenType::Ident || !IsOneOf(token.Value(), {"and", "or"})) return false;
        if (word.empty()) word = token.Value().length == 3 ? "and" : "or";
        if (!EqualsIgnoringAsciiCase(token.Value(), word)) return false;
    }
    return false;
}

Validity ValidityOf(bool isValid) {
    return isValid ? Validity::Valid : Validity::Invalid;
}

Validity ValidityOfBlockRule(const Css::TextView& name, const TokenRange& prelude) {
    const auto version = ProgramWebKitVersion();
    if (EqualsIgnoringAsciiCase(name, "media")) return Validity::Valid;
    if (EqualsIgnoringAsciiCase(name, "font-face")) return ValidityOf(prelude.AtEnd());
    if (EqualsIgnoringAsciiCase(name, "supports")) return ValidityOf(SupportsCondition(prelude).IsValid());
    if (IsOneOf(name, {"keyframes", "-webkit-keyframes"})) return ValidityOf(IsKeyframes(prelude, EqualsIgnoringAsciiCase(name, "-webkit-keyframes")));
    if (EqualsIgnoringAsciiCase(name, "page")) return ValidityOf(IsPage(prelude));
    if (version == WebKitVersion::V610) return Validity::Invalid;
    if (EqualsIgnoringAsciiCase(name, "layer")) return ValidityOf(IsLayerBlock(prelude));
    if (EqualsIgnoringAsciiCase(name, "font-palette-values")) return ValidityOf(IsDashedName(prelude, 2));
    if (version == WebKitVersion::V613) return Validity::Invalid;
    if (EqualsIgnoringAsciiCase(name, "container")) return ValidityOf(IsContainerQuery(prelude));
    if (EqualsIgnoringAsciiCase(name, "property")) return ValidityOf(IsDashedName(prelude, 3));
    return IsOneOf(name, {"counter-style", "font-feature-values"}) ? Validity::Unknown : Validity::Invalid;
}

bool HasColon(TokenRange range) {
    while (!range.AtEnd()) {
        if (range.Consume().Type() == TokenType::Colon) return true;
    }
    return false;
}

bool HasOnlyCompounds(const Css::SelectorList& list) {
    for (const auto* selector = list.First(); selector; selector = Css::SelectorList::NextInList(selector)) {
        for (const auto* part = selector; part->Next(); part = part->Next()) {
            if (part->Relation() != Css::RelationType::Subselector) return false;
        }
    }
    return true;
}

Validity ValidityOfListIn610(TokenRange list, bool isAny) {
    const auto selectors = Css::SelectorParser::Parse(list, {});
    if (!selectors.First() || HasColon(list)) return Validity::Unknown;
    return ValidityOf(!isAny || HasOnlyCompounds(selectors));
}

bool IsOnlyPseudoClass(TokenRange list) {
    list.ConsumeWhitespace();
    if (list.Consume().Type() != TokenType::Colon || list.ConsumeIncludingWhitespace().Type() != TokenType::Ident) return false;
    return list.AtEnd();
}

Validity ValidityAfterElementIn610(TokenRange rest) {
    const bool isPart = EqualsIgnoringAsciiCase(rest.Peek().Value(), "part");
    const bool isSlotted = EqualsIgnoringAsciiCase(rest.Peek().Value(), "slotted");
    rest.ConsumeComponentValue();
    while (!rest.AtEnd() && rest.Peek().Type() == TokenType::Colon) {
        rest.Consume();
        const bool isElement = rest.Peek().Type() == TokenType::Colon;
        if (isElement) rest.Consume();
        const auto& token = rest.Peek();
        if (isElement || IsOneOf(token.Value(), {"after", "before", "first-letter", "first-line"})) return ValidityOf(!isSlotted);
        const bool isFunction = token.Type() == TokenType::Function;
        const auto argument = rest;
        rest.ConsumeComponentValue();
        if (isPart || !isFunction) continue;
        if (IsOneOf(token.Value(), {"-webkit-any", "is", "matches", "where"})) return Validity::Invalid;
        if (EqualsIgnoringAsciiCase(token.Value(), "not") && !IsOnlyPseudoClass(TokenRange(argument).ConsumeBlock())) return Validity::Unknown;
    }
    return Validity::Valid;
}

bool HasComma(TokenRange range) {
    while (!range.AtEnd()) {
        if (range.Peek().Type() == TokenType::Comma) return true;
        range.ConsumeComponentValue();
    }
    return false;
}

bool HasFunction(TokenRange range, std::initializer_list<std::string_view> names) {
    while (!range.AtEnd()) {
        const auto& token = range.Consume();
        if (token.Type() == TokenType::Function && IsOneOf(token.Value(), names)) return true;
    }
    return false;
}

bool HasNotAfterElement(TokenRange range) {
    bool followsElement = false;
    while (!range.AtEnd()) {
        if (range.Peek().Type() != TokenType::Colon) {
            followsElement = false;
            range.ConsumeComponentValue();
            continue;
        }
        range.Consume();
        const bool isElement = !range.AtEnd() && range.Peek().Type() == TokenType::Colon;
        if (isElement) range.Consume();
        if (range.AtEnd()) return false;
        const auto& token = range.Peek();
        const bool isFunction = token.Type() == TokenType::Function;
        if (followsElement && isFunction && EqualsIgnoringAsciiCase(token.Value(), "not")) return true;
        if (isElement) followsElement = !IsOneOf(token.Value(), {"after", "before", "first-letter", "first-line", "highlight", "marker", "slotted"}) && !(isFunction && EqualsIgnoringAsciiCase(token.Value(), "cue"));
        range.ConsumeComponentValue();
    }
    return false;
}

bool HasWord(TokenRange range, std::string_view word) {
    while (!range.AtEnd()) {
        const auto& token = range.Consume();
        if (token.Type() == TokenType::Ident && EqualsIgnoringAsciiCase(token.Value(), word)) return true;
    }
    return false;
}

Validity ValidityOfReadPseudo(TokenRange rest, bool isElement) {
    const auto version = ProgramWebKitVersion();
    const auto& token = rest.Peek();
    const auto name = token.Value();
    const bool isFunction = token.Type() == TokenType::Function;
    if (version == WebKitVersion::V610) {
        if (IsOneOf(name, {"-webkit-autofill-and-obscured", "autofill", "backdrop", "buffering", "file-selector-button", "muted", "paused", "playing", "seeking", "stalled", "volume-locked"})) return Validity::Invalid;
        if (isElement || IsOneOf(name, {"after", "before", "first-letter", "first-line"})) return ValidityAfterElementIn610(rest);
        if (isFunction && IsOneOf(name, {"-webkit-any", "is", "matches", "where"})) return ValidityOfListIn610(rest.ConsumeBlock(), EqualsIgnoringAsciiCase(name, "-webkit-any"));
    }
    if (version != WebKitVersion::V616 || !isFunction) return Validity::Valid;
    const bool isCount = IsOneOf(name, {"nth-last-of-type", "nth-of-type"}), isHost = EqualsIgnoringAsciiCase(name, "host");
    const auto arguments = rest.ConsumeBlock();
    return ValidityOf(!(isCount && HasWord(arguments, "of")) && !(isHost && HasComma(arguments)));
}

Validity ValidityOfUnreadPseudo(TokenRange rest, bool isElement) {
    const auto version = ProgramWebKitVersion();
    const auto name = rest.Peek().Value();
    if (version == WebKitVersion::V610 && rest.Peek().Type() == TokenType::Function && IsOneOf(name, {"-webkit-any", "host"}) && HasColon(rest.ConsumeBlock())) return Validity::Unknown;
    if (IsOneOf(name, {"-internal-html-document", "-internal-modal-dialog", "-webkit-direct-focus", "role"})) return Validity::Unknown;
    if (version != WebKitVersion::V610 && IsOneOf(name, {"focus-visible", "has"})) return Validity::Unknown;
    if (version != WebKitVersion::V616) return Validity::Invalid;
    if (IsOneOf(name, {"fullscreen", "modal", "popover-open", "user-invalid", "user-valid"})) return Validity::Unknown;
    const auto units = name.Units();
    const bool hasCapital = std::ranges::any_of(units, [](char16_t unit) { return unit >= u'A' && unit <= u'Z'; });
    return isElement && (hasCapital || units.starts_with(u"-apple-")) ? Validity::Unknown : Validity::Invalid;
}

Validity ValidityOfSelector(const TokenRange& prelude) {
    const bool isRead = Css::SelectorParser::Parse(prelude, {}).First() != nullptr;
    if (ProgramWebKitVersion() == WebKitVersion::V610 && !isRead && HasNotAfterElement(prelude)) return Validity::Unknown;
    auto validity = isRead ? Validity::Valid : Validity::Invalid;
    int colons = 0;
    for (auto range = prelude; !range.AtEnd(); range.Consume()) {
        const auto& token = range.Peek();
        if (token.Type() == TokenType::Colon) {
            ++colons;
            continue;
        }
        if (!isRead && token.IsDelimiter(u'&') && ProgramWebKitVersion() == WebKitVersion::V616) return Validity::Unknown;
        if (colons != 0 && (token.Type() == TokenType::Ident || token.Type() == TokenType::Function)) {
            const auto found = isRead ? ValidityOfReadPseudo(range, colons == 2) : ValidityOfUnreadPseudo(range, colons == 2);
            if (found == Validity::Invalid && isRead) return ProgramWebKitVersion() == WebKitVersion::V616 && HasFunction(prelude, {"-webkit-any", "is", "matches", "where"}) ? Validity::Unknown : Validity::Invalid;
            if (found == Validity::Unknown) validity = Validity::Unknown;
        }
        colons = 0;
    }
    return validity;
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
                if (ValidityOfBlockRule(name, prelude) != Validity::Invalid) return true;
            } else if (ValidityOfSelector(prelude) != Validity::Invalid) {
                if (applies && HasDeclaration(block) && mayMatchElement(Css::SelectorParser::Parse(prelude, context))) return true;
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
        if (selectors.IsEmpty() || !HasOnlyNames(selectors) || cost > kMostSteps - steps) return true;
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
        if (allowed != Allowed::Regular) endImports(ValidityOfSelector(prelude));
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
