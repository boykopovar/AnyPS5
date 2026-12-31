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

#include "prx/libSceNKWebKit/include/DocumentRegistryExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"

#include <algorithm>
#include <new>
#include <utility>

namespace {

using namespace NKWebKit::WebCoreAbi;
using namespace NKWebKit::WtfAbi;
namespace Dom = NKWebKit::Dom;
using Dom::Checked;

struct PostedTask {
    VoidCallableWrapper base;
    ScriptExecutionContextIdentifier document;
    TaskFunction* function;

    ~PostedTask() { if (function) function->vtable->deletingDestructor(function); }
};

void APS5_VABI DestroyPostedTask(VoidCallableWrapper* self) {
    reinterpret_cast<PostedTask*>(self)->~PostedTask();
}

void APS5_VABI DeletePostedTask(VoidCallableWrapper* self) {
    delete reinterpret_cast<PostedTask*>(self);
}

void APS5_VABI CallPostedTask(VoidCallableWrapper* self) {
    const auto& task = *reinterpret_cast<PostedTask*>(self);
    const Dom::Ref<Document> document(Dom::DocumentByIdentifier(task.document));
    if (!document) return;
    Dom::RequireNoFrame(*document, "WebCore::Page::defersLoading");
    task.function->vtable->call(task.function, document->context);
}

Document& DocumentWithoutSvg(Document* self, const char* function) {
    Document& document = Dom::RequireDocument(Checked(self, function));
    if (document.sawElementsInKnownNamespaces) NotImplemented_nid_no_patch("WebCore::SVGSVGElement::insertedIntoAncestor");
    return document;
}

constexpr VoidCallableWrapperVtable PostedTaskVtable{DestroyPostedTask, DeletePostedTask, CallPostedTask};

}

extern "C" {

Dom::DocumentsMap* APS5_VABI _ZN7WebCore8Document15allDocumentsMapEv() {
    Dom::RequireWebKit613(__func__);
    return &Dom::AllDocumentsMap();
}

DocumentsRange APS5_VABI _ZN7WebCore8Document12allDocumentsEv() {
    Dom::RequireWebKit613(__func__);
    using Traits = Dom::DocumentsMapTraits;
    const Dom::DocumentsMap& documents = Dom::AllDocumentsMap();
    auto* const end = documents.table + documents.TableSize();
    auto* const first = std::find_if(documents.table, end, [](const Traits::Entry& entry) { return !Traits::IsEmpty(entry) && !Traits::IsDeleted(entry); });
    return {&documents, {first, end}, {end, end}};
}

void APS5_VABI _ZN7WebCore8Document8postTaskEONS_22ScriptExecutionContext4TaskE(Document* self, ScriptExecutionContextTask* task) {
    const Document& document = Dom::RequireDocument(Checked(self, __func__));
    Checked(Checked(task, __func__).function, __func__);
    auto* posted = new PostedTask{{&PostedTaskVtable}, document.context.identifier, std::exchange(task->function, nullptr)};
    VoidFunction function{&posted->base};
    _ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE(&function);
}

void APS5_VABI _ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE(Document* self, MediaCanStartListener* listener) {
    Document& document = Dom::RequireDocument(Checked(self, __func__));
    document.mediaCanStartListeners.Add(*EnsureWeakImpl(Checked(listener, __func__).weakPtrFactory, listener));
}

void APS5_VABI _ZN7WebCore8Document27removeMediaCanStartListenerERNS_21MediaCanStartListenerE(Document* self, MediaCanStartListener* listener) {
    Document& document = Dom::RequireDocument(Checked(self, __func__));
    document.mediaCanStartListeners.Remove(Checked(listener, __func__).weakPtrFactory);
}

SvgDocumentExtensions* APS5_VABI _ZN7WebCore8Document13svgExtensionsEv(Document* self) {
    return DocumentWithoutSvg(self, __func__).svgExtensions;
}

SvgDocumentExtensions* APS5_VABI _ZN7WebCore8Document19accessSVGExtensionsEv(Document* self) {
    return &Dom::EnsureSvgExtensions(DocumentWithoutSvg(self, __func__));
}

}
