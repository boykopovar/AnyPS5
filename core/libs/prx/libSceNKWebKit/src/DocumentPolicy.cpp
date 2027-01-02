// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/ScriptElement.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/InlineStyleSheetOwner.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/StyledElement.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/HTMLLinkElement.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/FrameLoader.cpp
/*
 * Copyright (C) 2011 Google, Inc. All rights reserved.
 * Copyright (C) 2013-2018 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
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
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nikolas Zimmermann <zimmermann@kde.org>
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
 * Copyright (C) 2006, 2007 Rob Buis
 * Copyright (C) 2008-2016 Apple, Inc. All rights reserved.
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Rob Buis (rwlbuis@gmail.com)
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008 Alp Toker <alp@atoker.com>
 * Copyright (C) Research In Motion Limited 2009. All rights reserved.
 * Copyright (C) 2011 Kris Jordan <krisjordan@gmail.com>
 * Copyright (C) 2011 Google Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"

#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/FileKind.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace NKWebKit::Dom {

using ContentPolicy::Address;
using ContentPolicy::Answer;
using ContentPolicy::HeaderType;
using ContentPolicy::PolicySet;

namespace {

class DocumentPolicyHost final : public ContentPolicy::IPolicyHost {
public:
    void AddConsoleMessage(const String&) override {}
    void EnforceSandboxFlags(std::uint32_t flags) override { m_sandboxFlags |= flags; }
    void UpgradeInsecureRequests() override { m_upgradesRequests = true; }

    std::uint32_t SandboxFlags() const { return m_sandboxFlags; }
    bool UpgradesRequests() const { return m_upgradesRequests; }

private:
    std::uint32_t m_sandboxFlags{};
    bool m_upgradesRequests{};
};

bool IsBefore613() {
    return ProgramWebKitVersion() == WebKitVersion::V610;
}

void UpdateOwnAddress(Document& document) {
    std::optional<Address>& ownAddress = PolicyOf(document).policies.ownAddress;
    ownAddress.reset();
    if (UnsupportedStateOf(document).isOriginUnknown) return;
    const auto origin = WebCoreAbi::ViewSecurityOrigin(SecurityOriginOf(document)).data;
    const std::optional<std::uint16_t> port = origin.port.hasValue ? std::optional(origin.port.value) : std::nullopt;
    ownAddress = {false, ContentPolicy::LowercaseAscii(WtfAbi::ViewOf(origin.protocol.impl)), ContentPolicy::LowercaseAscii(WtfAbi::ViewOf(origin.host.impl)), port, {}};
}

void Receive(Document& document, const StringImpl* headers, HeaderType type, bool mayRestrictDocument) {
    DocumentPolicy& state = PolicyOf(document);
    DocumentPolicyHost host;
    const auto apply = [&] {
        UpdateOwnAddress(document);
        if (mayRestrictDocument) EnforceSandbox(document, host.SandboxFlags());
    };
    ContentPolicy::ReadPolicies(WtfAbi::ViewOf(headers), type, host, [&](std::unique_ptr<ContentPolicy::Policy> policy) {
        state.policies.Add(std::move(policy));
        if (!IsBefore613()) apply();
    });
    if (IsBefore613()) apply();
    state.upgradesRequests |= host.UpgradesRequests();
}

std::string EncodeForDigest(const Document& document, const StringImpl* text) {
    if (!IsBefore613()) {
        constexpr unsigned replacingUnpairedSurrogates = 2;
        const WtfAbi::StringView view = WtfAbi::ViewOf(text);
        const WtfAbi::CString bytes = _ZNK3WTF10StringView4utf8ENS_14ConversionModeE(&view, replacingUnpairedSurrogates);
        return {reinterpret_cast<const char*>(bytes.buffer + 1), bytes.buffer->length};
    }
    const String content = WtfAbi::MakeString(UnitsOf(text));
    const LoadedPage* const page = LoadedPageOf(document);
    return Encode(UnitsOf(_ZN3WTF13normalizedNFCERKNS_6StringE(&content).impl), page ? UnitsOf(page->encoding.impl) : std::u16string());
}

std::u16string NonceForPolicy(const Element& element) {
    return UnitsOf(IsBefore613() ? AttributeValue(element, NodeName::nonceAttr) : NonceOf(element));
}

bool IsPreload(const Element& link) {
    return WtfAbi::EqualsLettersIgnoringAsciiCase(AttributeValue(link, NodeName::relAttr), "preload");
}

bool IsInlineScriptAllowed(const Element& script, const PolicySet& policies) {
    const std::u16string nonce = NonceForPolicy(script);
    const std::string content = EncodeForDigest(DocumentOf(script), ChildTextContent(script).impl);
    if (policies.ChecksScriptsEarly()) return policies.AllowsEarlyScript(ContentPolicy::AddressOf(OwnedUrl()), nonce, content) == Answer::Allowed;
    return policies.AllowsInlineScript(nonce, content);
}

bool IsHandler(const Attribute& attribute) {
    return UnitsOf(attribute.name->m_localName).starts_with(u"on");
}

}

Address RequestAddressOf(const DocumentPolicy& policy, OwnedUrl url) {
    if (policy.upgradesRequests) ContentPolicy::UpgradeScheme(url);
    return ContentPolicy::AddressOf(url);
}

std::u16string NonceForLink(const Element& link) {
    if (ProgramWebKitVersion() == WebKitVersion::V616) return NonceForPolicy(link);
    return IsPreload(link) ? std::u16string() : UnitsOf(AttributeValue(link, NodeName::nonceAttr));
}

void ApplyResponsePolicies(Document& document) {
    const LoadedPage* const page = LoadedPageOf(document);
    if (!page) return;
    PolicyOf(document).policies.bypassingSchemes = page->policyBypassingSchemes;
    const auto apply = [&](const String& headers, HeaderType type) {
        if (!headers.impl || !headers.impl->length) return;
        PolicyOf(document).isHeaderDelivered = true;
        Receive(document, headers.impl, type, true);
    };
    apply(page->policy, HeaderType::Enforce);
    apply(page->reportOnlyPolicy, HeaderType::Report);
}

void ApplyMetaPolicy(const Element& meta, const StringImpl& content) {
    Document& document = DocumentOf(meta);
    DocumentPolicy& policy = PolicyOf(document);
    const bool upgradedBefore = policy.upgradesRequests;
    Receive(document, &content, HeaderType::Enforce, false);
    if (policy.upgradesRequests && !upgradedBefore) policy.upgradingMeta = &meta;
}

Answer AllowsBaseUrl(Document& document, const WtfAbi::URL& url) {
    return PolicyOf(document).policies.AllowsBase(ContentPolicy::AddressOf(url));
}

ScriptDecision DecideScript(const Element& script, const StringImpl* address, bool isModule) {
    Document& document = DocumentOf(script);
    const DocumentPolicy& policy = PolicyOf(document);
    const PolicySet& policies = policy.policies;
    if (policies.IsEmpty()) return ScriptDecision::Runs;
    if (!address) return IsInlineScriptAllowed(script, policies) ? ScriptDecision::Runs : ScriptDecision::Blocked;
    if (UnsupportedStateOf(document).isBaseUrlUnknown) return ScriptDecision::Runs;

    const std::u16string nonce = NonceForPolicy(script);
    const OwnedUrl url = CompleteUrl(document, WtfAbi::MakeString(UnitsOf(address)), false);
    if (!isModule && policies.ChecksScriptsEarly() && policies.AllowsEarlyScript(ContentPolicy::AddressOf(url), nonce, {}) == Answer::Blocked) return ScriptDecision::Blocked;
    const auto integrity = ContentPolicy::ReadIntegrity(WtfAbi::ViewOf(AttributeValue(script, NodeName::integrityAttr)));
    return policies.AllowsScript(RequestAddressOf(policy, url), nonce, integrity) == Answer::Blocked ? ScriptDecision::FailsToLoad : ScriptDecision::Runs;
}

bool IsStyleAllowed(const Element& element, StyleSource source, const StringImpl* text) {
    Document& document = DocumentOf(element);
    const PolicySet& policies = PolicyOf(document).policies;
    if (policies.IsEmpty()) return true;
    const std::u16string nonce = NonceForPolicy(element);
    const std::string content = EncodeForDigest(document, text);
    return source == StyleSource::Element ? policies.AllowsStyleElement(nonce, content) : policies.AllowsStyleAttribute(nonce, content);
}

bool IsStyleRefused(const Element& element, StyleSource source) {
    if (source == StyleSource::Element) return IsSheetRefused(element);
    const Attribute* const style = FindAttribute(element, *Markup::NameForNode(NodeName::styleAttr).Get());
    return style && IsAttributeRefused(element, *style);
}

void DecideAttribute(Element& element, const Attribute& attribute) {
    const bool hasOwnNonce = HasFlag(element, WebCoreAbi::NodeFlagIsHTMLElement) || HasFlag(element, WebCoreAbi::NodeFlagIsSVGElement);
    if (!IsBefore613() && hasOwnNonce && IsAttributeNamed(attribute, NodeName::nonceAttr)) SetNonce(element, *attribute.value);

    Document& document = DocumentOf(element);
    const PolicySet& policies = PolicyOf(document).policies;
    if (policies.IsEmpty()) return;
    const bool isAllowed = IsHandler(attribute) ? policies.AllowsHandler(EncodeForDigest(document, attribute.value))
        : !IsAttributeNamed(attribute, NodeName::styleAttr) || IsStyleAllowed(element, StyleSource::Attribute, attribute.value);
    if (!isAllowed) RefuseAttribute(element, attribute);
}

void DecideStyleElement(Element& style) {
    if (!IsStyleAllowed(style, StyleSource::Element, TextContent(style, false).impl)) RefuseSheet(style);
}

void DecideLinkedSheet(Element& link) {
    Document& document = DocumentOf(link);
    const DocumentPolicy& policy = PolicyOf(document);
    const StringImpl* const address = AttributeValue(link, NodeName::hrefAttr);
    if (policy.policies.IsEmpty() || !address || UnsupportedStateOf(document).isBaseUrlUnknown) return;
    const String trimmed = _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(ValueOf(link, NodeName::hrefAttr).string);
    const Address request = RequestAddressOf(policy, CompleteUrl(document, trimmed, false));
    const auto kind = KindOfPreload(Lowered(UnitsOf(AttributeValue(link, NodeName::relAttr))), UnitsOf(AttributeValue(link, NodeName::asAttr)));
    const Answer answer = AnswerForFile(policy.policies, kind.value_or(FileKind::Sheet), request, NonceForLink(link));
    if (answer == Answer::Blocked) RefuseSheet(link);
    else AcceptSheet(link);
}

}
