// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WorkerPool.h
/*
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>.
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

#include "prx/libSceNKWebKit/src/WtfAutomaticThreadAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfDeque.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

struct WorkerPool {
    std::uint32_t refCount;
    LockBox* lock;
    AutomaticThreadCondition* condition;
    double timeout;
    double lastTimeoutTime;
    unsigned activeWorkers;
    Vector<AutomaticThread*> workers;
    Deque<VoidCallableWrapper*> tasks;
    const char* name;
};

static_assert(sizeof(WorkerPool) == 104);
static_assert(offsetof(WorkerPool, lock) == 8);
static_assert(offsetof(WorkerPool, condition) == 16);
static_assert(offsetof(WorkerPool, timeout) == 24);
static_assert(offsetof(WorkerPool, lastTimeoutTime) == 32);
static_assert(offsetof(WorkerPool, activeWorkers) == 40);
static_assert(offsetof(WorkerPool, workers) == 48);
static_assert(offsetof(WorkerPool, tasks) == 64);
static_assert(offsetof(WorkerPool, name) == 96);

}  // namespace NKWebKit::WtfAbi
