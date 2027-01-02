/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Simon Hausmann <hausmann@kde.org>
 * Copyright (C) 2003-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *
 * Derived from Source/WebCore/html/HTMLAnchorElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2003, 2008, 2009, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLBaseElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Derived from Source/WebCore/html/HTMLLinkElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTitleElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/HtmlDocumentElementExports.hpp"

#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::ValueOf;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::String;

OwnedUrl AddressOf(const Element& anchor) {
    return Dom::CompleteUrl(Dom::DocumentOf(anchor), ValueOf(anchor, NodeName::hrefAttr).string, false);
}

}

extern "C" {

OwnedUrl APS5_VABI _ZNK7WebCore17HTMLAnchorElement4hrefEv(const Element* self) {
    return AddressOf(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore17HTMLAnchorElement6originEv(const Element* self) {
    const OwnedUrl url = AddressOf(Checked(self, __func__));
    return _ZNK7WebCore14SecurityOrigin8toStringEv(_ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&url).m_ptr);
}

String APS5_VABI _ZN7WebCore17HTMLAnchorElement4textEv(const Element* self) {
    return Dom::TextContent(Checked(self, __func__), false);
}

String APS5_VABI _ZNK7WebCore15HTMLBaseElement4hrefEv(const Element* self) {
    const Element& base = Checked(self, __func__);
    const String& value = ValueOf(base, NodeName::hrefAttr).string;
    const String& href = value.impl ? value : Dom::EmptyAtom().string;
    OwnedUrl url = Dom::CompleteFallbackUrl(Dom::DocumentOf(base), _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(href), false);
    return Dom::IsValid(url) ? String(std::exchange(url.impl, nullptr)) : href;
}

const AtomString* APS5_VABI _ZNK7WebCore15HTMLLinkElement3relEv(const Element* self) {
    return &ValueOf(Checked(self, __func__), NodeName::relAttr);
}

String APS5_VABI _ZNK7WebCore15HTMLLinkElement11crossOriginEv(const Element* self) {
    return Dom::CrossOriginOf(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore17HTMLScriptElement11crossOriginEv(const Element* self) {
    return Dom::CrossOriginOf(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore16HTMLTitleElement4textEv(const Element* self) {
    return Dom::ChildTextContent(Checked(self, __func__));
}

}
