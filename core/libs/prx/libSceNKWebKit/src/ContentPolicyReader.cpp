// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyDirectiveList.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyMediaListDirective.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyDirectiveNames.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SecurityContext.cpp
/*
 * Copyright (C) 2011 Google, Inc. All rights reserved.
 * Copyright (C) 2013-2018 Apple Inc. All rights reserved.
 * Copyright (C) 2016-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 * Copyright (C) 2011 Google Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE, INC. ``AS IS'' AND ANY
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
 *
 */

#include "prx/libSceNKWebKit/src/ContentPolicyReader.hpp"

#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace NKWebKit::ContentPolicy {

namespace {

using JsonAbi::MakeString;
using WtfAbi::EqualLettersIgnoringASCIICase;
using WtfAbi::String;
using WtfAbi::StringView;

struct DirectiveName {
    std::string_view text;
    Directive directive;
    bool isReportedAsSource;
};

constexpr auto DirectiveNames = std::to_array<DirectiveName>({
    {"base-uri", Directive::BaseURI, true},
    {"block-all-mixed-content", Directive::BlockAllMixedContent, false},
    {"child-src", Directive::ChildSource, false},
    {"connect-src", Directive::ConnectSource, true},
    {"default-src", Directive::DefaultSource, true},
    {"font-src", Directive::FontSource, true},
    {"form-action", Directive::FormAction, true},
    {"frame-ancestors", Directive::FrameAncestors, false},
    {"frame-src", Directive::FrameSource, true},
    {"img-src", Directive::ImageSource, true},
    {"media-src", Directive::MediaSource, true},
    {"object-src", Directive::ObjectSource, true},
    {"plugin-types", Directive::PluginTypes, true},
    {"report-uri", Directive::ReportURI, true},
    {"sandbox", Directive::Sandbox, true},
    {"script-src", Directive::ScriptSource, true},
    {"script-src-attr", Directive::ScriptSourceAttribute, false},
    {"script-src-elem", Directive::ScriptSourceElement, false},
    {"style-src", Directive::StyleSource, true},
    {"style-src-attr", Directive::StyleSourceAttribute, false},
    {"style-src-elem", Directive::StyleSourceElement, false},
    {"upgrade-insecure-requests", Directive::UpgradeInsecureRequests, false},
});

enum SandboxFlag : std::uint32_t {
    SandboxOrigin = 1 << 2,
    SandboxForms = 1 << 3,
    SandboxScripts = 1 << 4,
    SandboxTopNavigation = 1 << 5,
    SandboxPopups = 1 << 6,
    SandboxAutomaticFeatures = 1 << 7,
    SandboxPointerLock = 1 << 8,
    SandboxPropagatesToAuxiliaryBrowsingContexts = 1 << 9,
    SandboxTopNavigationByUserActivation = 1 << 10,
    SandboxModals = 1 << 12,
    SandboxStorageAccessByUserActivation = 1 << 13,
    SandboxAll = ~std::uint32_t{0},
};

struct SandboxToken {
    std::string_view text;
    std::uint32_t allowedFlags;
};

constexpr auto SandboxTokens = std::to_array<SandboxToken>({
    {"allow-same-origin", SandboxOrigin},
    {"allow-forms", SandboxForms},
    {"allow-scripts", SandboxScripts | SandboxAutomaticFeatures},
    {"allow-top-navigation", SandboxTopNavigation | SandboxTopNavigationByUserActivation},
    {"allow-popups", SandboxPopups},
    {"allow-pointer-lock", SandboxPointerLock},
    {"allow-popups-to-escape-sandbox", SandboxPropagatesToAuxiliaryBrowsingContexts},
    {"allow-top-navigation-by-user-activation", SandboxTopNavigationByUserActivation},
    {"allow-modals", SandboxModals},
    {"allow-storage-access-by-user-activation", SandboxStorageAccessByUserActivation},
});

const DirectiveName* FindDirective(const StringView& name) {
    const auto found = std::ranges::find_if(DirectiveNames, [&](const DirectiveName& known) { return EqualLettersIgnoringASCIICase(name, known.text); });
    return found == DirectiveNames.end() ? nullptr : &*found;
}

bool IsKnownToProgram(Directive directive) {
    switch (directive) {
        case Directive::ScriptSourceAttribute:
        case Directive::ScriptSourceElement:
        case Directive::StyleSourceAttribute:
        case Directive::StyleSourceElement:
            return ProgramWebKitVersion() != WebKitVersion::V610;
        default:
            return true;
    }
}

bool IsValueUnit(char16_t unit) {
    return IsSpace(unit) || (unit >= 0x21 && unit <= 0x7e);
}

bool IsMediaTypeUnit(char16_t unit) {
    return IsNotSpace(unit) && unit != '/';
}

bool IsNotHTMLSpace(char16_t unit) {
    return IsNotSpace(unit) || unit == '\v';
}

bool SkipMediaType(Cursor& text) {
    if (!text.SkipOne(IsMediaTypeUnit)) return false;
    text.SkipWhile(IsMediaTypeUnit);
    if (!text.Skip('/') || !text.SkipOne(IsMediaTypeUnit)) return false;
    text.SkipWhile(IsMediaTypeUnit);
    return !text.IsAt('/');
}

class PolicyReader {
public:
    PolicyReader(Policy& policy, IPolicyHost& host)
        : m_policy(policy), m_host(host) {}

    void Read(const StringView& header) {
        Cursor text(header);
        while (!text.AtEnd()) {
            const unsigned start = text.Position();
            text.SkipUntil(';');
            readDirective(Cursor(text.From(start)));
            text.Skip(';');
        }
        if (m_policy.type == HeaderType::Report && !m_policy.Has(Directive::ReportURI)) reportMissingReportURI();
    }

private:
    void readDirective(Cursor text) {
        text.SkipWhile(IsSpace);
        if (text.AtEnd()) return;

        const unsigned nameStart = text.Position();
        text.SkipWhile(IsNameUnit);
        const StringView nameView = text.From(nameStart);
        if (!nameView.length || (!text.AtEnd() && !text.SkipOne(IsSpace))) {
            text.SkipWhile(IsNotSpace);
            reportUnsupported(StringOf(text.From(nameStart)));
            return;
        }

        const String name = StringOf(nameView);
        text.SkipWhile(IsSpace);
        const StringView value = text.Rest();
        text.SkipWhile(IsValueUnit);
        if (!text.AtEnd()) {
            m_host.AddConsoleMessage(MakeString({"The value for Content Security Policy directive '", name, "' contains an invalid character: '", StringOf(value), "'. Non-whitespace characters outside ASCII 0x21-0x7E must be percent-encoded, as described in RFC 3986, section 2.1: http://tools.ietf.org/html/rfc3986#section-2.1."}));
            return;
        }
        addDirective(name, value);
    }

    void addDirective(const String& name, const StringView& value) {
        const DirectiveName* const known = FindDirective(WtfAbi::ViewOf(name.impl));
        if (!known || !IsKnownToProgram(known->directive)) {
            reportUnsupported(name);
            return;
        }
        if (m_policy.type == HeaderType::Report && isOnlyEnforced(known->directive)) {
            m_host.AddConsoleMessage(MakeString({"The Content Security Policy directive '", name, "' is ignored when delivered in a report-only policy."}));
            return;
        }
        if (m_policy.Has(known->directive)) {
            m_host.AddConsoleMessage(MakeString({"Ignoring duplicate Content-Security-Policy directive '", name, "'.\n"}));
            return;
        }
        if (known->directive != Directive::ReportURI || hasReportAddress(value)) m_policy.Add(known->directive);

        switch (known->directive) {
            case Directive::BlockAllMixedContent:
            case Directive::ReportURI:
                break;
            case Directive::PluginTypes:
                readPluginTypes(value);
                break;
            case Directive::Sandbox:
                readSandbox(value);
                break;
            case Directive::UpgradeInsecureRequests:
                m_host.UpgradeInsecureRequests();
                break;
            default:
                ReadSources(name, value, m_host);
        }
    }

    static bool isOnlyEnforced(Directive directive) {
        return directive == Directive::FrameAncestors || directive == Directive::Sandbox || directive == Directive::UpgradeInsecureRequests;
    }

    static bool hasReportAddress(const StringView& value) {
        Cursor text(value);
        text.SkipWhile(IsSpace);
        return !text.AtEnd();
    }

    void readPluginTypes(const StringView& value) {
        if (!value.length) {
            m_host.AddConsoleMessage(MakeString({"'plugin-types' Content Security Policy directive is empty; all plugins will be blocked.\n"}));
            return;
        }
        Cursor text(value);
        for (text.SkipWhile(IsSpace); !text.AtEnd(); text.SkipWhile(IsSpace)) {
            const unsigned start = text.Position();
            if (SkipMediaType(text)) continue;
            text.SkipWhile(IsNotSpace);
            m_host.AddConsoleMessage(MakeString({"Invalid plugin type in 'plugin-types' Content Security Policy directive: '", StringOf(text.From(start)), "'.\n"}));
        }
    }

    void readSandbox(const StringView& value) {
        std::uint32_t flags = SandboxAll;
        std::string unknownTokens;
        unsigned unknownCount = 0;
        const auto skipSpaces = [](Cursor& text) { text.SkipWhile([](char16_t unit) { return !IsNotHTMLSpace(unit); }); };
        Cursor text(value);
        for (skipSpaces(text); !text.AtEnd(); skipSpaces(text)) {
            const unsigned start = text.Position();
            text.SkipWhile(IsNotHTMLSpace);
            const StringView token = text.From(start);
            const auto known = std::ranges::find_if(SandboxTokens, [&](const SandboxToken& candidate) { return EqualLettersIgnoringASCIICase(token, candidate.text); });
            if (known != SandboxTokens.end()) {
                flags &= ~known->allowedFlags;
                continue;
            }
            unknownTokens += unknownCount++ ? ", '" : "'";
            for (unsigned index = 0; index < token.length; ++index) unknownTokens += static_cast<char>(WtfAbi::CodeUnitAt(token, index));
            unknownTokens += '\'';
        }
        m_host.EnforceSandboxFlags(flags);
        if (!unknownCount) return;
        m_host.AddConsoleMessage(MakeString({"Error while parsing the 'sandbox' Content Security Policy directive: ", std::string_view(unknownTokens), unknownCount > 1 ? " are invalid sandbox flags." : " is an invalid sandbox flag."}));
    }

    void reportUnsupported(const String& name) {
        const StringView view = WtfAbi::ViewOf(name.impl);
        if (EqualLettersIgnoringASCIICase(view, "allow")) m_host.AddConsoleMessage(MakeString({"The 'allow' directive has been replaced with 'default-src'. Please use that directive instead, as 'allow' has no effect."}));
        else if (EqualLettersIgnoringASCIICase(view, "options")) m_host.AddConsoleMessage(MakeString({"The 'options' directive has been replaced with 'unsafe-inline' and 'unsafe-eval' source expressions for the 'script-src' and 'style-src' directives. Please use those directives instead, as 'options' has no effect."}));
        else if (EqualLettersIgnoringASCIICase(view, "policy-uri")) m_host.AddConsoleMessage(MakeString({"The 'policy-uri' directive has been removed from the specification. Please specify a complete policy via the Content-Security-Policy header."}));
        else m_host.AddConsoleMessage(MakeString({"Unrecognized Content-Security-Policy directive '", name, "'.\n"}));
    }

    void reportMissingReportURI() {
        m_host.AddConsoleMessage(MakeString({"The Content Security Policy '", m_policy.header, "' was delivered in report-only mode, but does not specify a 'report-uri'; the policy will have no effect. Please either add a 'report-uri' directive, or deliver the policy via the 'Content-Security-Policy' header."}));
    }

    Policy& m_policy;
    IPolicyHost& m_host;
};

}  // namespace

bool IsReportedAsSource(const StringView& name) {
    const DirectiveName* const known = FindDirective(name);
    return known && known->isReportedAsSource;
}

std::unique_ptr<Policy> ReadPolicy(const StringView& header, HeaderType type, IPolicyHost& host) {
    std::unique_ptr<Policy> policy(new Policy);
    policy->header = StringOf(header);
    policy->type = type;
    PolicyReader(*policy, host).Read(header);
    return policy;
}

}  // namespace NKWebKit::ContentPolicy
