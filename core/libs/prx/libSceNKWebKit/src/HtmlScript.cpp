/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nikolas Zimmermann <zimmermann@kde.org>
 *
 * Derived from Source/WebCore/dom/ScriptElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *
 * Derived from Source/WebCore/html/HTMLScriptElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlScript.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/Properties.hpp"
#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <string>

namespace NKWebKit::Html {

namespace {

using Markup::Namespace;
using Dom::UnitsOf;
using Markup::NodeName;
using WtfAbi::EqualsLettersIgnoringAsciiCase;
using WtfAbi::StringImpl;

enum class ScriptType { None, Classic, Module };

constexpr std::string_view LegacyJavaScriptLanguages[] = {
    "ecmascript",
    "javascript",
    "javascript1.0",
    "javascript1.1",
    "javascript1.2",
    "javascript1.3",
    "javascript1.4",
    "javascript1.5",
    "javascript1.6",
    "javascript1.7",
    "jscript",
    "livescript",
};

constexpr std::int32_t WhiteSpaceNeutral = 9;

bool IsAsciiWhitespace(char16_t unit) {
    return unit == u' ' || unit == u'\t' || unit == u'\n' || unit == u'\f' || unit == u'\r';
}

bool IsSpaceOrNewline(char16_t unit) {
    if (unit <= 0xff) return IsAsciiWhitespace(unit) || unit == u'\v';
    return u_charDirection_nid_postfix(unit) == WhiteSpaceNeutral;
}

template <typename TPredicate>
WtfAbi::String Trimmed(const StringImpl* string, TPredicate isSpace) {
    const std::u16string units = UnitsOf(string);
    const auto first = std::find_if_not(units.begin(), units.end(), isSpace);
    const auto last = std::find_if_not(units.rbegin(), std::make_reverse_iterator(first), isSpace).base();
    return WtfAbi::MakeString(std::u16string(first, last));
}

bool IsEmpty(const StringImpl* string) {
    return !string || !string->length;
}

bool IsBlank(const StringImpl* string) {
    const std::u16string units = UnitsOf(string);
    return std::all_of(units.begin(), units.end(), IsAsciiWhitespace);
}

bool IsJavaScriptLanguage(const StringImpl* language) {
    if (_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(WtfAbi::MakeString(u"text/" + UnitsOf(language)))) return true;
    const auto equals = ProgramWebKitVersion() == WebKitVersion::V610 ? WtfAbi::EqualsIgnoringAsciiCase : EqualsLettersIgnoringAsciiCase;
    return std::any_of(std::begin(LegacyJavaScriptLanguages), std::end(LegacyJavaScriptLanguages), [&](std::string_view name) { return equals(language, name); });
}

ScriptType DetermineScriptType(const StringImpl* type, const StringImpl* language, bool isHtmlDocument) {
    if (IsEmpty(type)) return IsEmpty(language) || IsJavaScriptLanguage(language) ? ScriptType::Classic : ScriptType::None;
    if (_ZN7WebCore16MIMETypeRegistry29isSupportedJavaScriptMIMETypeERKN3WTF6StringE(Trimmed(type, IsSpaceOrNewline))) return ScriptType::Classic;
    if (!isHtmlDocument) return ScriptType::None;
    return EqualsLettersIgnoringAsciiCase(type, "module") ? ScriptType::Module : ScriptType::None;
}

bool HasText(const Dom::Element& script) {
    for (const Dom::Node* child = script.firstChild; child; child = child->next) {
        if (Dom::IsText(*child) && !IsEmpty(static_cast<const Dom::CharacterData&>(*child).data)) return true;
    }
    return false;
}

bool IsPreventedByAttributes(const Dom::Element& script) {
    const StringImpl* event = Dom::AttributeValue(script, NodeName::eventAttr);
    const StringImpl* target = Dom::AttributeValue(script, NodeName::forAttr);
    if (!event || !target) return false;
    if (!EqualsLettersIgnoringAsciiCase(Trimmed(target, IsAsciiWhitespace).impl, "window")) return true;
    const WtfAbi::String eventName = Trimmed(event, IsAsciiWhitespace);
    return !EqualsLettersIgnoringAsciiCase(eventName.impl, "onload") && !EqualsLettersIgnoringAsciiCase(eventName.impl, "onload()");
}

[[noreturn]] void Stop(const Dom::ParserEnvironment& environment, const char* function, const char* reason) {
    NotImplemented_nid_no_patch(environment.caller.empty() ? function : (environment.caller + ": a document with " + reason).c_str());
}

}

void PrepareScript(const Dom::Element& script) {
    const Dom::Document& document = Dom::DocumentOf(script);
    const Dom::ParserEnvironment& environment = Dom::ParserEnvironmentOf(document);
    const bool isHtml = Dom::NamespaceOf(script) == Namespace::HTML;
    const StringImpl* source = Dom::AttributeValue(script, isHtml ? NodeName::srcAttr : NodeName::hrefAttr);
    if (!source && !isHtml) source = Dom::AttributeValue(script, NodeName::XLink_hrefAttr);
    if (!source && !HasText(script)) return;
    if (!Dom::HasFlag(script, WebCoreAbi::NodeFlagIsConnected)) return;

    const StringImpl* language = isHtml ? Dom::AttributeValue(script, NodeName::languageAttr) : nullptr;
    const ScriptType type = DetermineScriptType(Dom::AttributeValue(script, NodeName::typeAttr), language, Dom::IsHtmlDocument(document));
    if (type == ScriptType::None || !environment.hasBrowsingContext) return;
    if (type == ScriptType::Classic && isHtml && Dom::AttributeValue(script, NodeName::nomoduleAttr)) return;
    if (!environment.isScriptingEnabled) return;
    if (type == ScriptType::Classic && isHtml && IsPreventedByAttributes(script)) return;
    const Dom::ScriptDecision decision = source && IsBlank(source) ? Dom::ScriptDecision::FailsToLoad : Dom::DecideScript(script, source, type == ScriptType::Module);
    if (decision == Dom::ScriptDecision::Runs) Stop(environment, "WebCore::ScriptElement::prepareScript", "the element script");
    const Dom::Attribute* const handler = Dom::FindAttribute(script, *Markup::NameForNode(NodeName::onerrorAttr).Get());
    if (decision == Dom::ScriptDecision::FailsToLoad && handler && !Dom::IsAttributeRefused(script, *handler)) Stop(environment, "WebCore::ScriptElement::dispatchErrorEvent", "the attribute onerror");
}

}
