#pragma once

#include "SceTypes.hpp"

namespace WebCore { struct FloatRect; struct FloatPoint; }

extern "C" {
void APS5_VABI _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(WebCore::FloatRect* self, const WebCore::FloatPoint& p0, const WebCore::FloatPoint& p1, const WebCore::FloatPoint& p2, const WebCore::FloatPoint& p3);
}
