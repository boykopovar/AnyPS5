// Derived from neonmodder123/PS5-WebKit-11.x/Source/WTF/wtf/RunLoop.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WTF/wtf/generic/RunLoopGeneric.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKRunLoop.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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
/*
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
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/FirstError.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libc/include/General.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace {
std::mutex s_mutex;
std::condition_variable s_readyToRun;
std::deque<std::function<void()>> s_currentIteration;
std::deque<std::function<void()>> s_nextIteration;
std::deque<std::function<void()>> s_dueTimers;
bool s_pendingTasks = false;

enum class Status { Clear, Stopping };
std::vector<Status*> s_runningLoops;

class RunningLoop {
public:
    RunningLoop() {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_runningLoops.push_back(&status);
    }
    RunningLoop(const RunningLoop&) = delete;
    RunningLoop& operator=(const RunningLoop&) = delete;

    ~RunningLoop() {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_runningLoops.pop_back();
    }

    bool StartIteration(std::deque<std::function<void()>>& firedTimers) {
        std::unique_lock<std::mutex> lock(s_mutex);
        s_readyToRun.wait(lock, [this] { return s_pendingTasks || !s_currentIteration.empty() || status == Status::Stopping; });
        if (status == Status::Stopping) return false;
        s_pendingTasks = false;
        s_currentIteration.insert(s_currentIteration.end(), std::make_move_iterator(s_nextIteration.begin()), std::make_move_iterator(s_nextIteration.end()));
        s_nextIteration.clear();
        firedTimers = std::exchange(s_dueTimers, {});
        return true;
    }

private:
    Status status = Status::Clear;
};

std::function<void()> TakeTask() {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_currentIteration.empty()) return nullptr;
    auto task = std::move(s_currentIteration.front());
    s_currentIteration.pop_front();
    return task;
}
}

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_nextIteration.push_back(std::move(task));
        s_pendingTasks = true;
    }
    s_readyToRun.notify_all();
}

void FireTimerOnMainRunLoop(std::function<void()> timer) {
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_dueTimers.push_back(std::move(timer));
        s_pendingTasks = true;
    }
    s_readyToRun.notify_all();
}

}  // namespace NKWebKit

extern "C" {

void APS5_VABI WKRunLoopInitializeMain() {
    _ZN3WTF20initializeMainThreadEv();
}

void APS5_VABI WKRunLoopRunMain() {
    if (!_ZN3WTF13isMainRunLoopEv()) NotImplemented_nid_no_patch("WKRunLoopRunMain: the run loop of another thread than the main thread");
    RunningLoop loop;
    std::deque<std::function<void()>> firedTimers;
    while (loop.StartIteration(firedTimers)) {
        NKWebKit::FirstError error;
        for (const auto& timer : firedTimers) error.Keep(timer);
        error.Throw();
        while (const auto task = TakeTask()) task();
    }
}

void APS5_VABI WKRunLoopStopMain() {
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_runningLoops.empty()) return;
        *s_runningLoops.back() = Status::Stopping;
    }
    s_readyToRun.notify_all();
}

void APS5_VABI WKRunLoopCallOnMainThread(WKRunLoopFunction function, void* context) {
    if (function) NKWebKit::DispatchOnMainRunLoop([function, context] { function(context); });
}

}
