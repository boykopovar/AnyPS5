/*
 * Copyright (C) 2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/Autofill.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2007 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2007, 2008, 2011-2014 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/SpaceSplitString.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * the Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 * Boston, MA 02111-1307, USA.
 */

#include "prx/libSceNKWebKit/src/HtmlAutofill.hpp"

#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit::Dom {

namespace {

constexpr std::u16string_view Spaces = u" \t\n\f\r";
constexpr std::size_t MaximumTokens = 3;
constexpr std::size_t MaximumContactTokens = 4;

constexpr std::string_view FieldNames[] = {
    "additional-name", "address-level1", "address-level2", "address-level3", "address-level4", "address-line1", "address-line2", "address-line3",
    "bday", "bday-day", "bday-month", "bday-year", "cc-additional-name", "cc-csc", "cc-exp", "cc-exp-month", "cc-exp-year", "cc-family-name",
    "cc-given-name", "cc-name", "cc-number", "cc-type", "country", "country-name", "current-password", "family-name", "given-name",
    "honorific-prefix", "honorific-suffix", "language", "name", "new-password", "nickname", "organization", "organization-title", "photo",
    "postal-code", "sex", "street-address", "transaction-amount", "transaction-currency", "url", "username",
};

constexpr std::string_view ContactFieldNames[] = {
    "email", "impp", "tel", "tel-area-code", "tel-country-code", "tel-extension", "tel-local", "tel-local-prefix", "tel-local-suffix", "tel-national",
};

constexpr std::u16string_view ContactTypes[] = {u"fax", u"home", u"mobile", u"pager", u"work"};
constexpr std::u16string_view AddressTypes[] = {u"billing", u"shipping"};

std::vector<std::u16string> LowercaseTokensOf(const StringImpl* value) {
    std::u16string text = UnitsOf(value);
    std::ranges::transform(text, text.begin(), [](char16_t unit) -> char16_t { return unit >= u'A' && unit <= u'Z' ? unit + (u'a' - u'A') : unit; });
    std::vector<std::u16string> tokens;
    for (std::size_t start = text.find_first_not_of(Spaces); start != std::u16string::npos;) {
        const std::size_t end = text.find_first_of(Spaces, start);
        tokens.push_back(text.substr(start, end - start));
        start = text.find_first_not_of(Spaces, end);
    }
    return tokens;
}

template <std::size_t Size>
bool IsOneOf(const std::string_view (&names)[Size], const std::u16string& token) {
    return WtfAbi::FindLettersIgnoringASCIICase(names, std::identity{}, WtfAbi::StringView{token.data(), static_cast<unsigned>(token.size()), false}) != nullptr;
}

bool AreValid(const std::vector<std::u16string>& tokens, bool isHidden) {
    if (tokens.empty()) return false;
    const std::u16string& field = tokens.back();
    if (field == u"on" || field == u"off") return tokens.size() == 1 && !isHidden;
    const bool isContact = IsOneOf(ContactFieldNames, field);
    if (!isContact && !IsOneOf(FieldNames, field)) return false;
    if (tokens.size() > (isContact ? MaximumContactTokens : MaximumTokens)) return false;

    std::size_t remaining = tokens.size() - 1;
    if (remaining && isContact && std::ranges::binary_search(ContactTypes, tokens[remaining - 1])) --remaining;
    if (remaining && std::ranges::binary_search(AddressTypes, tokens[remaining - 1])) --remaining;
    return !remaining || (remaining == 1 && tokens.front().starts_with(u"section-"));
}

}

WebCoreAbi::AutofillData AutofillDataFor(const StringImpl* autocomplete, bool isHidden, bool isFormOff) {
    const std::vector<std::u16string> tokens = LowercaseTokensOf(autocomplete);
    if (!AreValid(tokens, isHidden)) return {isHidden ? EmptyAtom() : WtfAbi::AtomString{WtfAbi::AtomFrom(isFormOff ? "off" : "on")}, EmptyAtom().string};
    std::u16string value;
    for (const std::u16string& token : tokens) value.append(value.empty() ? u"" : u" ").append(token);
    return {WtfAbi::AtomString{WtfAbi::AtomFrom(tokens.back())}, WtfAbi::MakeString(value)};
}

}
