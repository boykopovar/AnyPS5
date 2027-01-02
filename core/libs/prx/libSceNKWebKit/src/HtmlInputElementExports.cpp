/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2021 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 * Copyright (C) 2007 Samuel Weinig (sam@webkit.org)
 * Copyright (C) 2010-2021 Google Inc. All rights reserved.
 * Copyright (C) 2008 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2012 Samsung Electronics. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLInputElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLParserIdioms.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/HtmlInputElementExports.hpp"

#include "prx/libSceNKWebKit/include/WebCoreParsersExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::InputType;
using Dom::InputTypeOf;
using Markup::NodeName;
using WtfAbi::String;

constexpr unsigned DefaultSize = 20;

bool IsTextType(InputType type) {
    switch (type) {
    case InputType::Email:
    case InputType::Password:
    case InputType::Search:
    case InputType::Telephone:
    case InputType::Text:
    case InputType::Url:
        return true;
    default:
        return false;
    }
}

}

extern "C" {

String APS5_VABI _ZNK7WebCore16HTMLInputElement3altEv(const Element* self) {
    return Dom::ValueOf(Checked(self, __func__), NodeName::altAttr).string;
}

String APS5_VABI _ZNK7WebCore16HTMLInputElement12defaultValueEv(const Element* self) {
    return Dom::ValueOf(Checked(self, __func__), NodeName::valueAttr).string;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement8multipleEv(const Element* self) {
    return Dom::HasAttribute(Checked(self, __func__), NodeName::multipleAttr);
}

unsigned APS5_VABI _ZNK7WebCore16HTMLInputElement4sizeEv(const Element* self) {
    const auto size = _ZN7WebCore27parseHTMLNonNegativeIntegerEN3WTF10StringViewE(WtfAbi::ViewOf(Dom::AttributeValue(Checked(self, __func__), NodeName::sizeAttr)));
    return size.hasValue && size.value ? size.value : DefaultSize;
}

WtfAbi::Vector<WebCore::Color> APS5_VABI _ZNK7WebCore16HTMLInputElement15suggestedColorsEv(const Element* self) {
    Checked(self, __func__);
    return {};
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement6isTextEv(const Element* self) {
    return IsTextType(InputTypeOf(Checked(self, __func__)));
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isTextFieldEv(const Element* self) {
    const InputType type = InputTypeOf(Checked(self, __func__));
    return type == InputType::Number || IsTextType(type);
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isEmailFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Email;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isFileUploadEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::File;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement13isNumberFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Number;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement15isPasswordFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Password;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement13isSearchFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Search;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement16isTelephoneFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Telephone;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement10isURLFieldEv(const Element* self) {
    return InputTypeOf(Checked(self, __func__)) == InputType::Url;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isDateFieldEv(const Element* self) {
    Checked(self, __func__);
    return false;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement20isDateTimeLocalFieldEv(const Element* self) {
    Checked(self, __func__);
    return false;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement12isMonthFieldEv(const Element* self) {
    Checked(self, __func__);
    return false;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isTimeFieldEv(const Element* self) {
    Checked(self, __func__);
    return false;
}

bool APS5_VABI _ZNK7WebCore16HTMLInputElement11isWeekFieldEv(const Element* self) {
    Checked(self, __func__);
    return false;
}

}
