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
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2015-2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/loader/FormSubmission.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2007 Samuel Weinig (sam@webkit.org)
 *
 * Derived from Source/WebCore/html/HTMLButtonElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010-2021 Google Inc. All rights reserved.
 * Copyright (C) 2011-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Samsung Electronics. All rights reserved.
 *
 * Derived from Source/WebCore/html/InputType.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLTextFormControlElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2007 Samuel Weinig (sam@webkit.org)
 *
 * Derived from Source/WebCore/html/HTMLTextAreaElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLLabelElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/HtmlFormElementExports.hpp"

#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/HtmlAutofill.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::HasElementName;
using Dom::InputType;
using Dom::Ref;
using Markup::ElementName;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::EqualLettersIgnoringASCIICase;
using WtfAbi::String;
using WtfAbi::StringImpl;
using WtfAbi::ViewOf;

struct AutofillStates {
    AtomString on{WtfAbi::AtomFrom("on")};
    AtomString off{WtfAbi::AtomFrom("off")};
};

String ActionOf(const Element& element, NodeName attributeName) {
    const Document& document = Dom::DocumentOf(element);
    const String& action = Dom::ValueOf(element, attributeName).string;
    if (!action.impl || !action.impl->length) return Dom::AsAtom(document.url.impl).string;
    OwnedUrl url = Dom::CompleteUrl(document, _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(action), false);
    return String(std::exchange(url.impl, nullptr));
}

String MethodNameFor(const StringImpl* method) {
    if (EqualLettersIgnoringASCIICase(ViewOf(method), "dialog")) NotImplemented_nid_no_patch("WebCore::Settings::dialogElementEnabled");
    return WtfAbi::MakeString(EqualLettersIgnoringASCIICase(ViewOf(method), "post") ? u"post" : u"get");
}

String EncodingTypeFor(const StringImpl* type) {
    if (EqualLettersIgnoringASCIICase(ViewOf(type), "multipart/form-data")) return WtfAbi::MakeString(u"multipart/form-data");
    return WtfAbi::MakeString(EqualLettersIgnoringASCIICase(ViewOf(type), "text/plain") ? u"text/plain" : u"application/x-www-form-urlencoded");
}

bool IsHiddenInput(const Element& element) {
    return HasElementName(element, ElementName::HTML_input) && Dom::InputTypeOf(element) == InputType::Hidden;
}

bool IsSubmitButton(const Element& element) {
    const WtfAbi::StringView type = ViewOf(Dom::AttributeValue(element, NodeName::typeAttr));
    return HasElementName(element, ElementName::HTML_button) && !EqualLettersIgnoringASCIICase(type, "reset") && !EqualLettersIgnoringASCIICase(type, "button");
}

bool SupportsValidation(const Element& element) {
    if (!HasElementName(element, ElementName::HTML_input))
        return IsSubmitButton(element) || HasElementName(element, ElementName::HTML_select) || HasElementName(element, ElementName::HTML_textarea);
    const InputType type = Dom::InputTypeOf(element);
    return type != InputType::Button && type != InputType::Hidden && type != InputType::Image && type != InputType::Reset;
}

bool SupportsLabels(const Element& element) {
    switch (Dom::ElementNameOf(element)) {
    case ElementName::HTML_button:
    case ElementName::HTML_meter:
    case ElementName::HTML_output:
    case ElementName::HTML_progress:
    case ElementName::HTML_select:
    case ElementName::HTML_textarea:
        return true;
    case ElementName::HTML_input:
        return !IsHiddenInput(element);
    case ElementName::HTML_keygen:
        NotImplemented_nid_no_patch("WebCore::RuntimeEnabledFeatures::keygenElementEnabled");
    default:
        return false;
    }
}

Element* ControlOf(const Element& label) {
    if (const StringImpl* id = Dom::AttributeValue(label, NodeName::forAttr)) {
        Element* element = Dom::HasFlag(label, NodeFlagIsConnected) ? Dom::ElementById(*label.treeScope, *id) : nullptr;
        return element && SupportsLabels(*element) ? element : nullptr;
    }
    for (const Node* node = Dom::NextInTree(label, &label); node; node = Dom::NextInTree(*node, &label)) {
        const Element* element = Dom::As<Element>(node);
        if (element && SupportsLabels(*element)) return const_cast<Element*>(element);
    }
    return nullptr;
}

}

extern "C" {

String APS5_VABI _ZNK7WebCore15HTMLFormElement6actionEv(const Element* self) {
    return ActionOf(Checked(self, __func__), NodeName::actionAttr);
}

String APS5_VABI _ZNK7WebCore15HTMLFormElement6methodEv(const Element* self) {
    return MethodNameFor(Dom::AttributeValue(Checked(self, __func__), NodeName::methodAttr));
}

const AtomString* APS5_VABI _ZNK7WebCore15HTMLFormElement12autocompleteEv(const Element* self) {
    const bool isOff = WtfAbi::EqualsLettersIgnoringAsciiCase(Dom::AttributeValue(Checked(self, __func__), NodeName::autocompleteAttr), "off");
    const auto& states = HostThreadLocal<AutofillStates, AutofillStates>();
    return isOff ? &states.off : &states.on;
}

String APS5_VABI _ZNK7WebCore22HTMLFormControlElement10formActionEv(const Element* self) {
    return ActionOf(Checked(self, __func__), NodeName::formactionAttr);
}

String APS5_VABI _ZNK7WebCore22HTMLFormControlElement11formEnctypeEv(const Element* self) {
    const StringImpl* type = Dom::AttributeValue(Checked(self, __func__), NodeName::formenctypeAttr);
    return type ? EncodingTypeFor(type) : Dom::EmptyAtom().string;
}

String APS5_VABI _ZNK7WebCore22HTMLFormControlElement10formMethodEv(const Element* self) {
    const StringImpl* method = Dom::AttributeValue(Checked(self, __func__), NodeName::formmethodAttr);
    return method ? MethodNameFor(method) : Dom::EmptyAtom().string;
}

String APS5_VABI _ZNK7WebCore22HTMLFormControlElement12autocompleteEv(const Element* self) {
    const Element& control = Checked(self, __func__);
    return Dom::AutofillValue(Dom::AttributeValue(control, NodeName::autocompleteAttr), IsHiddenInput(control));
}

bool APS5_VABI _ZNK7WebCore22HTMLFormControlElement12willValidateEv(const Element* self) {
    const Element& control = Checked(self, __func__);
    return SupportsValidation(control) && !Dom::IsDisabledOrReadOnly(control);
}

bool APS5_VABI _ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(const Element* self) {
    return !Dom::IsDisabledOrReadOnly(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(const Element* self) {
    return Dom::ChildTextContent(Checked(self, __func__));
}

Ref<Element> APS5_VABI _ZNK7WebCore16HTMLLabelElement7controlEv(const Element* self) {
    return Ref<Element>(ControlOf(Checked(self, __func__)));
}

}
