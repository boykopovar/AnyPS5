/*
 * Copyright (C) 2010-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Portions Copyright (c) 2010 Motorola Mobility, Inc.  All rights reserved.
 * Copyright (C) 2016 Konstantin Tokavev <annulen@yandex.ru>
 * Copyright (C) 2016 Yusuke Suzuki <utatane.tea@gmail.com>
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
 *
 * Derived from Source/WTF/wtf/RunLoop.h, Source/WTF/wtf/RunLoop.cpp, and Source/WTF/wtf/generic/RunLoopGeneric.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libSceJsc/include/WtfRunLoopExports.hpp"
#include "prx/libc/include/Api.hpp"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace {

struct RunLoopState {
    std::mutex mutex;
    std::condition_variable readyToRun;
    bool pendingTasks = false;
    bool isFunctionDispatchSuspended = false;
    bool hasSuspendedFunctions = false;
};

struct RunLoopRegistry {
    std::mutex mutex;
    std::unordered_map<const void*, std::weak_ptr<RunLoopState>> runLoops;
};

RunLoopRegistry& Registry() {
    static auto* registry = new RunLoopRegistry;
    return *registry;
}

struct ThreadRunLoopSlot {
    Jsc::WtfAbi::RunLoop loop{};
    std::shared_ptr<RunLoopState> state;

    ~ThreadRunLoopSlot() {
        if (!state) return;
        auto& registry = Registry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        const auto it = registry.runLoops.find(&loop);
        if (it != registry.runLoops.end()) {
            const auto existing = it->second.lock();
            if (!existing || existing.get() == state.get()) {
                registry.runLoops.erase(it);
            }
        }
    }
};

std::once_flag s_mainOnce;
std::atomic<bool> s_mainInitialized{false};
std::thread::id s_mainThreadId;
thread_local ThreadRunLoopSlot t_currentRunLoop{};

std::shared_ptr<RunLoopState> FindRunLoopState(const void* runLoop) {
    auto& registry = Registry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto it = registry.runLoops.find(runLoop);
    if (it == registry.runLoops.end()) return nullptr;
    auto state = it->second.lock();
    if (!state) {
        registry.runLoops.erase(it);
    }
    return state;
}

std::shared_ptr<RunLoopState> CurrentRunLoopState() {
    if (!t_currentRunLoop.state) {
        auto state = std::make_shared<RunLoopState>();
        auto& registry = Registry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        registry.runLoops[&t_currentRunLoop.loop] = state;
        t_currentRunLoop.state = state;
    }
    return t_currentRunLoop.state;
}

} // namespace

extern "C" {

void APS5_VABI _ZN3WTF7RunLoop14initializeMainEv() {
    std::call_once(s_mainOnce, [] {
        CurrentRunLoopState();
        s_mainThreadId = std::this_thread::get_id();
        s_mainInitialized.store(true, std::memory_order_release);
    });
}

bool APS5_VABI _ZN3WTF7RunLoop6isMainEv() {
    return s_mainInitialized.load(std::memory_order_acquire) && std::this_thread::get_id() == s_mainThreadId;
}

void APS5_VABI _ZN3WTF7RunLoop6wakeUpEv(Jsc::WtfAbi::RunLoop* self) {
    if (!self) {
        throw std::invalid_argument("WTF::RunLoop::wakeUp: null RunLoop");
    }
    if (const auto state = FindRunLoopState(self)) {
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->pendingTasks = true;
        }
        state->readyToRun.notify_one();
    }
}

void APS5_VABI _ZN3WTF7RunLoop7iterateEv() {
    const auto state = CurrentRunLoopState();
    std::lock_guard<std::mutex> lock(state->mutex);
    state->pendingTasks = false;
    state->isFunctionDispatchSuspended = false;
    state->hasSuspendedFunctions = false;
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD0Ev(Jsc::WtfAbi::RunLoopTimerBase* self) {
    if (!self) {
        throw std::invalid_argument("WTF::RunLoop::TimerBase::~TimerBase: null TimerBase");
    }
    if (self->runLoop) {
        if (const auto state = FindRunLoopState(self->runLoop)) {
            std::lock_guard<std::mutex> lock(state->mutex);
            self->scheduledTask = nullptr;
            self->runLoop = nullptr;
        } else {
            self->scheduledTask = nullptr;
            self->runLoop = nullptr;
        }
    } else {
        self->scheduledTask = nullptr;
    }
    _ZdlPv_nid_postfix(self);
}

}
