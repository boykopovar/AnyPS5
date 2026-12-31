/*
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies).
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2009, 2010, 2011 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 *
 * Derived from Source/WebCore/html/HTMLSelectElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2011 Motorola Mobility, Inc.  All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLOptionElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLOptGroupElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLOptionsCollection.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLCollection.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/HtmlSelectElementExports.hpp"

#include "prx/libSceIcu/Properties.hpp"
#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::HasElementName;
using Markup::ElementName;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::String;

constexpr std::int32_t WhiteSpaceNeutral = 9;

bool APS5_VABI IsHtmlSpace(char16_t unit) {
    return unit == u' ' || unit == u'\t' || unit == u'\n' || unit == u'\f' || unit == u'\r';
}

bool APS5_VABI IsSpaceOrNewline(char16_t unit) {
    if (unit <= 0xff) return IsHtmlSpace(unit) || unit == u'\v';
    return u_charDirection_nid_postfix(unit) == WhiteSpaceNeutral;
}

Element* OwnerSelectOf(const Element& element) {
    Element* ancestor = Dom::ParentElement(element);
    while (ancestor && !HasElementName(*ancestor, ElementName::HTML_select)) ancestor = Dom::ParentElement(*ancestor);
    return ancestor;
}

void AppendOptions(const Node& parent, std::vector<Element*>& options) {
    for (Node* child = static_cast<const ContainerNode&>(parent).firstChild; child; child = child->next) {
        if (HasElementName(*child, ElementName::HTML_option)) options.push_back(static_cast<Element*>(child));
        else if (HasElementName(*child, ElementName::HTML_optgroup) && HasElementName(parent, ElementName::HTML_select)) AppendOptions(*child, options);
    }
}

std::vector<Element*> OptionsOf(const Element& select) {
    std::vector<Element*> options;
    AppendOptions(select, options);
    return options;
}

bool IsScript(const Node& node) {
    return HasElementName(node, ElementName::HTML_script) || HasElementName(node, ElementName::SVG_script);
}

String InnerTextOf(const Element& option) {
    std::u16string text;
    for (const Node* node = option.firstChild; node;) {
        if (Dom::IsText(*node)) text += Dom::UnitsOf(static_cast<const CharacterData*>(node)->data);
        node = IsScript(*node) ? Dom::NextSkippingChildren(*node, &option) : Dom::NextInTree(*node, &option);
    }
    return WtfAbi::MakeString(text);
}

String Simplified(const String& text) {
    return _ZNK3WTF6String18simplifyWhiteSpaceEPFbDsE(&text, IsHtmlSpace);
}

String DisplayString(const Element& element, const String& text) {
    return _ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(&Dom::DocumentOf(element), &text);
}

bool IsDisabled(const Element& element) {
    return Dom::AttributeValue(element, NodeName::disabledAttr) != nullptr;
}

}

extern "C" {

String APS5_VABI _ZNK7WebCore17HTMLOptionElement4textEv(const Element* self) {
    const Element& option = Checked(self, __func__);
    return Simplified(DisplayString(option, InnerTextOf(option)));
}

String APS5_VABI _ZNK7WebCore17HTMLOptionElement5valueEv(const Element* self) {
    const Element& option = Checked(self, __func__);
    const String& value = Dom::ValueOf(option, NodeName::valueAttr).string;
    return value.impl ? value : Simplified(InnerTextOf(option));
}

String APS5_VABI _ZNK7WebCore17HTMLOptionElement5labelEv(const Element* self) {
    const Element& option = Checked(self, __func__);
    const String& label = Dom::ValueOf(option, NodeName::labelAttr).string;
    return label.impl ? _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(label) : Simplified(InnerTextOf(option));
}

int APS5_VABI _ZNK7WebCore17HTMLOptionElement5indexEv(const Element* self) {
    const Element* select = OwnerSelectOf(Checked(self, __func__));
    if (!select) return 0;
    const std::vector<Element*> options = OptionsOf(*select);
    const auto found = std::ranges::find(options, self);
    return found == options.end() ? 0 : static_cast<int>(found - options.begin());
}

Element* APS5_VABI _ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(const Element* self) {
    return OwnerSelectOf(Checked(self, __func__));
}

bool APS5_VABI _ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(const Element* self) {
    const Element& option = Checked(self, __func__);
    const Element* parent = Dom::ParentElement(option);
    return IsDisabled(option) || (parent && HasElementName(*parent, ElementName::HTML_optgroup) && IsDisabled(*parent));
}

String APS5_VABI _ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv(const Element* self) {
    const Element& group = Checked(self, __func__);
    const String label = DisplayString(group, Dom::ValueOf(group, NodeName::labelAttr).string);
    return _ZNK3WTF6String18simplifyWhiteSpaceEPFbDsE(&label, IsSpaceOrNewline);
}

Element* APS5_VABI _ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv(const Element* self) {
    return OwnerSelectOf(Checked(self, __func__));
}

unsigned APS5_VABI _ZNK7WebCore17HTMLSelectElement6lengthEv(const Element* self) {
    return static_cast<unsigned>(OptionsOf(Checked(self, __func__)).size());
}

Element* APS5_VABI _ZN7WebCore17HTMLSelectElement4itemEj(const Element* self, unsigned index) {
    const std::vector<Element*> options = OptionsOf(Checked(self, __func__));
    return index < options.size() ? options[index] : nullptr;
}

Element* APS5_VABI _ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(const Element* self, const AtomString* name) {
    const Element& select = Checked(self, __func__);
    const String& wanted = Checked(name, __func__).string;
    if (!wanted.impl || !wanted.impl->length) return nullptr;
    const std::vector<Element*> options = OptionsOf(select);
    for (const NodeName attributeName : {NodeName::idAttr, NodeName::nameAttr}) {
        const auto found = std::ranges::find_if(options, [&](const Element* option) { return WtfAbi::EqualStrings(Dom::AttributeValue(*option, attributeName), wanted.impl); });
        if (found != options.end()) return *found;
    }
    return nullptr;
}

}
