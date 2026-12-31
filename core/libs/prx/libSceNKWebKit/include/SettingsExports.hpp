#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"

extern "C" {

bool APS5_VABI _ZNK7WebCore8Settings15isScriptEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings16areImagesEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings16showDebugBordersEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings18showRepaintCounterEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings18webSecurityEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings23needsSiteSpecificQuirksEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings23webRTCEncryptionEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings26authorAndUserStylesEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);
bool APS5_VABI _ZNK7WebCore8Settings28iceCandidateFilteringEnabledEv(const NKWebKit::WebCoreAbi::Settings* self);

}
