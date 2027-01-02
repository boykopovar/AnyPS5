// Derived from https://www.playstation.com/en-us/oss/ps5/webkit/ (WebKit-800.zip): Source/WTF/wtf/RunLoop.h
/*
 * Copyright (C) 2010-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Portions Copyright (c) 2010 Motorola Mobility, Inc.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include "prx/libSceNKWebKit/src/WtfDeque.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfParkingLotAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

struct RunLoop;
struct TimerBase;

enum class RunLoopStatus : int { Clear, Stopping };

enum class RunLoopCycleResult : int { Continue, Stop };

struct ScheduledTask {
    std::uint32_t refCount;
    TimerBase* timer;
    double scheduledTimePoint;
    double fireInterval;
    std::atomic<bool> isActive;
    bool isRepeating;
};

struct RunLoopVtable {
    void (APS5_VABI* completeDestructor)(RunLoop* self);
    void (APS5_VABI* deletingDestructor)(RunLoop* self);
    void (APS5_VABI* dispatch)(RunLoop* self, VoidFunction* function);
};

struct RunLoop {
    const RunLoopVtable* vtable;
    std::uint32_t refCount;
    Deque<VoidCallableWrapper*> currentIteration;
    Lock nextIterationLock;
    Deque<VoidCallableWrapper*> nextIteration;
    bool isFunctionDispatchSuspended;
    bool hasSuspendedFunctions;
    Lock loopLock;
    Condition readyToRun;
    Condition stopCondition;
    Vector<ScheduledTask*> schedules;
    Vector<RunLoopStatus*> mainLoops;
    bool shutdown;
    bool pendingTasks;
    VoidCallableWrapper* wakeUpCallback;
};

struct TimerBaseVtable {
    void (APS5_VABI* completeDestructor)(TimerBase* self);
    void (APS5_VABI* deletingDestructor)(TimerBase* self);
    void (APS5_VABI* fired)(TimerBase* self);
};

struct TimerBase {
    const TimerBaseVtable* vtable;
    RunLoop* runLoop;
    ScheduledTask* scheduledTask;
};

struct DispatchTimer {
    TimerBase base;
    VoidCallableWrapper* function;
};

struct SharedDispatchTimer {
    TimerBase base;
    std::uint32_t refCount;
    VoidCallableWrapper* function;
};

void InitializeMainRunLoop();
bool IsMainRunLoop();
void WakeUpRunLoop(RunLoop& loop);
void StartMainRunLoopTimer(VoidFunction& function, double delay);

static_assert(sizeof(ScheduledTask) == 40);
static_assert(offsetof(ScheduledTask, timer) == 8);
static_assert(offsetof(ScheduledTask, scheduledTimePoint) == 16);
static_assert(offsetof(ScheduledTask, fireInterval) == 24);
static_assert(offsetof(ScheduledTask, isActive) == 32);
static_assert(offsetof(ScheduledTask, isRepeating) == 33);
static_assert(sizeof(RunLoop) == 144);
static_assert(offsetof(RunLoop, refCount) == 8);
static_assert(offsetof(RunLoop, currentIteration) == 16);
static_assert(offsetof(RunLoop, nextIterationLock) == 48);
static_assert(offsetof(RunLoop, nextIteration) == 56);
static_assert(offsetof(RunLoop, isFunctionDispatchSuspended) == 88);
static_assert(offsetof(RunLoop, hasSuspendedFunctions) == 89);
static_assert(offsetof(RunLoop, loopLock) == 90);
static_assert(offsetof(RunLoop, readyToRun) == 91);
static_assert(offsetof(RunLoop, stopCondition) == 92);
static_assert(offsetof(RunLoop, schedules) == 96);
static_assert(offsetof(RunLoop, mainLoops) == 112);
static_assert(offsetof(RunLoop, shutdown) == 128);
static_assert(offsetof(RunLoop, pendingTasks) == 129);
static_assert(offsetof(RunLoop, wakeUpCallback) == 136);
static_assert(sizeof(TimerBase) == 24);
static_assert(offsetof(TimerBase, runLoop) == 8);
static_assert(offsetof(TimerBase, scheduledTask) == 16);
static_assert(sizeof(DispatchTimer) == 32);
static_assert(offsetof(DispatchTimer, function) == 24);
static_assert(sizeof(SharedDispatchTimer) == 40);
static_assert(offsetof(SharedDispatchTimer, refCount) == 24);
static_assert(offsetof(SharedDispatchTimer, function) == 32);

}  // namespace NKWebKit::WtfAbi
