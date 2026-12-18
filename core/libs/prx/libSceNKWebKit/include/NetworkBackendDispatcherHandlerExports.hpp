#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

extern "C" {

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(void* self, const NKWebKit::WtfAbi::String* content, const NKWebKit::WtfAbi::String* mimeType, int status);
void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(void* self);
void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(void* self, const void* other);
void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(void* self);
void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev(void* self);

}
