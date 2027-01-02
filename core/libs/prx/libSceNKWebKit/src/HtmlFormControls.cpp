/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2007 Samuel Weinig (sam@webkit.org)
 * Copyright (C) 2009, 2010, 2011, 2012 Google Inc. All rights reserved.
 * Copyright (C) 2012 Samsung Electronics. All rights reserved.
 *
 * Derived from Source/WebCore/html/InputType.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2012 Apple Inc. All rights reserved.
 * Copyright (C) 2010, 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/InputTypeNames.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2004-2022 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLFormControlElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2004, 2005, 2006, 2010 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLFieldSetElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

namespace NKWebKit::Dom {

namespace {

struct NamedInputType {
    std::string_view name;
    InputType type;
};

constexpr NamedInputType NamedInputTypes[] = {
    {"button", InputType::Button},
    {"checkbox", InputType::Checkbox},
    {"email", InputType::Email},
    {"file", InputType::File},
    {"hidden", InputType::Hidden},
    {"image", InputType::Image},
    {"number", InputType::Number},
    {"password", InputType::Password},
    {"radio", InputType::Radio},
    {"range", InputType::Range},
    {"reset", InputType::Reset},
    {"search", InputType::Search},
    {"submit", InputType::Submit},
    {"tel", InputType::Telephone},
    {"url", InputType::Url},
};

const Node* LegendOf(const Element& fieldset) {
    const Node* child = fieldset.firstChild;
    while (child && !HasElementName(*child, ElementName::HTML_legend)) child = child->next;
    return child;
}

}

InputType InputTypeOf(const Element& input) {
    const StringImpl* name = AttributeValue(input, NodeName::typeAttr);
    const auto found = std::ranges::find_if(NamedInputTypes, [name](const NamedInputType& known) { return WtfAbi::EqualsLettersIgnoringAsciiCase(name, known.name); });
    return found == std::end(NamedInputTypes) ? InputType::Text : found->type;
}

bool IsHiddenInput(const Element& element) {
    return HasElementName(element, ElementName::HTML_input) && InputTypeOf(element) == InputType::Hidden;
}

bool IsSubmitButton(const Element& element) {
    if (HasElementName(element, ElementName::HTML_input)) return InputTypeOf(element) == InputType::Submit || InputTypeOf(element) == InputType::Image;
    const StringImpl* type = AttributeValue(element, NodeName::typeAttr);
    return HasElementName(element, ElementName::HTML_button) && !WtfAbi::EqualsLettersIgnoringAsciiCase(type, "reset") && !WtfAbi::EqualsLettersIgnoringAsciiCase(type, "button");
}

bool IsDisabledByFieldset(const Element& control) {
    const Element* previous = nullptr;
    for (const Element* ancestor = ParentElement(control); ancestor; previous = std::exchange(ancestor, ParentElement(*ancestor))) {
        if (HasElementName(*ancestor, ElementName::HTML_fieldset) && AttributeValue(*ancestor, NodeName::disabledAttr))
            return !previous || previous != LegendOf(*ancestor);
    }
    return false;
}

bool IsDisabledOrReadOnly(const Element& control) {
    return AttributeValue(control, NodeName::disabledAttr) || AttributeValue(control, NodeName::readonlyAttr) || IsDisabledByFieldset(control);
}

bool WillValidate(const Element& control) {
    if (IsDisabledOrReadOnly(control)) return false;
    if (!HasElementName(control, ElementName::HTML_input))
        return IsSubmitButton(control) || HasElementName(control, ElementName::HTML_select) || HasElementName(control, ElementName::HTML_textarea);
    const InputType type = InputTypeOf(control);
    return type != InputType::Button && type != InputType::Hidden && type != InputType::Image && type != InputType::Reset;
}

}
