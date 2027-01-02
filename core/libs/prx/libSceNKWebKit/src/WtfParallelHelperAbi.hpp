// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ParallelHelperPool.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/SharedTask.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WeakRandom.h
/*
 * Copyright (C) 2015-2017 Apple Inc. All rights reserved.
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
 * Copyright (C) 2009, 2015 Apple Inc. All rights reserved.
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
 *
 * Vigna, Sebastiano (2014). "Further scramblings of Marsaglia's xorshift
 * generators". arXiv:1404.0390 (http://arxiv.org/abs/1404.0390)
 *
 * See also https://en.wikipedia.org/wiki/Xorshift.
 */

#pragma once

#include "prx/libSceNKWebKit/src/WtfAutomaticThreadAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

struct SharedTask;

struct SharedTaskVtable {
    void (APS5_VABI* completeDestructor)(SharedTask* self);
    void (APS5_VABI* deletingDestructor)(SharedTask* self);
    void (APS5_VABI* run)(SharedTask* self);
};

struct SharedTask {
    const SharedTaskVtable* vtable;
    std::uint32_t refCount;
};

struct WeakRandom {
    unsigned seed;
    std::uint64_t low;
    std::uint64_t high;
};

struct ParallelHelperClient;

struct ParallelHelperPool {
    std::uint32_t refCount;
    LockBox* lock;
    AutomaticThreadCondition* workAvailable;
    Condition workComplete;
    WeakRandom random;
    Vector<ParallelHelperClient*> clients;
    Vector<AutomaticThread*> threads;
    CString threadName;
    unsigned numThreads;
    bool isDying;
};

struct ParallelHelperClient {
    ParallelHelperPool* pool;
    SharedTask* task;
    unsigned activeCount;
};

static_assert(sizeof(SharedTaskVtable) == 24);
static_assert(offsetof(SharedTask, refCount) == 8);
static_assert(sizeof(WeakRandom) == 24);
static_assert(sizeof(ParallelHelperPool) == 104);
static_assert(offsetof(ParallelHelperPool, lock) == 8);
static_assert(offsetof(ParallelHelperPool, workAvailable) == 16);
static_assert(offsetof(ParallelHelperPool, workComplete) == 24);
static_assert(offsetof(ParallelHelperPool, random) == 32);
static_assert(offsetof(ParallelHelperPool, clients) == 56);
static_assert(offsetof(ParallelHelperPool, threads) == 72);
static_assert(offsetof(ParallelHelperPool, threadName) == 88);
static_assert(offsetof(ParallelHelperPool, numThreads) == 96);
static_assert(offsetof(ParallelHelperPool, isDying) == 100);
static_assert(sizeof(ParallelHelperClient) == 24);
static_assert(offsetof(ParallelHelperClient, task) == 8);
static_assert(offsetof(ParallelHelperClient, activeCount) == 16);

}  // namespace NKWebKit::WtfAbi
