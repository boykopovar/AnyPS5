// Copyright 2014 The Chromium Authors. All rights reserved.
// Copyright (C) 2016-2020 Apple Inc. All rights reserved.
//
// Derived from Source/WebCore/css/parser/CSSSelectorParser.cpp@5b9a715490246c58c0957c2d1e8102c5f965d98f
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

#include "prx/libSceNKWebKit/src/CssSelectorParser.hpp"

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <limits>

namespace NKWebKit::Css {

namespace {

constexpr unsigned MaximumNesting = 256;

template <typename Value>
class Scoped {
public:
    Scoped(Value& target, Value value) : variable(target), previous(std::exchange(target, value)) {}
    ~Scoped() { variable = previous; }
    Scoped(const Scoped&) = delete;
    Scoped& operator=(const Scoped&) = delete;

private:
    Value& variable;
    Value previous;
};

WtfAbi::String Atom(const TextView& text) { return WtfAbi::AtomFrom(text.Units()); }

bool IsOneOf(auto value, auto... others) { return ((value == others) || ...); }

int ToInteger(double number) {
    return static_cast<int>(std::clamp<double>(number, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

bool HasPseudoElementAtEnd(const SelectorHistory& compound, const SelectorContext& context) {
    return std::ranges::any_of(compound, [&](const Selector& simple) {
        return simple.Match() == MatchType::PseudoElement && !(context.isUserAgentSheet && simple.Is(PseudoElementType::WebkitCustom));
    });
}

bool IsForScrollbar(PseudoClassType type) {
    using enum PseudoClassType;
    return IsOneOf(type, Enabled, Disabled, Hover, Active, Horizontal, Vertical, Decrement, Increment, Start, End, DoubleButton, SingleButton, NoButton, CornerPresent, WindowInactive);
}

bool IsUserAction(PseudoClassType type) {
    using enum PseudoClassType;
    return IsOneOf(type, Hover, Focus, Active, FocusVisible, FocusWithin);
}

bool IsTreeStructural(PseudoClassType type) {
    using enum PseudoClassType;
    return IsOneOf(type, Empty, FirstChild, FirstOfType, LastChild, LastOfType, OnlyChild, OnlyOfType, NthChild, NthOfType, NthLastChild, NthLastOfType, Root);
}

bool IsLogicalCombination(PseudoClassType type) {
    using enum PseudoClassType;
    return IsOneOf(type, Is, Where, Not, Any, Matches, Has);
}

bool NeedsArguments(PseudoClassType type) {
    using enum PseudoClassType;
    return IsOneOf(type, Not, Is, Matches, Where, Has, NthChild, NthLastChild, NthOfType, NthLastOfType, Lang, Any, Dir, Role);
}

bool IsValidAfter(const Selector& simple, PseudoElementType preceding) {
    using enum PseudoElementType;
    if (simple.Match() == MatchType::PseudoElement) {
        if (preceding == Part) return !simple.Is(Part);
        return preceding == Slotted && IsOneOf(simple.PseudoElement(), Before, After, Marker);
    }
    if (simple.Match() != MatchType::PseudoClass) return false;
    if (IsLogicalCombination(simple.PseudoClass())) return true;
    switch (preceding) {
        case Part:
            return !IsTreeStructural(simple.PseudoClass());
        case Resizer:
        case Scrollbar:
        case ScrollbarCorner:
        case ScrollbarButton:
        case ScrollbarThumb:
        case ScrollbarTrack:
        case ScrollbarTrackPiece:
            return IsForScrollbar(simple.PseudoClass());
        case Selection:
            return simple.Is(PseudoClassType::WindowInactive);
        case WebkitCustom:
        case WebkitCustomLegacyPrefixed:
            return IsUserAction(simple.PseudoClass());
        default:
            return false;
    }
}

bool CrossesIntoShadow(const Selector& simple) {
    using enum PseudoElementType;
    return IsOneOf(simple.PseudoElement(), WebkitCustom, Cue, Part, Slotted, WebkitCustomLegacyPrefixed);
}

RelationType RelationInto(const Selector& pseudoElement) {
    if (pseudoElement.Is(PseudoElementType::Part)) return RelationType::ShadowPartDescendant;
    return pseudoElement.Is(PseudoElementType::Slotted) ? RelationType::ShadowSlotted : RelationType::ShadowDescendant;
}

bool IsAtEndAfterWhitespace(TokenRange range) {
    range.ConsumeWhitespace();
    return range.AtEnd();
}

bool ConsumeComma(TokenRange& range) {
    if (range.AtEnd() || range.Peek().Type() != TokenType::Comma) return false;
    range.ConsumeIncludingWhitespace();
    return true;
}

bool ConsumeName(TokenRange& range, WtfAbi::String& name, WtfAbi::String& prefix) {
    const Token& first = range.Peek();
    if (first.Type() == TokenType::Ident) name = Atom(first.Value());
    else if (first.IsDelimiter('*')) name = WtfAbi::AtomFrom("*");
    else if (first.IsDelimiter('|')) name = WtfAbi::AtomFrom("");
    else return false;
    if (!first.IsDelimiter('|')) range.Consume();
    if (!range.Peek().IsDelimiter('|')) return true;
    range.Consume();
    prefix = std::exchange(name, WtfAbi::String());
    const Token& second = range.Consume();
    if (second.Type() == TokenType::Ident) name = Atom(second.Value());
    else if (second.IsDelimiter('*')) name = WtfAbi::AtomFrom("*");
    else prefix = WtfAbi::String();
    return name.impl != nullptr;
}

RelationType ConsumeCombinator(TokenRange& range) {
    auto relation = RelationType::Subselector;
    while (range.Peek().Type() == TokenType::Whitespace) {
        range.Consume();
        relation = RelationType::DescendantSpace;
    }
    if (range.Peek().IsDelimiter('+')) relation = RelationType::DirectAdjacent;
    else if (range.Peek().IsDelimiter('~')) relation = RelationType::IndirectAdjacent;
    else if (range.Peek().IsDelimiter('>')) relation = RelationType::Child;
    else return relation;
    range.ConsumeIncludingWhitespace();
    return relation;
}

std::optional<std::vector<WtfAbi::String>> ConsumeLanguages(TokenRange& range) {
    std::vector<WtfAbi::String> languages;
    do {
        const Token& token = range.ConsumeIncludingWhitespace();
        if (!IsOneOf(token.Type(), TokenType::Ident, TokenType::String) || token.Value().Part(0, 2) == TextView("--")) return std::nullopt;
        languages.push_back(Atom(token.Value()));
    } while (ConsumeComma(range));
    if (!range.AtEnd()) return std::nullopt;
    return languages;
}

bool ParseOffset(const TextView& text, int& offset) {
    std::string digits;
    for (unsigned index = 0; index < text.length; ++index) {
        if (!IsAscii(text[index])) return false;
        digits += static_cast<char>(text[index]);
    }
    digits.erase(digits.find_last_not_of(" \t\n\v\f\r") + 1);
    const auto* end = digits.data() + digits.size();
    const auto result = std::from_chars(digits.data(), end, offset);
    return result.ec == std::errc() && result.ptr == end;
}

bool ConsumeNth(TokenRange& range, int& step, int& offset) {
    const Token& token = range.Consume();
    step = 0;
    offset = 0;
    if (token.Type() == TokenType::Number && token.Numeric() == NumericType::Integer) {
        offset = ToInteger(token.Number());
        return true;
    }
    TextView text;
    if (token.Type() == TokenType::Ident) {
        const bool isOdd = EqualsIgnoringAsciiCase(token.Value(), "odd");
        if (isOdd || EqualsIgnoringAsciiCase(token.Value(), "even")) {
            step = 2;
            offset = isOdd;
            return true;
        }
        const bool isNegative = token.Value()[0] == '-';
        step = isNegative ? -1 : 1;
        text = token.Value().Part(isNegative);
    } else if (token.IsDelimiter('+') && range.Peek().Type() == TokenType::Ident) {
        step = 1;
        text = range.Consume().Value();
    } else if (token.Type() == TokenType::Dimension && token.Numeric() == NumericType::Integer) {
        step = ToInteger(token.Number());
        text = token.UnitText();
    }
    range.ConsumeWhitespace();
    if (text.IsEmpty() || ToAsciiLower(text[0]) != 'n' || (text.length > 1 && text[1] != '-')) return false;
    if (text.length > 2) return ParseOffset(text.Part(1), offset);

    auto sign = text.length == 1 ? NumericSign::None : NumericSign::Minus;
    if (sign == NumericSign::None && range.Peek().Type() == TokenType::Delimiter) {
        const Token& delimiter = range.ConsumeIncludingWhitespace();
        if (!delimiter.IsDelimiter('+') && !delimiter.IsDelimiter('-')) return false;
        sign = delimiter.IsDelimiter('+') ? NumericSign::Plus : NumericSign::Minus;
    }
    if (sign == NumericSign::None && range.Peek().Type() != TokenType::Number) return true;
    const Token& number = range.Consume();
    if (number.Type() != TokenType::Number || number.Numeric() != NumericType::Integer) return false;
    if ((number.Sign() == NumericSign::None) == (sign == NumericSign::None)) return false;
    offset = ToInteger(number.Number());
    if (sign == NumericSign::Minus) offset = static_cast<int>(0u - static_cast<unsigned>(offset));
    return true;
}

}

SelectorList SelectorParser::Parse(TokenRange range, const SelectorContext& context) {
    SelectorParser parser(context);
    range.ConsumeWhitespace();
    auto selectors = parser.ConsumeComplexSelectorList(range);
    return range.AtEnd() ? std::move(selectors) : SelectorList();
}

SelectorList SelectorParser::ConsumeComplexSelectorList(TokenRange& range) {
    std::vector<SelectorHistory> selectors;
    do {
        selectors.push_back(consumeComplexSelector(range));
        if (selectors.back().empty()) return SelectorList();
    } while (ConsumeComma(range));
    return hasFailed ? SelectorList() : SelectorList(std::move(selectors));
}

SelectorList SelectorParser::consumeForgivingList(TokenRange& range, Consume consume) {
    if (hasFailed) return SelectorList();
    std::vector<SelectorHistory> selectors;
    do {
        auto selector = (this->*consume)(range);
        const bool isUsable = !std::exchange(hasFailed, false) && (range.AtEnd() || range.Peek().Type() == TokenType::Comma);
        while (!range.AtEnd() && range.Peek().Type() != TokenType::Comma) range.Consume();
        if (isUsable && !selector.empty()) selectors.push_back(std::move(selector));
    } while (ConsumeComma(range));
    return SelectorList(std::move(selectors));
}

SelectorList SelectorParser::consumeCompoundSelectorList(TokenRange& range) {
    std::vector<SelectorHistory> selectors;
    do {
        selectors.push_back(consumeCompoundSelector(range));
        range.ConsumeWhitespace();
        if (selectors.back().empty()) return SelectorList();
    } while (ConsumeComma(range));
    return SelectorList(std::move(selectors));
}

SelectorHistory SelectorParser::consumeComplexSelector(TokenRange& range) {
    std::vector<SelectorHistory> compounds{consumeCompoundSelector(range)};
    if (compounds.front().empty()) return {};
    while (true) {
        const auto combinator = ConsumeCombinator(range);
        if (combinator == RelationType::Subselector) break;
        auto next = consumeCompoundSelector(range);
        if (next.empty()) {
            if (combinator != RelationType::DescendantSpace) return {};
            break;
        }
        if (HasPseudoElementAtEnd(compounds.back(), context)) return {};
        next.back().SetRelation(combinator);
        compounds.push_back(std::move(next));
    }
    auto history = std::move(compounds.back());
    compounds.pop_back();
    for (; !compounds.empty(); compounds.pop_back()) std::ranges::move(compounds.back(), std::back_inserter(history));
    return history;
}

SelectorHistory SelectorParser::consumeRelativeSelector(TokenRange& range) {
    auto combinator = ConsumeCombinator(range);
    if (combinator == RelationType::Subselector) combinator = RelationType::DescendantSpace;
    auto history = consumeComplexSelector(range);
    if (history.empty()) return history;
    const bool hasScope = std::ranges::any_of(history, [](const Selector& simple) { return simple.Is(PseudoClassType::Scope); });
    if (!hasScope || combinator != RelationType::DescendantSpace) {
        history.back().SetRelation(combinator);
        history.emplace_back(PseudoClassType::RelativeScope);
    }
    return history;
}

SelectorHistory SelectorParser::consumeCompoundSelector(TokenRange& range) {
    SelectorHistory compound;
    WtfAbi::String prefix;
    WtfAbi::String name;
    const bool hasName = ConsumeName(range, name, prefix);
    while (auto simple = consumeSimpleSelector(range)) {
        if (simple->Match() == MatchType::PseudoElement) precedingPseudoElement = simple->PseudoElement();
        if (!compound.empty()) compound.back().SetRelation(RelationType::Subselector);
        compound.push_back(std::move(*simple));
    }
    if (compound.empty() && !hasName) return compound;
    if (!disallowsPseudoElements) precedingPseudoElement = PseudoElementType::Unknown;

    const Scoped ignoring(ignoresDefaultNamespace, resistsDefaultNamespace && !hasName && IsAtEndAfterWhitespace(range));
    if (compound.empty()) {
        const auto namespaceURI = namespaceFor(prefix);
        if (!namespaceURI.impl) {
            hasFailed = true;
            return compound;
        }
        if (namespaceURI.impl == defaultNamespace().impl) prefix = WtfAbi::String();
        compound.emplace_back(Markup::Name(prefix, name, namespaceURI));
        return compound;
    }
    prependTagIfNeeded(prefix, name, compound);
    return splitAtShadowCrossing(std::move(compound));
}

std::optional<Selector> SelectorParser::consumeSimpleSelector(TokenRange& range) {
    const Token& token = range.Peek();
    std::optional<Selector> selector;
    if (token.Type() == TokenType::Hash) selector = consumeId(range);
    else if (token.IsDelimiter('.')) selector = consumeClass(range);
    else if (token.Type() == TokenType::LeftBracket) selector = consumeAttribute(range);
    else if (token.Type() == TokenType::Colon) selector = consumePseudo(range);
    else return std::nullopt;

    const bool followsPseudoElement = precedingPseudoElement != PseudoElementType::Unknown && !context.isUserAgentSheet;
    if (!selector || (followsPseudoElement && !IsValidAfter(*selector, precedingPseudoElement))) hasFailed = true;
    return selector;
}

std::optional<Selector> SelectorParser::consumeId(TokenRange& range) {
    if (range.Peek().Hash() != HashType::Id) return std::nullopt;
    Selector selector(MatchType::Id);
    selector.SetValue(Atom(range.Consume().Value()), context.isQuirky);
    return selector;
}

std::optional<Selector> SelectorParser::consumeClass(TokenRange& range) {
    range.Consume();
    if (range.Peek().Type() != TokenType::Ident) return std::nullopt;
    Selector selector(MatchType::Class);
    selector.SetValue(Atom(range.Consume().Value()), context.isQuirky);
    return selector;
}

std::optional<Selector> SelectorParser::consumeAttribute(TokenRange& range) {
    auto block = range.ConsumeBlock();
    block.ConsumeWhitespace();
    WtfAbi::String prefix;
    WtfAbi::String name;
    if (!ConsumeName(block, name, prefix)) return std::nullopt;
    block.ConsumeWhitespace();
    auto namespaceURI = namespaceFor(prefix);
    if (!namespaceURI.impl) return std::nullopt;
    if (!prefix.impl) namespaceURI = WtfAbi::String();
    const Markup::Name attribute(prefix, name, namespaceURI);

    Selector selector(MatchType::Set);
    if (block.AtEnd()) {
        selector.SetAttribute(attribute, context.isHtmlDocument, false);
        return selector;
    }
    if (!consumeAttributeOperator(selector, block)) return std::nullopt;
    const Token& value = block.ConsumeIncludingWhitespace();
    if (!IsOneOf(value.Type(), TokenType::Ident, TokenType::String)) return std::nullopt;
    selector.SetValue(Atom(value.Value()));
    selector.SetAttribute(attribute, context.isHtmlDocument, consumeAttributeFlags(block));
    if (!block.AtEnd()) return std::nullopt;
    return selector;
}

bool SelectorParser::consumeAttributeOperator(Selector& selector, TokenRange& range) {
    const Token& token = range.ConsumeIncludingWhitespace();
    switch (token.Type()) {
        case TokenType::IncludeMatch: selector.SetMatch(MatchType::List); return true;
        case TokenType::DashMatch: selector.SetMatch(MatchType::Hyphen); return true;
        case TokenType::PrefixMatch: selector.SetMatch(MatchType::Begin); return true;
        case TokenType::SuffixMatch: selector.SetMatch(MatchType::End); return true;
        case TokenType::SubstringMatch: selector.SetMatch(MatchType::Contain); return true;
        default: selector.SetMatch(MatchType::Exact); return token.IsDelimiter('=');
    }
}

bool SelectorParser::consumeAttributeFlags(TokenRange& range) {
    if (range.Peek().Type() != TokenType::Ident) return false;
    const bool ignoresCase = EqualsIgnoringAsciiCase(range.ConsumeIncludingWhitespace().Value(), "i");
    if (!ignoresCase) hasFailed = true;
    return ignoresCase;
}

std::optional<Selector> SelectorParser::consumePseudo(TokenRange& range) {
    range.Consume();
    const bool isElement = range.Peek().Type() == TokenType::Colon;
    if (isElement) range.Consume();
    const Token& token = range.Peek();
    const bool isFunction = token.Type() == TokenType::Function;
    if (!isFunction && token.Type() != TokenType::Ident) return std::nullopt;

    auto selector = isElement ? PseudoElementSelectorOf(token.Value(), context.isHighlightEnabled) : PseudoClassSelectorOf(token.Value());
    if (selector.Match() == MatchType::Unknown) return std::nullopt;
    if (selector.Is(PseudoClassType::ModalDialog) && !context.isUserAgentSheet) return std::nullopt;
    if (selector.Is(PseudoClassType::FocusVisible) && !context.isFocusVisibleEnabled) return std::nullopt;
    if (selector.Is(PseudoClassType::Has) && !context.isHasEnabled) return std::nullopt;
    if (selector.Is(PseudoElementType::Cue) && !isFunction) selector.SetPseudoElement(PseudoElementType::WebkitCustom);
    if (selector.Match() == MatchType::PseudoElement && disallowsPseudoElements) return std::nullopt;
    const Scoped disallowing(disallowsPseudoElements, true);
    const Scoped nested(nesting, nesting + 1);
    if (nesting > MaximumNesting) NotImplemented_nid_no_patch("CSS selector: more than 256 levels of parentheses");

    if (!isFunction) {
        range.Consume();
        if (NeedsArguments(selector.PseudoClass()) || selector.Is(PseudoElementType::Part) || selector.Is(PseudoElementType::Slotted)) return std::nullopt;
        return selector;
    }
    auto block = range.ConsumeBlock();
    block.ConsumeWhitespace();
    const bool isValid = selector.Match() == MatchType::PseudoClass ? consumePseudoClassArguments(selector, block) : consumePseudoElementArguments(selector, block);
    if (!isValid || !block.AtEnd()) return std::nullopt;
    return selector;
}

bool SelectorParser::consumePseudoClassArguments(Selector& selector, TokenRange& block) {
    switch (selector.PseudoClass()) {
        case PseudoClassType::Not: {
            const Scoped resisting(resistsDefaultNamespace, true);
            selector.SetSelectors(ConsumeComplexSelectorList(block));
            return !selector.Selectors()->IsEmpty();
        }
        case PseudoClassType::NthChild:
        case PseudoClassType::NthLastChild:
        case PseudoClassType::NthOfType:
        case PseudoClassType::NthLastOfType:
            return consumeNthArguments(selector, block);
        case PseudoClassType::Lang: {
            const auto languages = ConsumeLanguages(block);
            if (languages) selector.SetArguments(*languages);
            return languages.has_value();
        }
        case PseudoClassType::Is:
        case PseudoClassType::Where:
        case PseudoClassType::Matches:
        case PseudoClassType::Any: {
            const Scoped resisting(resistsDefaultNamespace, true);
            selector.SetSelectors(consumeForgivingList(block, &SelectorParser::consumeComplexSelector));
            return true;
        }
        case PseudoClassType::Host:
            selector.SetSelectors(consumeCompoundSelectorList(block));
            return !selector.Selectors()->IsEmpty();
        case PseudoClassType::Has: {
            if (disallowsHas) return false;
            const Scoped resisting(resistsDefaultNamespace, true);
            const Scoped disallowing(disallowsHas, true);
            selector.SetSelectors(consumeForgivingList(block, &SelectorParser::consumeRelativeSelector));
            return !selector.Selectors()->IsEmpty();
        }
        case PseudoClassType::Dir:
        case PseudoClassType::Role:
            return block.ConsumeIncludingWhitespace().Type() == TokenType::Ident;
        default:
            return false;
    }
}

bool SelectorParser::consumeNthArguments(Selector& selector, TokenRange& block) {
    int step;
    int offset;
    if (!ConsumeNth(block, step, offset)) return false;
    selector.SetNth(step, offset);
    block.ConsumeWhitespace();
    if (block.AtEnd()) return true;
    const Token& of = block.Consume();
    if (of.Type() != TokenType::Ident || !EqualsIgnoringAsciiCase(of.Value(), "of") || block.Peek().Type() != TokenType::Whitespace) return false;
    block.ConsumeWhitespace();
    selector.SetSelectors(ConsumeComplexSelectorList(block));
    return !selector.Selectors()->IsEmpty();
}

bool SelectorParser::consumePseudoElementArguments(Selector& selector, TokenRange& block) {
    switch (selector.PseudoElement()) {
        case PseudoElementType::Cue:
            selector.SetSelectors(consumeCompoundSelectorList(block));
            return !selector.Selectors()->IsEmpty();
        case PseudoElementType::Highlight:
        case PseudoElementType::Part: {
            std::vector<WtfAbi::String> names;
            do {
                const Token& name = block.ConsumeIncludingWhitespace();
                if (name.Type() != TokenType::Ident) return false;
                names.push_back(Atom(name.Value()));
            } while (selector.Is(PseudoElementType::Part) && !block.AtEnd());
            selector.SetArguments(names);
            return true;
        }
        case PseudoElementType::Slotted: {
            std::vector<SelectorHistory> selectors{consumeCompoundSelector(block)};
            block.ConsumeWhitespace();
            selector.SetSelectors(SelectorList(std::move(selectors)));
            return !selector.Selectors()->IsEmpty();
        }
        default:
            return false;
    }
}

WtfAbi::String SelectorParser::defaultNamespace() const {
    return context.namespaces && !ignoresDefaultNamespace ? context.namespaces->defaultNamespace : star;
}

WtfAbi::String SelectorParser::namespaceFor(const WtfAbi::String& prefix) const {
    if (!prefix.impl) return defaultNamespace();
    if (!prefix.impl->length) return prefix;
    if (prefix.impl == star.impl) return star;
    if (!context.namespaces) return WtfAbi::String();
    const auto found = context.namespaces->byPrefix.find(TextView(prefix).Units());
    return found == context.namespaces->byPrefix.end() ? WtfAbi::String() : found->second;
}

void SelectorParser::prependTagIfNeeded(const WtfAbi::String& prefix, const WtfAbi::String& name, SelectorHistory& compound) {
    const bool crossesIntoShadow = CrossesIntoShadow(compound.front());
    const auto usedDefault = defaultNamespace();
    if (!name.impl && usedDefault.impl == star.impl && !crossesIntoShadow) return;
    const auto namespaceURI = namespaceFor(prefix);
    if (!namespaceURI.impl) {
        hasFailed = true;
        return;
    }
    const auto tagPrefix = namespaceURI.impl == usedDefault.impl ? WtfAbi::String() : prefix;
    const auto& tagName = name.impl ? name : star;
    const bool isStar = tagName.impl == star.impl && !tagPrefix.impl;
    const bool isExplicitForHost = compound.front().Is(PseudoClassType::Host) && name.impl;
    if (isStar && namespaceURI.impl == star.impl && !isExplicitForHost && !crossesIntoShadow) return;
    Selector tag(Markup::Name(tagPrefix, tagName, namespaceURI));
    tag.SetRelation(RelationType::Subselector);
    compound.insert(compound.begin(), std::move(tag));
}

SelectorHistory SelectorParser::splitAtShadowCrossing(SelectorHistory compound) const {
    std::vector<std::size_t> starts{0};
    bool mayCrossAgain = true;
    for (std::size_t index = 1; index < compound.size() && mayCrossAgain; ++index) {
        if (!CrossesIntoShadow(compound[index])) continue;
        starts.push_back(index);
        mayCrossAgain = context.isUserAgentSheet || compound[index].Is(PseudoElementType::Part);
    }
    if (starts.size() == 1) return compound;
    SelectorHistory history;
    for (std::size_t end = compound.size(); !starts.empty(); starts.pop_back()) {
        const auto start = starts.back();
        const auto relation = start ? RelationInto(compound[start]) : RelationType::Subselector;
        std::move(compound.begin() + start, compound.begin() + end, std::back_inserter(history));
        history.back().SetRelation(relation);
        end = start;
    }
    return history;
}

}
