// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/css/CSSSelector.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/style/PropertyCascade.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/rendering/RenderView.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 1999-2003 Lars Knoll (knoll@kde.org)
 *               1999 Waldo Bastian (bastian@kde.org)
 *               2001 Andreas Schlapbach (schlpbch@iam.unibe.ch)
 *               2001-2003 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2002, 2006, 2007, 2008, 2009, 2010, 2013, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2008 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */
/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "prx/libSceNKWebKit/src/ComputedStyle.hpp"

#include "prx/libSceNKWebKit/src/CssColor.hpp"
#include "prx/libSceNKWebKit/src/CssSelectorMatcher.hpp"
#include "prx/libSceNKWebKit/src/CssSelectorParser.hpp"
#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/DocumentFiles.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/LegacyColor.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace NKWebKit {

namespace {

using Css::EqualsIgnoringAsciiCase;
using Css::TokenRange;
using Css::TokenType;
using enum Dom::ElementName;

constexpr std::uint32_t kBlack = 0xff000000;
constexpr std::size_t kMostMatches = 2000000;

struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[noreturn]] void Refuse(const std::string& what) { throw Unsupported(what); }

std::string TextOf(const Css::TextView& text) { return EncodeUtf8(text.Units()); }

bool IsOneOf(const Css::TextView& text, std::initializer_list<std::string_view> names) {
    return std::ranges::any_of(names, [&](std::string_view name) { return EqualsIgnoringAsciiCase(text, name); });
}

enum class Property : std::uint8_t { BackgroundColor, Color, Display, Count };

struct Value {
    enum class Kind : std::uint8_t { Initial, Inherit, Unset, Color, Block, Flex, Inline, Hidden };

    Kind kind{Kind::Initial};
    Css::ColorValue color{};
};

struct Declaration {
    Property property{};
    Value value;
    bool isImportant{};
};

struct Margins {
    double height{};
    bool hasAny{};

    void Include(const Margins& other) {
        height = std::max(height, other.height);
        hasAny = hasAny || other.hasAny;
    }
};

struct Declarations {
    std::vector<Declaration> list;
    Margins margins;
};

constexpr std::string_view kPropertiesWithoutPicture[] = {
    "-webkit-font-smoothing", "-webkit-tap-highlight-color", "-webkit-text-size-adjust", "-webkit-user-select", "cursor", "font", "font-family", "font-size", "font-style", "font-variant", "font-weight",
    "letter-spacing", "line-height", "text-align", "text-decoration", "text-indent", "text-transform", "user-select", "visibility", "word-spacing"};

bool IsWithoutPicture(const Css::TextView& name) {
    return std::ranges::any_of(kPropertiesWithoutPicture, [&](std::string_view known) { return EqualsIgnoringAsciiCase(name, known); });
}

std::optional<Value> WideValueOf(const Css::TextView& word) {
    if (EqualsIgnoringAsciiCase(word, "initial")) return Value{Value::Kind::Initial};
    if (EqualsIgnoringAsciiCase(word, "inherit")) return Value{Value::Kind::Inherit};
    if (EqualsIgnoringAsciiCase(word, "unset")) return Value{Value::Kind::Unset};
    return std::nullopt;
}

std::optional<Value> ReadValue(Property property, bool isShorthand, TokenRange range) {
    if (range.Peek().Type() == TokenType::Ident) {
        auto rest = range;
        const auto word = rest.ConsumeIncludingWhitespace().Value();
        if (rest.AtEnd()) {
            if (const auto wide = WideValueOf(word)) return wide;
            if (isShorthand && EqualsIgnoringAsciiCase(word, "none")) return Value{};
            if (property == Property::Display) {
                for (const auto& [name, kind] : {std::pair{"none", Value::Kind::Hidden}, std::pair{"block", Value::Kind::Block}, std::pair{"flex", Value::Kind::Flex}, std::pair{"inline", Value::Kind::Inline}}) {
                    if (EqualsIgnoringAsciiCase(word, name)) return Value{kind};
                }
                return std::nullopt;
            }
        }
    }
    if (property == Property::Display) return std::nullopt;
    const auto color = Css::ConsumePlainColor(range);
    if (!color || !range.AtEnd()) return std::nullopt;
    return Value{Value::Kind::Color, *color};
}

std::optional<double> ConsumeMargin(TokenRange& range) {
    const auto& token = range.ConsumeIncludingWhitespace();
    if (token.Type() == TokenType::Ident && IsOneOf(token.Value(), {"auto", "initial", "unset"})) return 0.0;
    const bool isLength = token.Type() == TokenType::Number ? token.Number() == 0.0 : token.Type() == TokenType::Dimension && EqualsIgnoringAsciiCase(token.UnitText(), "px");
    return isLength && token.Number() >= 0.0 ? std::optional(token.Number()) : std::nullopt;
}

std::optional<Margins> ReadMargins(const Css::TextView& name, TokenRange range) {
    const bool isShorthand = EqualsIgnoringAsciiCase(name, "margin");
    if (!isShorthand && !IsOneOf(name, {"margin-top", "margin-right", "margin-bottom", "margin-left"})) return std::nullopt;
    double sides[4]{};
    std::size_t count = 0;
    do {
        const auto side = ConsumeMargin(range);
        if (!side) Refuse("a value of the property " + TextOf(name));
        sides[count++] = *side;
    } while (isShorthand && count < 4 && !range.AtEnd());
    if (!range.AtEnd()) Refuse("a value of the property " + TextOf(name));
    Margins margins{0.0, std::ranges::any_of(sides, [](double side) { return side != 0.0; })};
    if (isShorthand) margins.height = std::max(sides[0], sides[2]);
    else if (IsOneOf(name, {"margin-top", "margin-bottom"})) margins.height = sides[0];
    return margins;
}

bool TakeImportant(TokenRange& value) {
    const auto* end = value.End();
    const auto skipSpace = [&] {
        while (end != value.Begin() && end[-1].Type() == TokenType::Whitespace) --end;
    };
    skipSpace();
    const auto* const textEnd = end;
    if (end == value.Begin() || end[-1].Type() != TokenType::Ident || !EqualsIgnoringAsciiCase(end[-1].Value(), "important")) {
        value = TokenRange(value.Begin(), textEnd);
        return false;
    }
    --end;
    skipSpace();
    if (end == value.Begin() || !end[-1].IsDelimiter(u'!')) {
        value = TokenRange(value.Begin(), textEnd);
        return false;
    }
    --end;
    skipSpace();
    value = TokenRange(value.Begin(), end);
    return true;
}

Declarations ReadDeclarations(TokenRange block) {
    Declarations declarations;
    while (!block.AtEnd()) {
        if (block.Peek().Type() == TokenType::Whitespace || block.Peek().Type() == TokenType::Semicolon) {
            block.Consume();
            continue;
        }
        const auto* const start = block.Begin();
        while (!block.AtEnd() && block.Peek().Type() != TokenType::Semicolon) {
            if (block.Peek().Type() == TokenType::LeftBrace) Refuse("a block inside a rule");
            block.ConsumeComponentValue();
        }
        TokenRange declaration(start, block.Begin());
        const auto& token = declaration.ConsumeIncludingWhitespace();
        const auto name = token.Value();
        if (token.Type() != TokenType::Ident || declaration.ConsumeIncludingWhitespace().Type() != TokenType::Colon) Refuse("a broken declaration");
        const bool isImportant = TakeImportant(declaration);
        if (IsWithoutPicture(name)) continue;
        if (const auto margins = ReadMargins(name, declaration)) {
            declarations.margins.Include(*margins);
            continue;
        }
        const bool isShorthand = EqualsIgnoringAsciiCase(name, "background");
        const auto property = isShorthand || EqualsIgnoringAsciiCase(name, "background-color") ? Property::BackgroundColor
            : EqualsIgnoringAsciiCase(name, "color")                                           ? Property::Color
            : EqualsIgnoringAsciiCase(name, "display")                                         ? Property::Display
                                                                                               : Property::Count;
        if (property == Property::Count) Refuse("the property " + TextOf(name));
        const auto value = ReadValue(property, isShorthand, declaration);
        if (!value) Refuse("a value of the property " + TextOf(name));
        declarations.list.push_back({property, *value, isImportant});
    }
    return declarations;
}

struct Specificity {
    unsigned ids{};
    unsigned classes{};
    unsigned names{};

    auto operator<=>(const Specificity&) const = default;
    Specificity operator+(const Specificity& other) const {
        constexpr unsigned most = 255;
        return {std::min(ids + other.ids, most), std::min(classes + other.classes, most), std::min(names + other.names, most)};
    }
};

Specificity SpecificityOf(const Css::Selector& first);

Specificity HighestOf(const Css::SelectorList& list) {
    Specificity highest;
    for (const auto* selector = list.First(); selector; selector = Css::SelectorList::NextInList(selector)) highest = std::max(highest, SpecificityOf(*selector));
    return highest;
}

Specificity SpecificityOfPart(const Css::Selector& part) {
    using enum Css::PseudoClassType;
    switch (part.Match()) {
    case Css::MatchType::Id:
        return {1, 0, 0};
    case Css::MatchType::Tag:
        return {0, 0, Dom::UnitsOf(part.Tag().m_localName) == u"*" ? 0u : 1u};
    case Css::MatchType::PseudoElement:
        return {0, 0, 1};
    case Css::MatchType::PseudoClass:
        if (part.PseudoClass() == Where) return {};
        if (part.PseudoClass() == Is || part.PseudoClass() == Matches || part.PseudoClass() == Not) return part.Selectors() ? HighestOf(*part.Selectors()) : Specificity{};
        if (part.Selectors()) Refuse("a selector list in a pseudo-class");
        return {0, 1, 0};
    default:
        return {0, 1, 0};
    }
}

Specificity SpecificityOf(const Css::Selector& first) {
    Specificity total;
    for (const auto* part = &first; part; part = part->Next()) total = total + SpecificityOfPart(*part);
    return total;
}

bool HasColon(TokenRange range) {
    while (!range.AtEnd()) {
        if (range.Consume().Type() == TokenType::Colon) return true;
    }
    return false;
}

bool IsKnownPseudoElement(TokenRange rest) {
    if (!IsOneOf(rest.ConsumeIncludingWhitespace().Value(), {"after", "before"})) return false;
    return rest.AtEnd() || rest.Peek().Type() == TokenType::Comma;
}

bool IsKnownPseudoClass(TokenRange rest) {
    const auto& token = rest.Peek();
    const auto name = token.Value();
    if (token.Type() == TokenType::Function) {
        if (IsOneOf(name, {"is", "where"})) return ProgramWebKitVersion() != WebKitVersion::V610 || !HasColon(rest.ConsumeBlock());
        return IsOneOf(name, {"not", "nth-child", "nth-last-child"});
    }
    return IsOneOf(name, {"active", "checked", "disabled", "empty", "enabled", "first-child", "first-of-type", "focus", "focus-within", "hover", "last-child", "last-of-type", "link", "only-child", "only-of-type", "root", "target", "visited"});
}

bool IsPlain(TokenRange range) {
    while (!range.AtEnd()) {
        const auto& token = range.Consume();
        if (token.Type() == TokenType::Colon || token.IsDelimiter(u'&')) return false;
    }
    return true;
}

bool IsKnownSelector(const TokenRange& prelude) {
    int colons = 0;
    for (auto range = prelude; !range.AtEnd(); range.Consume()) {
        const auto& token = range.Peek();
        if (token.Type() == TokenType::Colon) {
            ++colons;
            continue;
        }
        if (colons != 0) {
            const bool isElement = colons == 2 || IsOneOf(token.Value(), {"after", "before"});
            if (isElement ? !IsKnownPseudoElement(range) : !IsKnownPseudoClass(range)) return false;
        }
        colons = 0;
    }
    return true;
}

MediaAnswer AnswerForMediaRule(TokenRange prelude) {
    if (prelude.AtEnd()) return MediaAnswer::Yes;
    std::u16string media;
    while (!prelude.AtEnd()) {
        const auto& token = prelude.ConsumeIncludingWhitespace();
        if (token.Type() != TokenType::Ident && token.Type() != TokenType::Comma) return MediaAnswer::Unknown;
        media += token.Type() == TokenType::Comma ? u"," : token.Value().Units() + u" ";
    }
    return AnswerForMedia(media);
}

bool IsStatic(const Css::SelectorList& list) {
    using enum Css::PseudoClassType;
    for (const auto* selector = list.First(); selector; selector = Css::SelectorList::NextInList(selector)) {
        for (const auto* part = selector; part; part = part->Next()) {
            if (part->Match() != Css::MatchType::PseudoClass) continue;
            const auto type = part->PseudoClass();
            if (type == Is || type == Matches || type == Where || type == Not) {
                if (part->Selectors() && !IsStatic(*part->Selectors())) return false;
            } else if (type != Root && type != FirstChild && type != LastChild && type != OnlyChild && type != FirstOfType && type != LastOfType && type != OnlyOfType && type != Empty) {
                return false;
            }
        }
    }
    return true;
}

bool HasPseudoElement(const Css::Selector& selector) {
    for (const auto* part = &selector; part; part = part->Next()) {
        if (part->Match() == Css::MatchType::PseudoElement) return true;
    }
    return false;
}

struct Rule {
    Css::SelectorList selectors;
    TokenRange block;
    std::optional<Declarations> declarations;

    const Declarations& Read() {
        if (!declarations) declarations = ReadDeclarations(block);
        return *declarations;
    }
};

class Rules {
public:
    explicit Rules(Dom::Document& document) {
        context.isQuirky = Dom::InQuirksMode(document);
        context.isHtmlDocument = Dom::IsHtmlDocument(document);
    }

    void Add(const WtfAbi::String& text) {
        tokenizers.push_back(std::make_unique<Css::Tokenizer>(text));
        read(tokenizers.back()->Range(), true);
    }

    std::vector<Rule>& All() { return rules; }

private:
    void read(TokenRange range, bool isTopLevel) {
        while (!range.AtEnd()) {
            const auto type = range.Peek().Type();
            if (type == TokenType::Whitespace || (isTopLevel && (type == TokenType::CommentOpen || type == TokenType::CommentClose))) {
                range.Consume();
                continue;
            }
            const bool isAtRule = type == TokenType::AtKeyword;
            const auto name = isAtRule ? range.ConsumeIncludingWhitespace().Value() : Css::TextView();
            const auto* const start = range.Begin();
            while (!range.AtEnd() && range.Peek().Type() != TokenType::LeftBrace && !(isAtRule && range.Peek().Type() == TokenType::Semicolon)) range.ConsumeComponentValue();
            const TokenRange prelude(start, range.Begin());
            const bool hasBlock = !range.AtEnd() && range.Peek().Type() == TokenType::LeftBrace;
            const auto block = hasBlock ? range.ConsumeBlock() : TokenRange(nullptr, nullptr);
            if (!hasBlock) range.Consume();
            if (isAtRule) readAtRule(name, prelude, block, hasBlock);
            else if (hasBlock) readStyleRule(prelude, block);
        }
    }

    void readAtRule(const Css::TextView& name, const TokenRange& prelude, const TokenRange& block, bool hasBlock) {
        if (!hasBlock && EqualsIgnoringAsciiCase(name, "charset")) return;
        if (hasBlock && IsOneOf(name, {"font-face", "keyframes", "-webkit-keyframes", "page"})) return;
        if (!hasBlock || !EqualsIgnoringAsciiCase(name, "media")) Refuse("the rule @" + TextOf(name));
        const auto answer = AnswerForMediaRule(prelude);
        if (answer == MediaAnswer::Unknown) Refuse("a condition of @media");
        if (answer == MediaAnswer::Yes) read(block, false);
    }

    void readStyleRule(const TokenRange& prelude, const TokenRange& block) {
        auto selectors = Css::SelectorParser::Parse(prelude, context);
        if (selectors.IsEmpty() && IsPlain(prelude)) return;
        if (!IsKnownSelector(prelude) || selectors.IsEmpty() || !IsStatic(selectors)) Refuse("a selector of a sheet");
        rules.push_back({std::move(selectors), block, std::nullopt});
    }

    Css::SelectorContext context;
    std::vector<std::unique_ptr<Css::Tokenizer>> tokenizers;
    std::vector<Rule> rules;
};

using Rank = std::tuple<bool, bool, Specificity, std::size_t>;

struct Cascade {
    struct Winner {
        Rank rank{};
        Value value;
    };

    void Add(const Declarations& declarations, bool isInline, const Specificity& specificity, std::size_t order) {
        margins.Include(declarations.margins);
        for (const auto& declaration : declarations.list) {
            const Rank rank{declaration.isImportant, isInline, specificity, order};
            auto& winner = winners[static_cast<std::size_t>(declaration.property)];
            if (!winner || winner->rank <= rank) winner = Winner{rank, declaration.value};
        }
    }

    std::optional<Value> ValueOf(Property property) const {
        const auto& winner = winners[static_cast<std::size_t>(property)];
        return winner ? std::optional(winner->value) : std::nullopt;
    }

    Margins margins;
    std::array<std::optional<Winner>, static_cast<std::size_t>(Property::Count)> winners{};
};

struct Style {
    std::uint32_t color{kBlack};
    std::uint32_t background{};
    bool isBackgroundCurrentColor{};
    Value::Kind display{Value::Kind::Inline};
    Margins margins;
};

bool CanHaveStyleAttribute(const Dom::Element& element) {
    const auto space = Dom::NamespaceOf(element);
    return space == Dom::Namespace::HTML || space == Dom::Namespace::SVG;
}

bool IsHiddenByDefault(const Dom::Element& element) {
    switch (Dom::ElementNameOf(element)) {
    case HTML_head:
    case HTML_link:
    case HTML_meta:
    case HTML_script:
    case HTML_style:
    case HTML_template_:
    case HTML_title:
        return true;
    default:
        return Dom::NamespaceOf(element) == Dom::Namespace::HTML && Dom::FindAttribute(element, WtfAbi::String(WtfAbi::AtomFrom("hidden")));
    }
}

bool IsInlineByDefault(const Dom::Element& element) {
    const auto name = Dom::ElementNameOf(element);
    return name == HTML_b || name == HTML_em || name == HTML_i || name == HTML_span || name == HTML_strong;
}

bool IsPlainBox(const Dom::Element& element) {
    if (IsInlineByDefault(element)) return true;
    switch (Dom::ElementNameOf(element)) {
    case HTML_article:
    case HTML_aside:
    case HTML_div:
    case HTML_footer:
    case HTML_header:
    case HTML_main:
    case HTML_nav:
    case HTML_section:
        return true;
    default:
        return false;
    }
}

class PageStyler {
public:
    PageStyler(Dom::Document& document, const std::vector<StyleSheet>& sheets) : document(document), rules(document) {
        for (const auto* node = Dom::FirstChild(document); node; node = Dom::NextInTree(*node, nullptr)) {
            const auto* owner = Dom::As<Dom::Element>(node);
            if (!owner) continue;
            for (const auto& sheet : sheets) {
                if (sheet.owner.Get() == owner) addSheet(sheet);
            }
        }
    }

    PageStyle StyleOfCanvas() {
        const auto color = canvasColor();
        return {color, rootMargins * 2.0 + (hasFlexBoxes ? sumOfMargins * 2.0 : greatestMargin), {}};
    }

private:
    std::uint32_t canvasColor() {
        auto* const root = Dom::DocumentElementOf(document);
        if (!root) return 0;
        if (!Dom::HasElementName(*root, HTML_html)) Refuse("a document that is not HTML");
        const auto rootStyle = styleOf(*root, Style{});
        if (rootStyle.display == Value::Kind::Hidden) return 0;
        requireNothingVisible(*root, rootStyle);
        if (rootStyle.background && bodyBackground) Refuse("the background of body over the background of html");
        return rootStyle.background ? rootStyle.background : bodyBackground;
    }

    void addSheet(const StyleSheet& sheet) {
        if (Dom::AttributeValue(*sheet.owner, Dom::NodeName::titleAttr)) Refuse("a sheet with a title");
        if (sheet.isInactive) return;
        if (sheet.isImported) Refuse("the rule @import");
        if (AnswerForMedia(Dom::UnitsOf(Dom::AttributeValue(*sheet.owner, Dom::NodeName::mediaAttr))) != MediaAnswer::Yes) Refuse("the media of a sheet");
        rules.Add(sheet.text);
    }

    void addHints(const Dom::Element& element, Cascade& cascade) const {
        if (!Dom::HasElementName(element, HTML_body)) return;
        if (Dom::AttributeValue(element, Dom::NodeName::backgroundAttr)) Refuse("the background image of body");
        for (const auto* name : {"bottommargin", "marginheight", "topmargin"}) {
            if (Dom::FindAttribute(element, WtfAbi::String(WtfAbi::AtomFrom(name)))) Refuse(std::string("the attribute ") + name);
        }
        constexpr double margin = 8.0;
        cascade.margins.Include({margin, true});
        Declarations hints;
        for (const auto& [attribute, property] : {std::pair{Dom::NodeName::bgcolorAttr, Property::BackgroundColor}, std::pair{Dom::NodeName::textAttr, Property::Color}}) {
            const auto* value = Dom::AttributeValue(element, attribute);
            const auto color = value ? LegacyColorOf(Dom::UnitsOf(value)) : std::nullopt;
            if (color) hints.list.push_back({property, {Value::Kind::Color, {Css::ColorValue::Kind::Plain, *color}}, false});
        }
        cascade.Add(hints, false, {}, 0);
    }

    Style styleOf(Dom::Element& element, const Style& parent) {
        Cascade cascade;
        addHints(element, cascade);
        std::size_t order = 0;
        for (auto& rule : rules.All()) {
            ++order;
            if (++matches > kMostMatches) Refuse("a page with this many rules and elements");
            std::optional<Specificity> best;
            for (const auto* selector = rule.selectors.First(); selector; selector = Css::SelectorList::NextInList(selector)) {
                if (HasPseudoElement(*selector)) {
                    rule.Read();
                    continue;
                }
                if (Css::Matches(*selector, element, nullptr)) best = std::max(best.value_or(Specificity{}), SpecificityOf(*selector));
            }
            if (best) cascade.Add(rule.Read(), false, *best, order);
        }
        if (const auto* text = CanHaveStyleAttribute(element) ? Dom::AttributeValue(element, Dom::NodeName::styleAttr) : nullptr) {
            const Css::Tokenizer tokenizer(WtfAbi::MakeString(Dom::UnitsOf(text)));
            if (Dom::IsStyleAllowed(element, Dom::StyleSource::Attribute, text)) cascade.Add(ReadDeclarations(tokenizer.Range()), true, {}, 0);
        }
        return resolve(element, parent, cascade);
    }

    static Style resolve(const Dom::Element& element, const Style& parent, const Cascade& cascade) {
        Style style;
        const auto display = cascade.ValueOf(Property::Display);
        if (!display) style.display = IsHiddenByDefault(element) ? Value::Kind::Hidden : IsInlineByDefault(element) ? Value::Kind::Inline : Value::Kind::Block;
        else if (display->kind == Value::Kind::Inherit) style.display = parent.display;
        else if (display->kind != Value::Kind::Initial && display->kind != Value::Kind::Unset) style.display = display->kind;
        style.margins = cascade.margins;

        const auto color = cascade.ValueOf(Property::Color).value_or(Value{Value::Kind::Inherit});
        const bool isOwnColor = color.kind == Value::Kind::Color && color.color.kind == Css::ColorValue::Kind::Plain;
        style.color = isOwnColor ? color.color.argb : color.kind == Value::Kind::Initial ? kBlack : parent.color;

        const auto background = cascade.ValueOf(Property::BackgroundColor).value_or(Value{});
        const bool isInherited = background.kind == Value::Kind::Inherit;
        style.isBackgroundCurrentColor = isInherited ? parent.isBackgroundCurrentColor : background.kind == Value::Kind::Color && background.color.kind == Css::ColorValue::Kind::CurrentColor;
        if (style.isBackgroundCurrentColor) style.background = style.color;
        else if (isInherited) style.background = parent.background;
        else if (background.kind == Value::Kind::Color) style.background = background.color.argb;
        return style;
    }

    void requireNoFocus(const Dom::Element& element) const {
        const auto has = [&](const char* name) { return Dom::FindAttribute(element, WtfAbi::String(WtfAbi::AtomFrom(name))) != nullptr; };
        if (has("contenteditable") || document.designMode == WebCoreAbi::DesignMode::On) Refuse("an element that can be edited");
        const auto& url = document.url;
        const bool hasFragment = url.impl && url.impl->length > url.queryEnd + 1;
        if (document.focusedElement || has("autofocus") || (hasFragment && has("tabindex"))) Refuse("an element with the focus");
    }

    void requireNothingVisible(Dom::Element& root, const Style& rootStyle) {
        struct Open { Dom::Node* node; Style parent; };
        std::vector<Open> open;
        const auto pushChildren = [&](const Dom::Node& node, const Style& style) {
            for (auto* child = Dom::FirstChild(node); child; child = child->next) open.push_back({child, style});
        };
        requireNoFocus(root);
        rootMargins = rootStyle.margins.height;
        hasFlexBoxes = rootStyle.display == Value::Kind::Flex;
        pushChildren(root, rootStyle);
        while (!open.empty()) {
            const auto [node, parent] = open.back();
            open.pop_back();
            if (Dom::IsText(*node) && !std::ranges::all_of(Dom::UnitsOf(static_cast<const Dom::CharacterData&>(*node).data), Css::IsSpace)) Refuse("text");
            auto* const element = Dom::As<Dom::Element>(node);
            if (!element) continue;
            const auto style = styleOf(*element, parent);
            if (style.display == Value::Kind::Hidden) continue;
            requireNoFocus(*element);
            const bool isBody = element == Dom::BodyOf(document) && Dom::HasElementName(*element, HTML_body);
            if (!isBody && !IsPlainBox(*element)) Refuse("the element " + EncodeUtf8(Dom::UnitsOf(element->tagName->m_localName)));
            if (style.display == Value::Kind::Inline && style.margins.hasAny) Refuse("the margins of the inline element " + EncodeUtf8(Dom::UnitsOf(element->tagName->m_localName)));
            hasFlexBoxes = hasFlexBoxes || style.display == Value::Kind::Flex;
            sumOfMargins += style.margins.height;
            greatestMargin = std::max(greatestMargin, style.margins.height);
            if (isBody) bodyBackground = style.background;
            else if (style.background) Refuse("the background of the element " + EncodeUtf8(Dom::UnitsOf(element->tagName->m_localName)));
            pushChildren(*element, style);
        }
    }

    Dom::Document& document;
    Rules rules;
    std::uint32_t bodyBackground{};
    double rootMargins{};
    double sumOfMargins{};
    double greatestMargin{};
    bool hasFlexBoxes{};
    std::size_t matches{};
};

}  // namespace

PageStyle StyleOfPage(Dom::Document& document, const std::vector<StyleSheet>& sheets) {
    try {
        return PageStyler(document, sheets).StyleOfCanvas();
    } catch (const Unsupported& unsupported) {
        return {0, 0.0, unsupported.what()};
    }
}

}  // namespace NKWebKit
