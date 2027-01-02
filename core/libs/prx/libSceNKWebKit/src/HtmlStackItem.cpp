/*
 * Copyright (C) 2012 Company 100, Inc. All rights reserved.
 * Copyright (C) 2015 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLStackItem.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLElementStack.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#include "prx/libSceNKWebKit/src/HtmlStackItem.hpp"

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit::Html {

StackItem::StackItem(Dom::Ref<Dom::Element> element, std::vector<Dom::NewAttribute> attributes)
    : element(std::move(element)),
      elementName(Dom::ElementNameOf(*this->element)),
      nodeNamespace(Dom::NamespaceOf(*this->element)),
      attributes(std::move(attributes)) {}

const Dom::NewAttribute* StackItem::FindAttribute(const Markup::Name& name) const {
    const auto found = std::find_if(attributes.begin(), attributes.end(), [&](const Dom::NewAttribute& attribute) {
        return Markup::NamesMatch(*attribute.name.Get(), *name.Get());
    });
    return found == attributes.end() ? nullptr : &*found;
}

bool StackItem::HasLocalName(const WtfAbi::String& name) const {
    return element && element->tagName->m_localName == name.impl;
}

bool StackItem::IsNumberedHeader() const {
    switch (elementName) {
    case ElementName::HTML_h1:
    case ElementName::HTML_h2:
    case ElementName::HTML_h3:
    case ElementName::HTML_h4:
    case ElementName::HTML_h5:
    case ElementName::HTML_h6:
        return true;
    default:
        return false;
    }
}

bool StackItem::IsSpecial() const {
    switch (elementName) {
    case ElementName::HTML_address:
    case ElementName::HTML_applet:
    case ElementName::HTML_area:
    case ElementName::HTML_article:
    case ElementName::HTML_aside:
    case ElementName::HTML_base:
    case ElementName::HTML_basefont:
    case ElementName::HTML_bgsound:
    case ElementName::HTML_blockquote:
    case ElementName::HTML_body:
    case ElementName::HTML_br:
    case ElementName::HTML_button:
    case ElementName::HTML_caption:
    case ElementName::HTML_center:
    case ElementName::HTML_col:
    case ElementName::HTML_colgroup:
    case ElementName::HTML_command:
    case ElementName::HTML_dd:
    case ElementName::HTML_details:
    case ElementName::HTML_dir:
    case ElementName::HTML_div:
    case ElementName::HTML_dl:
    case ElementName::HTML_dt:
    case ElementName::HTML_embed:
    case ElementName::HTML_fieldset:
    case ElementName::HTML_figcaption:
    case ElementName::HTML_figure:
    case ElementName::HTML_footer:
    case ElementName::HTML_form:
    case ElementName::HTML_frame:
    case ElementName::HTML_frameset:
    case ElementName::HTML_h1:
    case ElementName::HTML_h2:
    case ElementName::HTML_h3:
    case ElementName::HTML_h4:
    case ElementName::HTML_h5:
    case ElementName::HTML_h6:
    case ElementName::HTML_head:
    case ElementName::HTML_header:
    case ElementName::HTML_hgroup:
    case ElementName::HTML_hr:
    case ElementName::HTML_html:
    case ElementName::HTML_iframe:
    case ElementName::HTML_img:
    case ElementName::HTML_input:
    case ElementName::HTML_li:
    case ElementName::HTML_link:
    case ElementName::HTML_listing:
    case ElementName::HTML_main:
    case ElementName::HTML_marquee:
    case ElementName::HTML_menu:
    case ElementName::HTML_meta:
    case ElementName::HTML_nav:
    case ElementName::HTML_noembed:
    case ElementName::HTML_noframes:
    case ElementName::HTML_noscript:
    case ElementName::HTML_object:
    case ElementName::HTML_ol:
    case ElementName::HTML_p:
    case ElementName::HTML_param:
    case ElementName::HTML_plaintext:
    case ElementName::HTML_pre:
    case ElementName::HTML_script:
    case ElementName::HTML_section:
    case ElementName::HTML_select:
    case ElementName::HTML_style:
    case ElementName::HTML_summary:
    case ElementName::HTML_table:
    case ElementName::HTML_tbody:
    case ElementName::HTML_td:
    case ElementName::HTML_template_:
    case ElementName::HTML_textarea:
    case ElementName::HTML_tfoot:
    case ElementName::HTML_th:
    case ElementName::HTML_thead:
    case ElementName::HTML_title:
    case ElementName::HTML_tr:
    case ElementName::HTML_ul:
    case ElementName::HTML_wbr:
    case ElementName::HTML_xmp:
    case ElementName::MathML_annotation_xml:
    case ElementName::MathML_mi:
    case ElementName::MathML_mo:
    case ElementName::MathML_mn:
    case ElementName::MathML_ms:
    case ElementName::MathML_mtext:
    case ElementName::SVG_desc:
    case ElementName::SVG_foreignObject:
    case ElementName::SVG_title:
        return true;
    default:
        return false;
    }
}

bool StackItem::IsMathMlTextIntegrationPoint() const {
    switch (elementName) {
    case ElementName::MathML_mi:
    case ElementName::MathML_mo:
    case ElementName::MathML_mn:
    case ElementName::MathML_ms:
    case ElementName::MathML_mtext:
        return true;
    default:
        return false;
    }
}

bool StackItem::IsHtmlIntegrationPoint() const {
    switch (elementName) {
    case ElementName::MathML_annotation_xml: {
        const Dom::NewAttribute* encoding = FindAttribute(Markup::NameForNode(Markup::NodeName::encodingAttr));
        return encoding && (WtfAbi::EqualsLettersIgnoringAsciiCase(encoding->value.impl, "text/html")
            || WtfAbi::EqualsLettersIgnoringAsciiCase(encoding->value.impl, "application/xhtml+xml"));
    }
    case ElementName::SVG_foreignObject:
    case ElementName::SVG_desc:
    case ElementName::SVG_title:
        return true;
    default:
        return false;
    }
}

}
