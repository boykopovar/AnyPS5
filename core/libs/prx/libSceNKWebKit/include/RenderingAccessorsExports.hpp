#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WebKitFieldAccess.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI _ZNK7WebCore10ScrollView14scrollbarModesERNS_13ScrollbarModeES2_(const void* self, std::uint8_t* horizontalMode, std::uint8_t* verticalMode);
NKWebKit::FieldAccess::IntRect APS5_VABI _ZNK7WebCore6Widget9frameRectEv(const void* self);
void* APS5_VABI _ZNK7WebCore6Widget6parentEv(const void* self);
void* APS5_VABI _ZNK7WebCore10RenderText8textNodeEv(const void* self);
void* APS5_VABI _ZNK7WebCore13HitTestResult21innerNonSharedElementEv(const void* self);
void* APS5_VABI _ZNK7WebCore13HitTestResult10targetNodeEv(const void* self);

}
