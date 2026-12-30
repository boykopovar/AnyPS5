// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/AutomaticThread.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Box.h
/*
 * Copyright (C) 2016-2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#pragma once

#include "prx/libSceNKWebKit/src/WtfLocking.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

struct AutomaticThread;

struct LockBox {
    std::uint32_t refCount;
    Lock lock;
};

struct AutomaticThreadCondition {
    std::uint32_t refCount;
    Condition condition;
    Vector<AutomaticThread*> threads;
};

enum class PollResult : int { Work, Stop, Wait };

enum class WorkResult : int { Continue, Stop };

struct AutomaticThreadVtable {
    void (APS5_VABI* completeDestructor)(AutomaticThread* self);
    void (APS5_VABI* deletingDestructor)(AutomaticThread* self);
    const char* (APS5_VABI* name)(const AutomaticThread* self);
    PollResult (APS5_VABI* poll)(AutomaticThread* self, const LockHolder* locker);
    WorkResult (APS5_VABI* work)(AutomaticThread* self);
    void (APS5_VABI* threadDidStart)(AutomaticThread* self);
    void (APS5_VABI* threadIsStopping)(AutomaticThread* self, const LockHolder* locker);
    bool (APS5_VABI* shouldSleep)(AutomaticThread* self, const LockHolder* locker);
};

struct AutomaticThreadVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    AutomaticThreadVtable dispatch;
};

struct AutomaticThread {
    const AutomaticThreadVtable* vtable;
    std::uint32_t refCount;
    LockBox* lock;
    AutomaticThreadCondition* condition;
    double timeout;
    std::uint8_t threadType;
    bool isRunning;
    bool isWaiting;
    bool hasUnderlyingThread;
    Condition waitCondition;
    Condition isRunningCondition;
};

LockBox& CreateLockBox();
void ReleaseLockBox(LockBox* box);
AutomaticThreadCondition& CreateAutomaticThreadCondition();
void ReleaseAutomaticThreadCondition(AutomaticThreadCondition* condition);
void InitializeAutomaticThread(AutomaticThread& thread, LockBox& lock, AutomaticThreadCondition& condition, ThreadType type, double timeout);
void ReleaseAutomaticThread(AutomaticThread& thread);

static_assert(sizeof(LockBox) == 8);
static_assert(offsetof(LockBox, lock) == 4);
static_assert(sizeof(AutomaticThreadCondition) == 24);
static_assert(offsetof(AutomaticThreadCondition, condition) == 4);
static_assert(offsetof(AutomaticThreadCondition, threads) == 8);
static_assert(sizeof(AutomaticThreadVtable) == 64);
static_assert(sizeof(AutomaticThread) == 48);
static_assert(offsetof(AutomaticThread, refCount) == 8);
static_assert(offsetof(AutomaticThread, lock) == 16);
static_assert(offsetof(AutomaticThread, condition) == 24);
static_assert(offsetof(AutomaticThread, timeout) == 32);
static_assert(offsetof(AutomaticThread, threadType) == 40);
static_assert(offsetof(AutomaticThread, isRunning) == 41);
static_assert(offsetof(AutomaticThread, isWaiting) == 42);
static_assert(offsetof(AutomaticThread, hasUnderlyingThread) == 43);
static_assert(offsetof(AutomaticThread, waitCondition) == 44);
static_assert(offsetof(AutomaticThread, isRunningCondition) == 45);

}  // namespace NKWebKit::WtfAbi
