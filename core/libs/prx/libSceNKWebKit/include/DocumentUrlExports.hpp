#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document6domainEv(const NKWebKit::WebCoreAbi::Document* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore8Document29originIdentifierForPasteboardEv(const NKWebKit::WebCoreAbi::Document* self);
void APS5_VABI _ZN7WebCore8Document14setDocumentURIERKN3WTF6StringE(NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* uri);
NKWebKit::WebCoreAbi::OwnedUrl APS5_VABI _ZNK7WebCore8Document11completeURLERKN3WTF6StringENS_22ScriptExecutionContext9ForceUTF8E(const NKWebKit::WebCoreAbi::Document* self, const NKWebKit::WtfAbi::String* url, bool isUtf8Forced);

}
