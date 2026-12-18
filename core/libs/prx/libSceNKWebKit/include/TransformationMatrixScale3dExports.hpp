#pragma once

#include "SceTypes.hpp"

namespace WebCore { struct TransformationMatrix; }

extern "C" {
WebCore::TransformationMatrix& APS5_VABI _ZN7WebCore20TransformationMatrix7scale3dEddd(WebCore::TransformationMatrix* self, double sx, double sy, double sz);
}
