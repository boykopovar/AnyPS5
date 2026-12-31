/*
 * This file is part of the WebKit project
 *
 * Copyright (C) 1999 Waldo Bastian (bastian@kde.org)
 * Copyright (C) 2007, 2012 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2010 Andras Becsi (abecsi@inf.u-szeged.hu), University of Szeged
 *
 * Derived from Source/WebCore/css/makevalues.pl@b71d8cc46d0dada06db3311cf4c56933fd561138
 * Derived from Source/WebCore/css/CSSValueKeywords.in@b71d8cc46d0dada06db3311cf4c56933fd561138
 * Derived from Source/WebCore/css/SVGCSSValueKeywords.in@b71d8cc46d0dada06db3311cf4c56933fd561138
 * Derived from Source/WebCore/css/CSSValueKeywords.in@43f3e97af583e463b214bdee5b6277e568522d2e
 * Derived from Source/WebCore/css/SVGCSSValueKeywords.in@43f3e97af583e463b214bdee5b6277e568522d2e
 * Derived from Source/WebCore/css/CSSValueKeywords.in@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

// Copyright 2015 The Chromium Authors. All rights reserved.
// Copyright (C) 2016-2021 Apple Inc. All rights reserved.
//
// Derived from Source/WebCore/css/parser/CSSPropertyParser.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/CssKeywords.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>

namespace NKWebKit::Css {

namespace {

struct KeywordEntry {
    std::string_view identifier;
    std::string_view name;
};

#define NKWEBKIT_CSS_IDENTIFIER(name) {#name, {}},
#define NKWEBKIT_CSS_NAMED(identifier, name) {#identifier, name},

constexpr KeywordEntry Keywords[] = {{}, NKWEBKIT_CSS_KEYWORDS(NKWEBKIT_CSS_IDENTIFIER, NKWEBKIT_CSS_NAMED)};

#undef NKWEBKIT_CSS_IDENTIFIER
#undef NKWEBKIT_CSS_NAMED

struct KeywordChange {
    Keyword at;
    unsigned removed;
    std::string_view added;
};

constexpr KeywordChange ChangesFor610[] = {
    {Keyword::RevertLayer, 1, ""},
    {Keyword::MatchParent, 1, ""},
    {Keyword::InlineStart, 2, ""},
    {Keyword::CjkDecimal, 14, ""},
    {Keyword::InlineFlex, 0, "-webkit-flex"},
    {Keyword::Contents, 0, "-webkit-inline-flex"},
    {Keyword::Flow, 3, ""},
    {Keyword::Textfield, 0, "snapshotted-plugin-overlay"},
    {Keyword::NoClip, 5, ""},
    {Keyword::AlternateReverse, 0, "lines"},
    {Keyword::Elements, 3, ""},
    {Keyword::Multiply, 0, "on-demand"},
    {Keyword::Hwb, 14, ""},
    {Keyword::Pow, 22, ""},
    {Keyword::EachLine, 1, ""},
    {Keyword::Weight, 0, "from-dimensions from-intrinsic"},
    {Keyword::A98Rgb, 1, ""},
    {Keyword::ProphotoRgb, 18, ""},
    {Keyword::More, 4, ""},
    {Keyword::Cyclic, 19, ""},
    {Keyword::LinearRGB, 0, "accumulate new"},
};

constexpr KeywordChange ChangesFor616[] = {
    {Keyword::Italic, 0, "ex-height cap-height ch-width ic-width ic-height"},
    {Keyword::Jis78, 0, "stylistic styleset character-variant swash ornaments annotation"},
    {Keyword::WebkitXxxLarge, 1, "xxx-large"},
    {Keyword::Wider, 0, "-webkit-xxx-large"},
    {Keyword::Alpha, 0, "currentcolor transparent"},
    {Keyword::Transparent, 3, "grey"},
    {Keyword::Activetext, 1, ""},
    {Keyword::Buttonface, 1, ""},
    {Keyword::Buttontext, 4, ""},
    {Keyword::Field, 5, ""},
    {Keyword::Linktext, 2, ""},
    {Keyword::Visitedtext, 1, ""},
    {Keyword::WebkitFocusRingColor, 0,
        "canvas canvastext linktext visitedtext activetext buttonface buttontext buttonborder field fieldtext "
        "highlight highlighttext selecteditem selecteditemtext mark marktext graytext accentcolor accentcolortext "
        "activebuttontext -webkit-activelink -webkit-link"},
    {Keyword::Currentcolor, 3, "-internal-document-text-color"},
    {Keyword::InterWord, 0, "-internal-th-center"},
    {Keyword::InlineStart, 2, ""},
    {Keyword::Visible, 0, "full-size-kana"},
    {Keyword::WebkitNowrap, 1, ""},
    {Keyword::Forwards, 0, "block-start block-end inline-start inline-end"},
    {Keyword::Discard, 1, "stable pretty"},
    {Keyword::Space, 0, "preserve preserve-breaks"},
    {Keyword::ButtonBevel, 1, ""},
    {Keyword::InnerSpinButton, 1, ""},
    {Keyword::Listitem, 25, ""},
    {Keyword::MenulistText, 2, ""},
    {Keyword::ProgressBarValue, 1, ""},
    {Keyword::SliderthumbHorizontal, 3, ""},
    {Keyword::SearchfieldDecoration, 4, "textarea"},
    {Keyword::RelevancyLevelIndicator, 6, ""},
    {Keyword::NoClip, 0, "-webkit-text margin"},
    {Keyword::Document, 0, "accumulate replace"},
    {Keyword::OptimizeSpeed, 0, "leading cap ex ideographic-ink"},
    {Keyword::Multiply, 0, "progressive interlace active paged enabled initial-only"},
    {Keyword::From, 0, "type"},
    {Keyword::Grayscale, 0,
        "collection embedded-opentype opentype svg truetype woff woff2 tech color-cbdt color-colrv0 color-colrv1 "
        "color-sbix color-svg features-aat features-graphite features-opentype incremental palettes variations"},
    {Keyword::AutoFlow, 0, "subgrid masonry pack next definite-first ordered"},
    {Keyword::Specified, 1, ""},
    {Keyword::Extends, 0,
        "-internal-simplified-chinese-informal -internal-simplified-chinese-formal "
        "-internal-traditional-chinese-informal -internal-traditional-chinese-formal -internal-ethiopic-numeric"},
    {Keyword::Compact, 0, "font-format font-tech"},
    {Keyword::MatchSource, 0, "luminance"},
    {Keyword::Ray, 0, "inline-size"},
    {Keyword::Aliceblue, 0, "and or not only true false space-all no-autospace both-edges"},
};

std::string SpellOut(const KeywordEntry& entry) {
    if (!entry.name.empty()) return std::string(entry.name);
    std::string name;
    for (const char unit : entry.identifier) {
        const bool isUpper = unit >= 'A' && unit <= 'Z';
        if (isUpper && !name.empty()) name += '-';
        name += isUpper ? static_cast<char>(unit | 0x20) : unit;
    }
    return name.starts_with("webkit-") ? '-' + name : name;
}

std::span<const KeywordChange> ChangesFor(WebKitVersion version) {
    if (version == WebKitVersion::V613) return {};
    return version == WebKitVersion::V610 ? std::span<const KeywordChange>(ChangesFor610) : ChangesFor616;
}

constexpr unsigned LongestKeyword = 38;

std::string LoweredAscii(const TextView& text) {
    std::string lowered;
    for (unsigned index = 0; index < text.length; ++index) {
        if (!IsAscii(text[index])) return {};
        lowered += static_cast<char>(ToAsciiLower(text[index]));
    }
    return lowered;
}

using KeywordNumbers = std::unordered_map<std::string, std::uint32_t>;

KeywordNumbers NumbersFor(WebKitVersion version) {
    KeywordNumbers numbers;
    for (const auto& name : KeywordNames(version)) numbers.emplace(LoweredAscii(TextView(name)), static_cast<std::uint32_t>(numbers.size()));
    return numbers;
}

const KeywordNumbers& ProgramKeywordNumbers() {
    static const KeywordNumbers numbers[] = {NumbersFor(WebKitVersion::V610), NumbersFor(WebKitVersion::V613), NumbersFor(WebKitVersion::V616)};
    return numbers[static_cast<std::size_t>(ProgramWebKitVersion())];
}

}

std::vector<std::string> KeywordNames(WebKitVersion version) {
    std::vector<std::string> names;
    auto keyword = std::begin(Keywords);
    for (const auto& change : ChangesFor(version)) {
        const auto place = std::begin(Keywords) + static_cast<std::size_t>(change.at);
        std::transform(keyword, place, std::back_inserter(names), SpellOut);
        for (const auto name : std::views::split(change.added, ' ')) {
            if (!name.empty()) names.emplace_back(name.begin(), name.end());
        }
        keyword = place + change.removed;
    }
    std::transform(keyword, std::end(Keywords), std::back_inserter(names), SpellOut);
    return names;
}

std::uint32_t ProgramKeywordNumber(const TextView& name) {
    if (name.length > LongestKeyword) return 0;
    auto lowered = LoweredAscii(name);
    const bool hasLegacyPrefix = lowered.starts_with("-apple-") || (ProgramWebKitVersion() == WebKitVersion::V610 && lowered.starts_with("-khtml-"));
    if (hasLegacyPrefix) lowered.replace(0, 6, "-webkit");
    const auto& numbers = ProgramKeywordNumbers();
    const auto found = numbers.find(lowered);
    return found == numbers.end() ? 0 : found->second;
}

}
