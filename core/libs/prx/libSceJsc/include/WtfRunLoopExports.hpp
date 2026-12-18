#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>

namespace Jsc::WtfAbi {

struct RunLoop {
};

struct RunLoopTimerBase {
    const void* const* vptr;
    void* runLoop;
    void* scheduledTask;
};

static_assert(sizeof(RunLoopTimerBase) == 24);
static_assert(alignof(RunLoopTimerBase) == 8);
static_assert(offsetof(RunLoopTimerBase, vptr) == 0);
static_assert(offsetof(RunLoopTimerBase, runLoop) == 8);
static_assert(offsetof(RunLoopTimerBase, scheduledTask) == 16);

} // namespace Jsc::WtfAbi

extern "C" {

void APS5_VABI _ZN3WTF7RunLoop14initializeMainEv();
bool APS5_VABI _ZN3WTF7RunLoop6isMainEv();
void APS5_VABI _ZN3WTF7RunLoop6wakeUpEv(Jsc::WtfAbi::RunLoop* self);
void APS5_VABI _ZN3WTF7RunLoop7iterateEv();
void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD0Ev(Jsc::WtfAbi::RunLoopTimerBase* self);

}
