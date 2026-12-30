#pragma once

#include <functional>

namespace NKWebKit::WtfAbi {

struct RunLoop;

}  // namespace NKWebKit::WtfAbi

namespace NKWebKit {

void DispatchOnRunLoop(WtfAbi::RunLoop& loop, std::function<void()> task);
void DispatchOnMainRunLoop(std::function<void()> task);
void FireTimerOnMainRunLoop(std::function<void()> timer);

}  // namespace NKWebKit
