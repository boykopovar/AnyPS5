#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfMediaTimeRangeExports.hpp"
#include "prx/libSceNKWebKit/src/MediaTypes.hpp"

#include <cstddef>

extern "C" {

void APS5_VABI _ZN3WTF14MediaTimeRangeC1Ev(NKWebKit::MediaAbi::MediaTimeRange* self);
void APS5_VABI _ZN3WTF14MediaTimeRangeC2Ev(NKWebKit::MediaAbi::MediaTimeRange* self);
void* APS5_VABI _ZN3WTF14MediaTimeRangenwEm(std::size_t size);
void* APS5_VABI _ZN3WTF14MediaTimeRangenaEm(std::size_t size);
void* APS5_VABI _ZN3WTF14MediaTimeRangenwEmPv(std::size_t size, void* location);
void* APS5_VABI _ZN3WTF14MediaTimeRangenaEmPv(std::size_t size, void* location);
void* APS5_VABI _ZN3WTF14MediaTimeRangenwEm10NotNullTagPv(std::size_t size, NKWebKit::MediaAbi::NotNullTag tag, void* location);
void APS5_VABI _ZN3WTF14MediaTimeRangedlEPv(void* pointer);
void APS5_VABI _ZN3WTF14MediaTimeRangedaEPv(void* pointer);
void* APS5_VABI _ZN9Inspector20InspectorTargetAgentnwEm10NotNullTagPv(std::size_t size, NKWebKit::MediaAbi::NotNullTag tag, void* location);
void* APS5_VABI _ZN7WebCore17NowPlayingManagernwEm10NotNullTagPv(std::size_t size, NKWebKit::MediaAbi::NotNullTag tag, void* location);
void* APS5_VABI _ZN7WebCore18PrewarmInformationnwEm10NotNullTagPv(std::size_t size, NKWebKit::MediaAbi::NotNullTag tag, void* location);
void* APS5_VABI _ZN7WebCore18PrewarmInformationnaEmPv(std::size_t size, void* location);
void* APS5_VABI _ZN7WebCore21MediaRecorderProvidernwEm10NotNullTagPv(std::size_t size, NKWebKit::MediaAbi::NotNullTag tag, void* location);

}
