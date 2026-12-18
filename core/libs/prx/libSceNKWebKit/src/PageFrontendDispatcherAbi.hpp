#pragma once

#include "prx/libSceNKWebKit/src/InspectorFrontendRouterAbi.hpp"

#include <cstddef>

namespace NKWebKit::InspectorAbi {

struct PageFrontendDispatcher {
    FrontendRouter* frontendRouter;
};

static_assert(sizeof(PageFrontendDispatcher) == 8);
static_assert(offsetof(PageFrontendDispatcher, frontendRouter) == 0);

}  // namespace NKWebKit::InspectorAbi
