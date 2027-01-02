#pragma once

#include <functional>

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()> task);
void EnsureOnMainRunLoop(std::function<void()> task);
void FireTimerOnMainRunLoop(std::function<void()> timer, double delay = 0);

}  // namespace NKWebKit
