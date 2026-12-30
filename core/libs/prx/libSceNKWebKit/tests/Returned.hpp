#pragma once

#include "prx/libSceNKWebKit/include/BasicFilterOperationExports.hpp"

#include <stdexcept>

template<typename TResult, typename... TParameters, typename... TArguments>
WebCore::BasicFilterOperationRef<TResult> Returned(TResult** (APS5_VABI* function)(TResult**, TParameters...), TArguments&&... arguments) {
    TResult* result = nullptr;
    if (function(&result, arguments...) != &result) throw std::logic_error("the result pointer does not come back");
    return WebCore::BasicFilterOperationRef<TResult>(result);
}
