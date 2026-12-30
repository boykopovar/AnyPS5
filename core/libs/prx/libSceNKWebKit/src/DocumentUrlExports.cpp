/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008, 2009, 2011, 2012 Google Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) Research In Motion Limited 2010-2011. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Document.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/DocumentUrlExports.hpp"

#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

namespace {

using namespace NKWebKit::WebCoreAbi;
namespace Dom = NKWebKit::Dom;
namespace WtfAbi = NKWebKit::WtfAbi;
using Dom::Checked;
using WtfAbi::String;

}

extern "C" {

String APS5_VABI _ZNK7WebCore8Document6domainEv(const Document* self) {
    return ViewSecurityOrigin(Dom::SecurityOriginOf(Dom::RequireDocument(Checked(self, __func__)))).domain;
}

String APS5_VABI _ZNK7WebCore8Document29originIdentifierForPasteboardEv(const Document* self) {
    const Document& document = Dom::RequireDocument(Checked(self, __func__));
    String origin = _ZNK7WebCore14SecurityOrigin8toStringEv(&Dom::SecurityOriginOf(document));
    if (!WtfAbi::EqualsLiteral(origin.impl, "null")) return origin;
    if (!document.uniqueIdentifier.impl) const_cast<Document&>(document).uniqueIdentifier = Dom::CreateUniqueOriginIdentifier();
    return document.uniqueIdentifier;
}

void APS5_VABI _ZN7WebCore8Document14setDocumentURIERKN3WTF6StringE(Document* self, const String* uri) {
    Document& document = Dom::RequireDocument(Checked(self, __func__));
    document.documentURI = Checked(uri, __func__);
    Dom::UpdateBaseUrl(document);
}

OwnedUrl APS5_VABI _ZNK7WebCore8Document11completeURLERKN3WTF6StringENS_22ScriptExecutionContext9ForceUTF8E(const Document* self, const String* url, bool isUtf8Forced) {
    return Dom::CompleteUrl(Dom::RequireDocument(Checked(self, __func__)), Checked(url, __func__), isUtf8Forced);
}

}
