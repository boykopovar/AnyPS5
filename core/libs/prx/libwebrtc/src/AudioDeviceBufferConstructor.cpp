/* Derived from modules/audio_device/audio_device_buffer.cc, modules/audio_device/audio_device_buffer.h, api/task_queue/task_queue_factory.h, api/task_queue/task_queue_base.h, rtc_base/synchronization/mutex_pthread.h, rtc_base/buffer.h and rtc_base/timestamp_aligner.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2012 The WebRTC project authors. All Rights Reserved.
 *  Copyright 2019 The WebRTC Project Authors. All rights reserved.
 *  Copyright 2020 The WebRTC Project Authors. All rights reserved.
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
 *  Copyright (c) 2016 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 * Copyright (c) 2011, The WebRTC project authors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *
 *   * Neither the name of Google nor the names of its contributors may
 *     be used to endorse or promote products derived from this software
 *     without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

constexpr char TimerQueueName[] = "AudioDeviceBufferTimer";
constexpr std::int32_t PriorityNormal = 0;
constexpr std::size_t CreateTaskQueueSlot = 2;
constexpr std::size_t DeleteSlot = 0;

constexpr const char* ConstructorMessage = "AudioDeviceBuffer constructor requires a writable object";
constexpr const char* FactoryMessage = "AudioDeviceBuffer constructor requires a TaskQueueFactory with CreateTaskQueue";
constexpr const char* CreatedQueueMessage = "AudioDeviceBuffer constructor requires CreateTaskQueue to return a task queue";
constexpr const char* DestructorMessage = "AudioDeviceBuffer destructor requires a writable object";
constexpr const char* QueueMessage = "AudioDeviceBuffer destructor requires a task queue with Delete";

using CreateTaskQueueFunction = void*(APS5_VABI*)(WebRtcTaskQueueBase** result, const WebRtcTaskQueueFactory* factory,
                                                 const char* name, std::size_t nameSize, std::int32_t priority);
using DeleteFunction = void(APS5_VABI*)(WebRtcTaskQueueBase* queue);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

void Check(int result, const char* call) {
    if (result != 0)
        throw std::runtime_error(std::string("AudioDeviceBuffer: ") + call + " failed with " + std::to_string(result));
}

void* Slot(const void* object, std::size_t slot, const char* message) {
    ErrnoGuard guard;
    const void* const* vtable = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtable, object, sizeof(vtable)) || !vtable)
        throw std::invalid_argument(message);
    void* function = nullptr;
    if (!GuestCopyIn_nid_no_patch(&function, vtable + slot, sizeof(function)) || !function)
        throw std::invalid_argument(message);
    return function;
}

bool Writable(WebRtcAudioDeviceBuffer* buffer) {
    GuestArena::HostWrite write(buffer, sizeof(*buffer));
    return write.Open() && GuestWritable_nid_no_patch(buffer, sizeof(*buffer));
}

WebRtcAudioDeviceBuffer* NonNull(WebRtcAudioDeviceBuffer* buffer, const char* message) {
    if (!buffer)
        throw std::invalid_argument(message);
    return buffer;
}

class HostAccess {
public:
    HostAccess(WebRtcAudioDeviceBuffer* buffer, const char* message) : kept{errno}, guard(NonNull(buffer, message), sizeof(*buffer)) {
        const bool writable = guard.Open() && GuestWritable_nid_no_patch(buffer, sizeof(*buffer));
        errno = kept.savedErrno;
        if (!writable)
            throw std::invalid_argument(message);
    }
    ~HostAccess() { kept.savedErrno = errno; }
    HostAccess(const HostAccess&) = delete;
    HostAccess& operator=(const HostAccess&) = delete;

private:
    ErrnoGuard kept;
    GuestArena::HostWrite guard;
};

bool CopyOutConstructed(WebRtcAudioDeviceBuffer* buffer, const WebRtcAudioDeviceBuffer& staged) {
    constexpr std::size_t gapBegin = offsetof(WebRtcAudioDeviceBuffer, recStartTime);
    constexpr std::size_t gapEnd = gapBegin + sizeof(staged.recStartTime);
    const auto* source = reinterpret_cast<const unsigned char*>(&staged);
    auto* destination = reinterpret_cast<unsigned char*>(buffer);
    ErrnoGuard guard;
    return Writable(buffer) && GuestCopyOut_nid_no_patch(destination, source, gapBegin) &&
           GuestCopyOut_nid_no_patch(destination + gapEnd, source + gapEnd, sizeof(staged) - gapEnd);
}

void APS5_VABI DestroyAudioDeviceBuffer_nid_no_patch(WebRtcAudioDeviceBuffer* buffer) {
    const HostAccess access(buffer, DestructorMessage);
    WebRtcAudioDeviceBuffer local{};
    {
        ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local)))
            throw std::invalid_argument(DestructorMessage);
    }
    if (!local.taskQueue)
        throw std::invalid_argument(QueueMessage);
    const auto deleteQueue = reinterpret_cast<DeleteFunction>(Slot(local.taskQueue, DeleteSlot, QueueMessage));
    deleteQueue(local.taskQueue);
    WebRtcTaskQueueBase* const released = nullptr;
    {
        ErrnoGuard guard;
        if (!GuestCopyOut_nid_no_patch(reinterpret_cast<unsigned char*>(buffer) + offsetof(WebRtcAudioDeviceBuffer, taskQueue), &released, sizeof(released)))
            throw std::invalid_argument(DestructorMessage);
        if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local)))
            throw std::invalid_argument(DestructorMessage);
    }
    if (local.recBuffer.data)
        _ZdaPv_nid_postfix(local.recBuffer.data);
    if (local.playBuffer.data)
        _ZdaPv_nid_postfix(local.playBuffer.data);
    pthread_mutex_destroy_nid_postfix(reinterpret_cast<PthreadMutex*>(reinterpret_cast<unsigned char*>(buffer) + offsetof(WebRtcAudioDeviceBuffer, lock)));
}

void APS5_VABI DeleteAudioDeviceBuffer_nid_no_patch(WebRtcAudioDeviceBuffer* buffer) {
    DestroyAudioDeviceBuffer_nid_no_patch(buffer);
    _ZdlPv_nid_postfix(buffer);
}

std::int32_t APS5_VABI SetRecordedBuffer_nid_no_patch(WebRtcAudioDeviceBuffer*, const void*, std::size_t) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::SetRecordedBuffer(const void*, size_t): recording through AudioTransport");
}

std::int32_t APS5_VABI SetRecordedBufferWithTimestamp_nid_no_patch(WebRtcAudioDeviceBuffer*, const void*, std::size_t, WebRtcOptionalInt64) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::SetRecordedBuffer(const void*, size_t, std::optional<int64_t>): recording through AudioTransport");
}

void APS5_VABI SetVqeData_nid_no_patch(WebRtcAudioDeviceBuffer*, std::int32_t, std::int32_t) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::SetVQEData(int, int): delays for AudioTransport");
}

std::int32_t APS5_VABI DeliverRecordedData_nid_no_patch(WebRtcAudioDeviceBuffer*) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::DeliverRecordedData(): AudioTransport::RecordedDataIsAvailable");
}

std::int32_t APS5_VABI RequestPlayoutData_nid_no_patch(WebRtcAudioDeviceBuffer*, std::size_t) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::RequestPlayoutData(size_t): AudioTransport::NeedMorePlayData");
}

std::int32_t APS5_VABI GetPlayoutData_nid_no_patch(WebRtcAudioDeviceBuffer*, void*) {
    NotImplemented_nid_no_patch("webrtc::AudioDeviceBuffer::GetPlayoutData(void*): playout buffer copy");
}

void* const Vtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&DestroyAudioDeviceBuffer_nid_no_patch),
    reinterpret_cast<void*>(&DeleteAudioDeviceBuffer_nid_no_patch),
    reinterpret_cast<void*>(&SetRecordedBuffer_nid_no_patch),
    reinterpret_cast<void*>(&SetRecordedBufferWithTimestamp_nid_no_patch),
    reinterpret_cast<void*>(&SetVqeData_nid_no_patch),
    reinterpret_cast<void*>(&DeliverRecordedData_nid_no_patch),
    reinterpret_cast<void*>(&RequestPlayoutData_nid_no_patch),
    reinterpret_cast<void*>(&GetPlayoutData_nid_no_patch),
};

}

extern "C" {

void APS5_VABI _ZN6webrtc17AudioDeviceBufferC1EPNS_16TaskQueueFactoryEb_nid_postfix(WebRtcAudioDeviceBuffer* buffer, const WebRtcTaskQueueFactory* factory, bool) {
    const HostAccess access(buffer, ConstructorMessage);
    if (!factory)
        throw std::invalid_argument(FactoryMessage);
    const auto createTaskQueue = reinterpret_cast<CreateTaskQueueFunction>(Slot(factory, CreateTaskQueueSlot, FactoryMessage));
    WebRtcAudioDeviceBuffer staged;
    std::memset(&staged, 0, sizeof(staged));
    staged.vtable = Vtable + 2;
    PthreadMutexattr attribute = nullptr;
    Check(pthread_mutexattr_init_nid_postfix(&attribute), "pthread_mutexattr_init");
    int initialized = 0;
    try {
        initialized = pthread_mutex_init_nid_postfix(&staged.lock, &attribute);
    } catch (...) {
        pthread_mutexattr_destroy_nid_postfix(&attribute);
        throw;
    }
    const int destroyed = pthread_mutexattr_destroy_nid_postfix(&attribute);
    Check(initialized, "pthread_mutex_init");
    if (destroyed != 0) {
        pthread_mutex_destroy_nid_postfix(&staged.lock);
        Check(destroyed, "pthread_mutexattr_destroy");
    }
    try {
        createTaskQueue(&staged.taskQueue, factory, TimerQueueName, sizeof(TimerQueueName) - 1, PriorityNormal);
    } catch (...) {
        pthread_mutex_destroy_nid_postfix(&staged.lock);
        throw;
    }
    if (!staged.taskQueue) {
        pthread_mutex_destroy_nid_postfix(&staged.lock);
        throw std::invalid_argument(CreatedQueueMessage);
    }
    staged.onlySilenceRecorded = true;
    staged.timestampAligner.prevTranslatedTimeUs = std::numeric_limits<std::int64_t>::min();
    if (!CopyOutConstructed(buffer, staged)) {
        pthread_mutex_destroy_nid_postfix(&staged.lock);
        reinterpret_cast<DeleteFunction>(Slot(staged.taskQueue, DeleteSlot, QueueMessage))(staged.taskQueue);
        throw std::invalid_argument(ConstructorMessage);
    }
}

}
