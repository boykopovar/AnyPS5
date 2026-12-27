#pragma once

#include <functional>

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()> task);

}  // namespace NKWebKit
