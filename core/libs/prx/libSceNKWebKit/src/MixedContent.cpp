/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2013-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/loader/MixedContentChecker.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2007-2019 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/page/SecurityOrigin.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2010, 2012-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLFormElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/MixedContent.hpp"

#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

constexpr std::string_view kSecureSchemes[] = {"https", "about", "data", "wss"};

enum class Security { Secure, Insecure, Unknown };

std::string SchemeOf(const WtfAbi::URL& url) {
    const std::u16string text = UnitsOf(url.impl);
    return {text.begin(), text.begin() + text.find(u':')};
}

bool IsNamedIn(const std::vector<std::string>& schemes, const std::string& scheme) {
    const bool ignoresCase = ProgramWebKitVersion() != WebKitVersion::V616;
    const auto lowered = [ignoresCase](char character) { return static_cast<char>(ignoresCase && character >= 'A' && character <= 'Z' ? character - 'A' + 'a' : character); };
    return std::ranges::any_of(schemes, [&](const std::string& name) { return std::ranges::equal(name, scheme, {}, lowered); });
}

Security SecurityOf(const LoadedPage& page, const WtfAbi::URL& url) {
    if (!IsValid(url)) return Security::Secure;
    const std::string scheme = SchemeOf(url);
    if (std::ranges::find(kSecureSchemes, scheme) != std::end(kSecureSchemes) || IsNamedIn(page.secureSchemes, scheme)) return Security::Secure;
    return scheme == "blob" ? Security::Unknown : Security::Insecure;
}

bool MayHaveHttpsOrigin(const Document& document) {
    if (UnsupportedStateOf(document).isOriginUnknown) return true;
    const SecurityOriginView origin = ViewSecurityOrigin(SecurityOriginOf(document));
    const bool isAddressChecked = origin.isUnique && ProgramWebKitVersion() == WebKitVersion::V616;
    return isAddressChecked ? _ZNK3WTF3URL10protocolIsEPKc(&document.url, "https") : WtfAbi::EqualsLiteral(origin.data.protocol.impl, "https");
}

bool HasTitleText(const Document& document) {
    for (const Node* node = document.firstChild; node; node = NextInTree(*node, nullptr))
        if (HasElementName(*node, ElementName::HTML_title)) return FirstChild(*node);
    return false;
}

}

ContentPolicy::Answer IsAddressSecure(const Document& document, const WtfAbi::URL& url) {
    const auto* page = LoadedPageOf(document);
    if (!page || !MayHaveHttpsOrigin(document)) return ContentPolicy::Answer::Allowed;
    const auto security = SecurityOf(*page, url);
    if (security == Security::Secure) return ContentPolicy::Answer::Allowed;
    const bool isUnknown = security == Security::Unknown || UnsupportedStateOf(document).isOriginUnknown;
    return isUnknown ? ContentPolicy::Answer::Unknown : ContentPolicy::Answer::Blocked;
}

void CheckFormAction(const Element& form) {
    Document& document = DocumentOf(form);
    const auto* page = LoadedPageOf(document);
    if (!page || !MayHaveHttpsOrigin(document)) return;
    const String action = _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(ValueOf(form, NodeName::actionAttr).string);
    if (!action.impl || !action.impl->length) return;

    auto& state = UnsupportedStateOf(document);
    auto security = Security::Unknown;
    if (!state.isBaseUrlUnknown) {
        const OwnedUrl url = CompleteUrl(document, action, false);
        if (_ZNK3WTF3URL20protocolIsJavaScriptEv(&url)) return;
        security = SecurityOf(*page, url);
    }
    if (security == Security::Secure) return;
    if (security == Security::Unknown || state.isOriginUnknown) state.hasUncertainFormAction = true;
    else if (state.insecureContent == InsecureContent::None) state.insecureContent = HasTitleText(document) ? InsecureContent::ShownAfterTitle : InsecureContent::ShownBeforeTitle;
}

}
