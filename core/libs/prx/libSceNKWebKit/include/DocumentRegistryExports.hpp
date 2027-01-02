#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"

#include <cstddef>

namespace NKWebKit::WebCoreAbi {

struct DocumentsIterator {
    Dom::DocumentsMapTraits::Entry* position;
    Dom::DocumentsMapTraits::Entry* end;
};

struct DocumentsRange {
    const Dom::DocumentsMap* documents;
    DocumentsIterator begin;
    DocumentsIterator end;
};

struct TaskFunction;

struct TaskFunctionVtable {
    void (APS5_VABI* completeDestructor)(TaskFunction* self);
    void (APS5_VABI* deletingDestructor)(TaskFunction* self);
    void (APS5_VABI* call)(TaskFunction* self, ScriptExecutionContext& context);
};

struct TaskFunction {
    const TaskFunctionVtable* vtable;
};

struct ScriptExecutionContextTask {
    TaskFunction* function;
    bool isCleanupTask;
};

struct MediaCanStartListener {
    const void* vtable;
    DefaultWeakPtrImpl* weakPtrFactory;
};

static_assert(sizeof(DocumentsIterator) == 16);
static_assert(sizeof(DocumentsRange) == 40);
static_assert(offsetof(DocumentsRange, begin) == 8);
static_assert(offsetof(DocumentsRange, end) == 24);
static_assert(offsetof(TaskFunctionVtable, call) == 16);
static_assert(sizeof(ScriptExecutionContextTask) == 16);
static_assert(offsetof(ScriptExecutionContextTask, isCleanupTask) == 8);
static_assert(sizeof(MediaCanStartListener) == 16);
static_assert(offsetof(MediaCanStartListener, weakPtrFactory) == 8);

}

extern "C" {

NKWebKit::Dom::DocumentsMap* APS5_VABI _ZN7WebCore8Document15allDocumentsMapEv();
NKWebKit::WebCoreAbi::DocumentsRange APS5_VABI _ZN7WebCore8Document12allDocumentsEv();
void APS5_VABI _ZN7WebCore8Document8postTaskEONS_22ScriptExecutionContext4TaskE(NKWebKit::WebCoreAbi::Document* self, NKWebKit::WebCoreAbi::ScriptExecutionContextTask* task);
void APS5_VABI _ZN7WebCore8Document24addMediaCanStartListenerERNS_21MediaCanStartListenerE(NKWebKit::WebCoreAbi::Document* self, NKWebKit::WebCoreAbi::MediaCanStartListener* listener);
void APS5_VABI _ZN7WebCore8Document27removeMediaCanStartListenerERNS_21MediaCanStartListenerE(NKWebKit::WebCoreAbi::Document* self, NKWebKit::WebCoreAbi::MediaCanStartListener* listener);
NKWebKit::WebCoreAbi::SvgDocumentExtensions* APS5_VABI _ZN7WebCore8Document13svgExtensionsEv(NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WebCoreAbi::SvgDocumentExtensions* APS5_VABI _ZN7WebCore8Document19accessSVGExtensionsEv(NKWebKit::WebCoreAbi::Document* self);

}
