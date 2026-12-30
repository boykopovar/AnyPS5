// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Threading.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/posix/ThreadingPOSIX.cpp
/*
 * Copyright (C) 2008-2020 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer. 
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution. 
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2007, 2009, 2015 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Justin Haygood <jhaygood@reaktix.com>
 * Copyright (C) 2011 Research In Motion Limited. All rights reserved.
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer. 
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution. 
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission. 
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2013, 2016 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadExports.hpp"
#include "prx/libSceNKWebKit/src/WtfPrintStream.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace NKWebKit::WtfAbi {

namespace {

constexpr std::size_t DefaultStackSize = 64 * 1024;
constexpr std::size_t JavaScriptStackSize = 512 * 1024;

struct NewThreadContext {
    std::mutex mutex;
    std::string name;
    std::function<void()> entryPoint;
    Thread* thread;
};

void Check(int result, const char* call) {
    if (result != 0) throw std::runtime_error(std::string("WTF::Thread: ") + call + " failed with " + std::to_string(result));
}

void SetFlag(Thread& thread, std::uint8_t flag) {
    std::atomic_ref(thread.flags).fetch_or(flag);
}

bool HasFlag(Thread& thread, std::uint8_t flag) {
    return std::atomic_ref(thread.flags).load() & flag;
}

void LeaveThreadGroups(Thread& thread) {
    std::vector<ThreadGroupReference> groups;
    {
        const WordLockHolder locker(thread.mutex);
        thread.threadGroupMap.ForEach([&](const ThreadGroupReference& entry) {
            if (LibcxxWeakCount* alive = _ZNSt3__119__shared_weak_count4lockEv_nid_postfix(entry.control)) {
                ThreadGroupReference& group = groups.emplace_back();
                group.group = entry.group;
                group.control = alive;
            }
        });
        SetFlag(thread, ThreadIsShuttingDown);
    }
    for (ThreadGroupReference& reference : groups) {
        {
            const WordLockHolder groupLocker(reference.group->lock);
            const WordLockHolder locker(thread.mutex);
            RemoveMember(*reference.group, thread);
        }
        ReleaseSharedGroup(*std::exchange(reference.control, nullptr));
    }
    const WordLockHolder locker(thread.mutex);
    SetFlag(thread, ThreadDidExit);
}

template<typename Operation>
decltype(auto) WithProgramThread(Thread& thread, Operation operation) {
    return NKWebKit::WithProgramLayout<Thread610, Thread613, Thread616>([&]<typename Layout>(std::type_identity<Layout>) -> decltype(auto) {
        return operation(reinterpret_cast<Layout&>(thread));
    });
}

void ReleaseClientData(Thread& thread) {
    WithProgramThread(thread, [](auto& programThread) {
        if constexpr (requires { programThread.clientData; }) {
            ThreadClientData* const data = std::exchange(programThread.clientData, nullptr);
            if (data && DropReference(*data)) data->vtable->deletingDestructor(data);
        }
    });
}

void MarkUnregisteredFromAllThreads(Thread& thread) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) SetFlag(thread, ThreadDidUnregisterFromAllThreads616);
    else thread.didUnregisterFromAllThreads = true;
}

PthreadKey CurrentThreadKey();

void SetCurrentThread(Thread& thread) {
    Check(pthread_setspecific_nid_postfix(CurrentThreadKey(), &thread), "pthread_setspecific");
}

void APS5_VABI DestructCurrentThread_nid_no_patch(void* data) {
    auto& thread = *static_cast<Thread*>(data);
    if (HasFlag(thread, ThreadIsDestroyedOnce)) {
        MarkUnregisteredFromAllThreads(thread);
        LeaveThreadGroups(thread);
        DerefThread(thread);
        return;
    }
    SetFlag(thread, ThreadIsDestroyedOnce);
    SetCurrentThread(thread);
    ReleaseClientData(thread);
}

PthreadKey CurrentThreadKey() {
    static const PthreadKey key = [] {
        PthreadKey created{};
        Check(pthread_key_create_nid_postfix(&created, reinterpret_cast<pthread_key_destructor_func_t>(DestructCurrentThread_nid_no_patch)), "pthread_key_create");
        return created;
    }();
    return key;
}

Thread* AllocateThread() {
    static std::atomic<std::uint32_t> lastUid{0};
    return NKWebKit::WithProgramLayout<Thread610, Thread613, Thread616>([]<typename Layout>(std::type_identity<Layout>) {
        auto* programThread = new (_ZN3WTF10fastMallocEm(sizeof(Layout))) Layout{};
        programThread->thread.refCount = 1;
        if constexpr (requires { programThread->uid; }) programThread->uid = ++lastUid;
        return &programThread->thread;
    });
}

void InitializeInThread(Thread& thread) {
    if (!thread.stack.m_origin) thread.stack = _ZN3WTF11StackBounds32currentThreadStackBoundsInternalEv();
    WithProgramThread(thread, [&](auto& programThread) {
        programThread.state.savedLastStackTop = thread.stack.m_origin;
        programThread.state.currentAtomStringTable = &programThread.state.defaultAtomStringTable;
    });
}

void* APS5_VABI RunThread_nid_no_patch(void* argument) {
    std::function<void()> entryPoint;
    {
        const std::unique_ptr<std::shared_ptr<NewThreadContext>> context(static_cast<std::shared_ptr<NewThreadContext>*>(argument));
        const std::lock_guard locker((*context)->mutex);
        pthread_set_name_np_nid_postfix(pthread_self_nid_postfix(), (*context)->name.c_str());
        entryPoint = std::move((*context)->entryPoint);
        InitializeInThread(*(*context)->thread);
        SetCurrentThread(*(*context)->thread);
    }
    entryPoint();
    return nullptr;
}

void DestroyThread(Thread& thread) {
    ReleaseClientData(thread);
    thread.threadGroupMap.Destroy();
}

int PriorityChange(Thread& thread, int delta) {
    int policy = 0;
    KernelSchedParam param{};
    if (const int error = pthread_getschedparam_nid_postfix(thread.handle, &policy, &param)) return error;
    param.sched_priority += delta;
    return pthread_setschedparam_nid_postfix(thread.handle, policy, &param);
}

class ThreadAttributes {
public:
    ThreadAttributes() { Check(pthread_attr_init_nid_postfix(&attributes), "pthread_attr_init"); }
    ThreadAttributes(const ThreadAttributes&) = delete;
    ThreadAttributes& operator=(const ThreadAttributes&) = delete;
    ~ThreadAttributes() { pthread_attr_destroy_nid_postfix(&attributes); }

    PthreadAttr* Get() { return &attributes; }

private:
    PthreadAttr attributes{};
};

struct ThreadDeref {
    void operator()(Thread* thread) const { DerefThread(*thread); }
};

}  // namespace

ThreadGroupReference::~ThreadGroupReference() {
    if (control) _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(control);
}

Thread* CurrentThreadMayBeNull() {
    return static_cast<Thread*>(pthread_getspecific_nid_postfix(CurrentThreadKey()));
}

Thread& CurrentThread() {
    if (Thread* thread = CurrentThreadMayBeNull()) return *thread;
    return *_ZN3WTF6Thread20initializeCurrentTLSEv();
}

Thread& CreateThread(const char* name, std::function<void()> entryPoint, ThreadType type) {
    std::unique_ptr<Thread, ThreadDeref> thread(AllocateThread());
    auto context = std::make_shared<NewThreadContext>();
    if (name) context->name = name;
    context->entryPoint = std::move(entryPoint);
    context->thread = thread.get();
    auto argument = std::make_unique<std::shared_ptr<NewThreadContext>>(context);
    ThreadAttributes attributes;
    Check(pthread_attr_setstacksize_nid_postfix(attributes.Get(), type == ThreadType::JavaScript ? JavaScriptStackSize : DefaultStackSize), "pthread_attr_setstacksize");
    {
        const std::lock_guard locker(context->mutex);
        Pthread handle{};
        Check(pthread_create_nid_postfix(&handle, attributes.Get(), RunThread_nid_no_patch, argument.get()), "pthread_create");
        argument.release();
        RefThread(*thread);
        const WordLockHolder threadLocker(thread->mutex);
        thread->handle = handle;
    }
    return *thread.release();
}

void RefThread(Thread& thread) {
    AddReference(thread);
}

void DerefThread(Thread& thread) {
    if (!DropReference(thread)) return;
    DestroyThread(thread);
    _ZN3WTF8fastFreeEPv(&thread);
}

void DetachThread(Thread& thread) {
    const WordLockHolder locker(thread.mutex);
    pthread_detach_nid_postfix(thread.handle);
    if (!HasFlag(thread, ThreadDidExit)) thread.joinableState = JoinableState::Detached;
}

ThreadGroupAddResult AddToThreadGroup(Thread& thread, ThreadGroup& group) {
    const WordLockHolder locker(thread.mutex);
    if (HasFlag(thread, ThreadIsShuttingDown)) return ThreadGroupAddResult::NotAdded;
    if (!AddMember(group, thread)) return ThreadGroupAddResult::AlreadyAdded;
    ThreadGroupReference& reference = *thread.threadGroupMap.Add(&group).entry;
    reference.group = group.weakSelf;
    reference.control = group.weakControl;
    std::atomic_ref(reference.control->weakOwners).fetch_add(1);
    return ThreadGroupAddResult::NewlyAdded;
}

void RemoveFromThreadGroup(Thread& thread, ThreadGroup& group) {
    const WordLockHolder locker(thread.mutex);
    if (HasFlag(thread, ThreadIsShuttingDown)) return;
    if (ThreadGroupReference* entry = thread.threadGroupMap.Find(&group)) thread.threadGroupMap.Remove(entry);
}

}  // namespace NKWebKit::WtfAbi

using namespace NKWebKit::WtfAbi;

static Thread& Checked(Thread* thread, const char* function) {
    if (!thread) GuestFault_nid_no_patch(function);
    return *thread;
}

extern "C" {

void APS5_VABI _ZN3WTF6ThreadD1Ev(Thread* self) {
    DestroyThread(Checked(self, __func__));
}

void APS5_VABI _ZN3WTF6ThreadD2Ev(Thread* self) {
    DestroyThread(Checked(self, __func__));
}

Thread* APS5_VABI _ZN3WTF6Thread20initializeCurrentTLSEv() {
    Thread& thread = *AllocateThread();
    thread.handle = pthread_self_nid_postfix();
    InitializeInThread(thread);
    SetCurrentThread(thread);
    return &thread;
}

unsigned APS5_VABI _ZN3WTF6Thread20numberOfThreadGroupsEv(Thread* self) {
    Thread& thread = Checked(self, __func__);
    const WordLockHolder locker(thread.mutex);
    return thread.threadGroupMap.KeyCount();
}

void APS5_VABI _ZN3WTF6Thread14changePriorityEi(Thread* self, int delta) {
    Thread& thread = Checked(self, __func__);
    const WordLockHolder locker(thread.mutex);
    PriorityChange(thread, delta);
}

int APS5_VABI _ZN3WTF6Thread17waitForCompletionEv(Thread* self) {
    Thread& thread = Checked(self, __func__);
    Pthread handle;
    {
        const WordLockHolder locker(thread.mutex);
        handle = thread.handle;
    }
    const int joinResult = pthread_join_nid_postfix(handle, nullptr);
    const WordLockHolder locker(thread.mutex);
    if (!HasFlag(thread, ThreadDidExit)) thread.joinableState = JoinableState::Joined;
    return joinResult;
}

void APS5_VABI _ZN3WTF6Thread6detachEv(Thread* self) {
    DetachThread(Checked(self, __func__));
}

bool APS5_VABI _ZN3WTF6Thread6signalEi(Thread* self, int signalNumber) {
    Thread& thread = Checked(self, __func__);
    const WordLockHolder locker(thread.mutex);
    if (HasFlag(thread, ThreadDidExit)) return false;
    return pthread_kill_nid_postfix(thread.handle, signalNumber) == 0;
}

void APS5_VABI _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(const Thread* self, NKWebKit::WtfDumpAbi::PrintStream* out) {
    if (!out) GuestFault_nid_no_patch(__func__);
    NKWebKit::WtfDumpAbi::Print(*out, "Thread:", static_cast<const void*>(self));
}

bool APS5_VABI _ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(Thread* thread) {
    return thread == &CurrentThread();
}

}
