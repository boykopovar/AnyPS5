#pragma once

#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"

namespace WebCore {

IntRect EnclosingIntRect(const FloatRect613& rect);
FloatRect BoundingBox(const FloatQuad& quad);

}  // namespace WebCore
