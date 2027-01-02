// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/parser/HTMLSrcsetParser.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/parser/HTMLParserIdioms.cpp
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Google Inc. All rights reserved.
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
 */
/*
 * Copyright (C) 2010-2017 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/SourceSet.hpp"

#include "prx/libSceNKWebKit/src/UnitText.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <vector>

namespace NKWebKit {

namespace {

constexpr float kDefaultDensity = 1;

struct Descriptors {
    std::optional<double> density;
    std::optional<int> width;
    std::optional<int> height;
};

struct Candidate {
    std::u16string_view address;
    float density;
    bool hasWidth;
};

template<typename TNumber>
std::optional<TNumber> ReadWhole(std::u16string_view text) {
    std::string digits;
    for (const char16_t unit : text) {
        if (unit >= 0x80) return std::nullopt;
        digits.push_back(static_cast<char>(unit));
    }
    TNumber number{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    return error == std::errc() && end == digits.data() + digits.size() ? std::optional(number) : std::nullopt;
}

std::optional<double> ReadDensity(std::u16string_view text) {
    if (text.empty() || text.back() == u'.') return std::nullopt;
    const auto number = ReadWhole<double>(text);
    return number && std::isfinite(*number) && *number >= 0 ? number : std::nullopt;
}

std::optional<int> ReadLength(std::u16string_view text) {
    if (text.empty() || !std::ranges::all_of(text, [](char16_t unit) { return unit >= u'0' && unit <= u'9'; })) return std::nullopt;
    const auto number = ReadWhole<int>(text);
    return number && *number > 0 ? number : std::nullopt;
}

bool Add(Descriptors& descriptors, std::u16string_view text) {
    const char16_t kind = text.back();
    text.remove_suffix(1);
    if (kind == u'x') {
        if (descriptors.density || descriptors.height || descriptors.width) return false;
        descriptors.density = ReadDensity(text);
        return descriptors.density.has_value();
    }
    if (kind == u'w') {
        if (descriptors.density || descriptors.width) return false;
        descriptors.width = ReadLength(text);
        return descriptors.width.has_value();
    }
    if (kind != u'h' || descriptors.density || descriptors.height) return false;
    descriptors.height = ReadLength(text);
    return descriptors.height.has_value();
}

std::vector<std::u16string_view> TakeDescriptors(std::u16string_view text, std::size_t& position) {
    std::vector<std::u16string_view> parts;
    bool isInParentheses = false;
    auto start = position;
    const auto endPart = [&] {
        if (position > start) parts.push_back(text.substr(start, position - start));
        start = position + 1;
    };
    for (; position < text.size(); ++position) {
        const char16_t unit = text[position];
        if (isInParentheses) {
            isInParentheses = unit != u')';
        } else if (unit == u',') {
            endPart();
            ++position;
            return parts;
        } else if (IsSpaceUnit(unit)) {
            endPart();
        } else {
            isInParentheses = unit == u'(';
        }
    }
    endPart();
    return parts;
}

std::vector<Candidate> ReadCandidates(std::u16string_view text) {
    std::vector<Candidate> candidates;
    for (std::size_t position = 0;;) {
        while (position < text.size() && (IsSpaceUnit(text[position]) || text[position] == u',')) ++position;
        if (position == text.size()) return candidates;
        const auto start = position;
        while (position < text.size() && !IsSpaceUnit(text[position])) ++position;
        auto address = text.substr(start, position - start);
        Descriptors descriptors;
        if (address.back() == u',') {
            while (address.back() == u',') address.remove_suffix(1);
        } else {
            const auto parts = TakeDescriptors(text, position);
            if (!std::ranges::all_of(parts, [&](std::u16string_view part) { return Add(descriptors, part); })) continue;
            if (descriptors.height && !descriptors.width) continue;
        }
        candidates.push_back({address, static_cast<float>(descriptors.density.value_or(kDefaultDensity)), descriptors.width.has_value()});
    }
}

}  // namespace

ChosenImage ChooseImage(std::u16string_view sourceSet, std::u16string_view source, float deviceScale) {
    auto candidates = ReadCandidates(sourceSet);
    if (std::ranges::any_of(candidates, &Candidate::hasWidth)) {
        const auto first = candidates.front().address;
        const bool isOnlyOne = std::ranges::all_of(candidates, [&](const Candidate& candidate) { return candidate.address == first; });
        return {std::u16string(first), !isOnlyOne};
    }
    if (!source.empty()) candidates.push_back({source, kDefaultDensity, false});
    if (candidates.empty()) return {};
    std::ranges::stable_sort(candidates, {}, &Candidate::density);
    const auto sharp = std::ranges::find_if(candidates, [&](const Candidate& candidate) { return candidate.density >= deviceScale; });
    const float density = sharp == candidates.end() ? candidates.back().density : sharp->density;
    return {std::u16string(std::ranges::find(candidates, density, &Candidate::density)->address), false};
}

}  // namespace NKWebKit
