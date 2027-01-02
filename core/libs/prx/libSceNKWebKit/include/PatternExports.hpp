#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/PatternAbi.hpp"

extern "C" {

void APS5_VABI _ZN7WebCore7Pattern24setPatternSpaceTransformERKNS_15AffineTransformE(NKWebKit::PatternAbi::Pattern* self, const WebCore::AffineTransform& transform);

}
