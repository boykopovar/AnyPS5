// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/html/HTMLElement.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2011 Motorola Mobility. All rights reserved.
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
 *
 */

#include "prx/libSceNKWebKit/src/LegacyColor.hpp"

#include "prx/libSceNKWebKit/src/CssColor.hpp"

#include <algorithm>
#include <cstddef>
#include <string>

namespace NKWebKit {

std::optional<std::uint32_t> LegacyColorOf(std::u16string_view text) {
    constexpr std::uint32_t black = 0xff000000;
    if (text.empty()) return std::nullopt;
    while (!text.empty() && Css::IsSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && Css::IsSpace(text.back())) text.remove_suffix(1);
    if (text.empty()) return black;
    if (Css::EqualsIgnoringAsciiCase(Css::TextView(text), "transparent")) return std::nullopt;
    if (const auto named = Css::ColorOfName(Css::TextView(text))) return named;
    const bool hasHash = text.front() == u'#';
    if (hasHash && text.size() == 4) {
        if (const auto color = Css::ColorOfHex(Css::TextView(text.substr(1)))) return color;
    }

    constexpr std::size_t mostDigits = 128;
    std::u16string digits(text.substr(hasHash ? 1 : 0, mostDigits));
    if (digits.empty()) return black;
    std::ranges::replace_if(digits, [](char16_t unit) { return !Css::IsAsciiHexDigit(unit); }, u'0');
    digits += u"00";
    const auto valueAt = [&](std::size_t position) -> std::uint32_t {
        const auto unit = digits[position];
        return Css::IsAsciiDigit(unit) ? unit - u'0' : Css::ToAsciiLower(unit) - u'a' + 10;
    };
    if (digits.size() < 6) return black | valueAt(0) << 16 | valueAt(1) << 8 | valueAt(2);

    constexpr std::size_t longestWindow = 8;
    const auto length = digits.size() / 3;
    auto offset = length - std::min(length, longestWindow);
    while (length - offset > 2 && !valueAt(offset) && !valueAt(length + offset) && !valueAt(2 * length + offset)) ++offset;
    std::uint32_t color = 0xff;
    for (std::size_t channel = 0; channel < 3; ++channel) color = color << 8 | valueAt(channel * length + offset) << 4 | valueAt(channel * length + offset + 1);
    return color;
}

}  // namespace NKWebKit
