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

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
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

constexpr std::size_t TransportRecordedSlot = 1;
constexpr std::size_t TransportNeedMorePlayDataSlot = 2;
constexpr std::int64_t NanosecondsPerMicrosecond = 1000;
constexpr std::int64_t MinimumFrameIntervalUs = 1000;
constexpr std::int32_t MaximumAbsSample = 32767;

using TransportRecordedFunction = std::int32_t(APS5_VABI*)(WebRtcAudioTransport*, const void*, std::size_t, std::size_t, std::size_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t, bool, std::uint32_t*, WebRtcOptionalInt64);
using TransportNeedMorePlayDataFunction = std::int32_t(APS5_VABI*)(WebRtcAudioTransport*, std::size_t, std::size_t, std::size_t, std::uint32_t, void*, std::size_t*, std::int64_t*, std::int64_t*);

bool CopyObject(WebRtcAudioDeviceBuffer& local, WebRtcAudioDeviceBuffer* buffer) {
    ErrnoGuard guard;
    const auto* const base = reinterpret_cast<const unsigned char*>(buffer);
    constexpr std::size_t RatesBegin = offsetof(WebRtcAudioDeviceBuffer, recordingSampleRate);
    constexpr std::size_t RatesEnd = offsetof(WebRtcAudioDeviceBuffer, playing);
    if (!GuestCopyIn_nid_no_patch(&local, base, RatesBegin))
        return false;
    if (!GuestCopyIn_nid_no_patch(reinterpret_cast<unsigned char*>(&local) + RatesEnd, base + RatesEnd, sizeof(local) - RatesEnd))
        return false;
    local.recordingSampleRate = std::atomic_ref<std::uint32_t>(buffer->recordingSampleRate).load();
    local.playoutSampleRate = std::atomic_ref<std::uint32_t>(buffer->playoutSampleRate).load();
    local.recordingChannels = std::atomic_ref<std::uint64_t>(buffer->recordingChannels).load();
    local.playoutChannels = std::atomic_ref<std::uint64_t>(buffer->playoutChannels).load();
    return true;
}

template<typename TField> bool CopyField(TField& field, const WebRtcAudioDeviceBuffer* buffer, const std::size_t offset) {
    ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(&field, reinterpret_cast<const unsigned char*>(buffer) + offset, sizeof(field));
}

template<typename TField> bool StoreField(WebRtcAudioDeviceBuffer* buffer, const std::size_t offset, const TField& field) {
    ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(reinterpret_cast<unsigned char*>(buffer) + offset, &field, sizeof(field));
}

bool FitsSamples(const std::uint64_t count) {
    return count <= std::numeric_limits<std::size_t>::max() / sizeof(std::int16_t);
}

std::size_t SampleBytes(const std::uint64_t count) {
    return static_cast<std::size_t>(count) * sizeof(std::int16_t);
}

bool PrepareSamples(WebRtcAudioDeviceBufferSamples& samples, const std::uint64_t count, bool& grew) {
    if (samples.size > samples.capacity || (samples.capacity != 0 && !samples.data) || (samples.size != 0 && !samples.data))
        return false;
    if (!FitsSamples(count))
        return false;
    grew = count > samples.capacity;
    if (grew) {
        const std::uint64_t headroom = samples.capacity + samples.capacity / 2;
        std::uint64_t target = headroom > samples.capacity && headroom > count ? headroom : count;
        if (!FitsSamples(target))
            target = count;
        std::int16_t* grown = nullptr;
        try {
            grown = static_cast<std::int16_t*>(_Znam_nid_postfix(SampleBytes(target)));
        } catch (...) {
            return false;
        }
        if (!grown)
            return false;
        if (samples.size != 0)
            std::memcpy(grown, samples.data, SampleBytes(samples.size));
        samples.data = grown;
        samples.capacity = target;
    }
    if (count > samples.size)
        std::memset(samples.data + samples.size, 0, SampleBytes(count - samples.size));
    samples.size = count;
    return true;
}

bool ConsistentSamples(const WebRtcAudioDeviceBufferSamples& samples) {
    return samples.size <= samples.capacity && (samples.capacity == 0 || samples.data != nullptr) && (samples.size == 0 || samples.data != nullptr);
}

constexpr std::size_t SamplesDataOffset = offsetof(WebRtcAudioDeviceBufferSamples, data);
constexpr std::size_t SamplesCapacityOffset = offsetof(WebRtcAudioDeviceBufferSamples, capacity);
constexpr std::size_t SamplesSizeOffset = offsetof(WebRtcAudioDeviceBufferSamples, size);

class PendingSamples {
public:
    explicit PendingSamples(std::int16_t* data) : data(data) {}
    ~PendingSamples() {
        if (data)
            _ZdaPv_nid_postfix(data);
    }
    void Release() { data = nullptr; }
    PendingSamples(const PendingSamples&) = delete;
    PendingSamples& operator=(const PendingSamples&) = delete;

private:
    std::int16_t* data;
};

std::int16_t MaxAbsValue(const std::int16_t* samples, const std::size_t count) {
    int maximum = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const int absolute = samples[index] < 0 ? -static_cast<int>(samples[index]) : static_cast<int>(samples[index]);
        if (absolute > maximum)
            maximum = absolute;
    }
    return static_cast<std::int16_t>(std::min(maximum, MaximumAbsSample));
}

std::int64_t CheckedAdd(const std::int64_t left, const std::int64_t right) {
    if ((right > 0 && left > std::numeric_limits<std::int64_t>::max() - right) || (right < 0 && left < std::numeric_limits<std::int64_t>::min() - right))
        throw std::invalid_argument("AudioDeviceBuffer timestamp arithmetic overflow");
    return left + right;
}

std::int64_t CheckedSub(const std::int64_t left, const std::int64_t right) {
    if ((right < 0 && left > std::numeric_limits<std::int64_t>::max() + right) || (right > 0 && left < std::numeric_limits<std::int64_t>::min() + right))
        throw std::invalid_argument("AudioDeviceBuffer timestamp arithmetic overflow");
    return left - right;
}

std::int64_t UpdateOffset(WebRtcTimestampAligner& aligner, const std::int64_t capturerTimeUs, const std::int64_t systemTimeUs) {
    constexpr std::int64_t ResetThresholdUs = 300000;
    constexpr std::int32_t WindowSize = 100;
    const std::int64_t difference = CheckedSub(systemTimeUs, capturerTimeUs);
    const std::int64_t error = CheckedSub(difference, aligner.offsetUs);
    if (error < -ResetThresholdUs || error > ResetThresholdUs) {
        aligner.framesSeen = 0;
        aligner.clipBiasUs = 0;
    }
    if (aligner.framesSeen < WindowSize)
        ++aligner.framesSeen;
    if (aligner.framesSeen <= 0)
        GuestFault_nid_no_patch("SetRecordedBuffer");
    aligner.offsetUs = CheckedAdd(aligner.offsetUs, error / aligner.framesSeen);
    return aligner.offsetUs;
}

std::int64_t ClipTimestamp(WebRtcTimestampAligner& aligner, const std::int64_t filteredTimeUs, const std::int64_t systemTimeUs) {
    std::int64_t timeUs = CheckedSub(filteredTimeUs, aligner.clipBiasUs);
    if (timeUs > systemTimeUs) {
        aligner.clipBiasUs = CheckedAdd(aligner.clipBiasUs, CheckedSub(timeUs, systemTimeUs));
        timeUs = systemTimeUs;
    } else if (timeUs < CheckedAdd(aligner.prevTranslatedTimeUs, MinimumFrameIntervalUs)) {
        timeUs = CheckedAdd(aligner.prevTranslatedTimeUs, MinimumFrameIntervalUs);
        if (timeUs > systemTimeUs)
            timeUs = systemTimeUs;
    }
    aligner.prevTranslatedTimeUs = timeUs;
    return timeUs;
}

std::int64_t TranslateTimestamp(WebRtcTimestampAligner& aligner, const std::int64_t capturerTimeUs, const std::int64_t systemTimeUs) {
    const std::int64_t translated = ClipTimestamp(aligner, CheckedAdd(capturerTimeUs, UpdateOffset(aligner, capturerTimeUs, systemTimeUs)), systemTimeUs);
    aligner.prevTimeOffsetUs = CheckedSub(translated, capturerTimeUs);
    return translated;
}

class GuestLock {
public:
    GuestLock(WebRtcAudioDeviceBuffer* buffer, const char* message)
        : mutex(reinterpret_cast<PthreadMutex*>(reinterpret_cast<unsigned char*>(buffer) + offsetof(WebRtcAudioDeviceBuffer, lock))) {
        if (pthread_mutex_lock_nid_postfix(mutex) != 0)
            throw std::invalid_argument(message);
    }
    ~GuestLock() { pthread_mutex_unlock_nid_postfix(mutex); }
    GuestLock(const GuestLock&) = delete;
    GuestLock& operator=(const GuestLock&) = delete;

private:
    PthreadMutex* mutex;
};

void UpdateStats(WebRtcAudioDeviceBuffer* buffer, const bool recording, const std::int16_t maxAbs, const std::uint64_t frames, const char* message) {
    const GuestLock lock(buffer, message);
    WebRtcAudioDeviceBufferStats stats{};
    if (!CopyField(stats, buffer, offsetof(WebRtcAudioDeviceBuffer, stats)))
        throw std::invalid_argument(message);
    if (recording) {
        ++stats.recCallbacks;
        stats.recSamples += frames;
        if (maxAbs > stats.maxRecLevel)
            stats.maxRecLevel = maxAbs;
    } else {
        ++stats.playCallbacks;
        stats.playSamples += frames;
        if (maxAbs > stats.maxPlayLevel)
            stats.maxPlayLevel = maxAbs;
    }
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, stats), stats))
        throw std::invalid_argument(message);
}

std::int32_t APS5_VABI SetRecordedBufferWithTimestamp_nid_no_patch(WebRtcAudioDeviceBuffer* buffer, const void* audioSamples, std::size_t samplesPerChannel, WebRtcOptionalInt64 captureTimestampNs) {
    constexpr const char* Message = "AudioDeviceBuffer::SetRecordedBuffer requires a writable object and a readable audio buffer";
    const HostAccess access(buffer, Message);
    WebRtcAudioDeviceBuffer local{};
    if (!CopyObject(local, buffer))
        throw std::invalid_argument(Message);
    const std::uint64_t channels = local.recordingChannels;
    if (channels != 0 && samplesPerChannel > std::numeric_limits<std::uint64_t>::max() / channels)
        throw std::invalid_argument(Message);
    const std::uint64_t count = channels * samplesPerChannel;
    if (count != 0 && !audioSamples)
        throw std::invalid_argument(Message);
    WebRtcOptionalInt64 capture = local.captureTimestampNs;
    WebRtcOptionalInt64 estimation = local.alignOffsyncEstimationTime;
    WebRtcTimestampAligner aligner = local.timestampAligner;
    if (captureTimestampNs.engaged) {
        const std::int64_t systemTimeUs = _ZN3rtc10TimeMicrosEv_nid_postfix();
        const std::int64_t capturerTimeUs = captureTimestampNs.value / NanosecondsPerMicrosecond;
        std::int64_t translated = 0;
        if (!estimation.engaged || CheckedSub(systemTimeUs, MinimumFrameIntervalUs) > estimation.value) {
            estimation = WebRtcOptionalInt64{systemTimeUs, true};
            translated = TranslateTimestamp(aligner, capturerTimeUs, systemTimeUs);
        } else {
            translated = CheckedAdd(capturerTimeUs, aligner.prevTimeOffsetUs);
        }
        if (translated > std::numeric_limits<std::int64_t>::max() / NanosecondsPerMicrosecond || translated < std::numeric_limits<std::int64_t>::min() / NanosecondsPerMicrosecond)
            throw std::invalid_argument(Message);
        capture = WebRtcOptionalInt64{translated * NanosecondsPerMicrosecond, true};
    }
    WebRtcAudioDeviceBufferSamples recorded = local.recBuffer;
    const std::int16_t* const previous = recorded.data;
    bool grew = false;
    if (!PrepareSamples(recorded, count, grew))
        throw std::invalid_argument(Message);
    PendingSamples pending(grew ? recorded.data : nullptr);
    if (count != 0) {
        const std::size_t bytes = SampleBytes(count);
        bool copied = false;
        {
            ErrnoGuard guard;
            const GuestArena::HostWrite write(recorded.data, bytes);
            copied = write.Open() && GuestCopyIn_nid_no_patch(recorded.data, audioSamples, bytes);
        }
        if (!copied)
            throw std::invalid_argument(Message);
    }
    std::int32_t recStatCount = local.recStatCount;
    std::int16_t maxAbs = 0;
    bool onlySilence = local.onlySilenceRecorded;
    if (++recStatCount >= 50) {
        maxAbs = MaxAbsValue(recorded.data, static_cast<std::size_t>(recorded.size));
        recStatCount = 0;
        if (maxAbs > 0)
            onlySilence = false;
    }
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, recBuffer) + SamplesDataOffset, recorded.data))
        throw std::invalid_argument(Message);
    pending.Release();
    if (grew && previous)
        _ZdaPv_nid_postfix(const_cast<std::int16_t*>(previous));
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, recBuffer) + SamplesCapacityOffset, recorded.capacity) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, recBuffer) + SamplesSizeOffset, recorded.size))
        throw std::invalid_argument(Message);
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, recStatCount), static_cast<std::int16_t>(recStatCount)) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, onlySilenceRecorded), onlySilence) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, captureTimestampNs), capture) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, timestampAligner), aligner) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, alignOffsyncEstimationTime), estimation))
        throw std::invalid_argument(Message);
    UpdateStats(buffer, true, maxAbs, samplesPerChannel, Message);
    return 0;
}

std::int32_t APS5_VABI SetRecordedBuffer_nid_no_patch(WebRtcAudioDeviceBuffer* buffer, const void* audioSamples, std::size_t samplesPerChannel) {
    return SetRecordedBufferWithTimestamp_nid_no_patch(buffer, audioSamples, samplesPerChannel, WebRtcOptionalInt64{0, false});
}

void APS5_VABI SetVqeData_nid_no_patch(WebRtcAudioDeviceBuffer* buffer, std::int32_t playDelayMs, std::int32_t recDelayMs) {
    constexpr const char* Message = "AudioDeviceBuffer::SetVQEData requires a writable object";
    const HostAccess access(buffer, Message);
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, playDelayMs), playDelayMs) ||
        !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, recDelayMs), recDelayMs))
        throw std::invalid_argument(Message);
}

std::int32_t APS5_VABI DeliverRecordedData_nid_no_patch(WebRtcAudioDeviceBuffer* buffer) {
    constexpr const char* Message = "AudioDeviceBuffer::DeliverRecordedData requires a readable object with recording channels";
    if (!buffer)
        throw std::invalid_argument(Message);
    WebRtcAudioDeviceBuffer local{};
    if (!CopyObject(local, buffer))
        throw std::invalid_argument(Message);
    if (!local.audioTransportCallback)
        return 0;
    if (local.recordingChannels == 0)
        GuestFault_nid_no_patch("DeliverRecordedData");
    if (!ConsistentSamples(local.recBuffer))
        throw std::invalid_argument(Message);
    const auto recorded = reinterpret_cast<TransportRecordedFunction>(Slot(local.audioTransportCallback, TransportRecordedSlot, Message));
    std::uint32_t newMicLevel = 0;
    const std::uint32_t totalDelay = static_cast<std::uint32_t>(static_cast<std::int64_t>(local.playDelayMs) + static_cast<std::int64_t>(local.recDelayMs));
    recorded(local.audioTransportCallback, local.recBuffer.data, static_cast<std::size_t>(local.recBuffer.size / local.recordingChannels),
             static_cast<std::size_t>(local.recordingChannels * sizeof(std::int16_t)), static_cast<std::size_t>(local.recordingChannels),
             local.recordingSampleRate, totalDelay, 0, 0, local.typingStatus, &newMicLevel, local.captureTimestampNs);
    return 0;
}

std::int32_t APS5_VABI RequestPlayoutData_nid_no_patch(WebRtcAudioDeviceBuffer* buffer, std::size_t samplesPerChannel) {
    constexpr const char* Message = "AudioDeviceBuffer::RequestPlayoutData requires a writable object with playout channels";
    const HostAccess access(buffer, Message);
    WebRtcAudioDeviceBuffer local{};
    if (!CopyObject(local, buffer))
        throw std::invalid_argument(Message);
    const std::uint64_t channels = local.playoutChannels;
    if (channels != 0 && samplesPerChannel > std::numeric_limits<std::uint64_t>::max() / channels)
        throw std::invalid_argument(Message);
    const std::uint64_t count = channels * samplesPerChannel;
    WebRtcAudioDeviceBufferSamples playout = local.playBuffer;
    const std::int16_t* const previous = playout.data;
    bool grew = false;
    if (playout.size != count) {
        if (!PrepareSamples(playout, count, grew))
            throw std::invalid_argument(Message);
        PendingSamples pending(grew ? playout.data : nullptr);
        if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, playBuffer) + SamplesDataOffset, playout.data))
            throw std::invalid_argument(Message);
        pending.Release();
        if (grew && previous)
            _ZdaPv_nid_postfix(const_cast<std::int16_t*>(previous));
        if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, playBuffer) + SamplesCapacityOffset, playout.capacity) ||
            !StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, playBuffer) + SamplesSizeOffset, playout.size))
            throw std::invalid_argument(Message);
    } else if (!ConsistentSamples(playout)) {
        throw std::invalid_argument(Message);
    }
    if (!local.audioTransportCallback)
        return 0;
    if (channels == 0)
        GuestFault_nid_no_patch("RequestPlayoutData");
    const auto needMore = reinterpret_cast<TransportNeedMorePlayDataFunction>(Slot(local.audioTransportCallback, TransportNeedMorePlayDataSlot, Message));
    std::size_t samplesOut = 0;
    std::int64_t elapsedTimeMs = -1;
    std::int64_t ntpTimeMs = -1;
    needMore(local.audioTransportCallback, samplesPerChannel, static_cast<std::size_t>(channels * sizeof(std::int16_t)), static_cast<std::size_t>(channels),
             local.playoutSampleRate, playout.data, &samplesOut, &elapsedTimeMs, &ntpTimeMs);
    const std::uint64_t frames = samplesOut / channels;
    std::int32_t playStatCount = local.playStatCount;
    std::int16_t maxAbs = 0;
    if (++playStatCount >= 50) {
        maxAbs = MaxAbsValue(playout.data, static_cast<std::size_t>(playout.size));
        playStatCount = 0;
    }
    if (!StoreField(buffer, offsetof(WebRtcAudioDeviceBuffer, playStatCount), static_cast<std::int16_t>(playStatCount)))
        throw std::invalid_argument(Message);
    UpdateStats(buffer, false, maxAbs, frames, Message);
    return static_cast<std::int32_t>(frames);
}

std::int32_t APS5_VABI GetPlayoutData_nid_no_patch(WebRtcAudioDeviceBuffer* buffer, void* audioBuffer) {
    constexpr const char* Message = "AudioDeviceBuffer::GetPlayoutData requires a readable object, playout channels and a writable buffer";
    if (!buffer)
        throw std::invalid_argument(Message);
    WebRtcAudioDeviceBuffer local{};
    if (!CopyObject(local, buffer))
        throw std::invalid_argument(Message);
    if (local.playoutChannels == 0)
        throw std::invalid_argument(Message);
    if (!ConsistentSamples(local.playBuffer))
        throw std::invalid_argument(Message);
    if (local.playBuffer.size != 0) {
        if (!audioBuffer)
            throw std::invalid_argument(Message);
        if (!FitsSamples(local.playBuffer.size))
            throw std::invalid_argument(Message);
        ErrnoGuard guard;
        if (!GuestCopyOut_nid_no_patch(audioBuffer, local.playBuffer.data, SampleBytes(local.playBuffer.size)))
            throw std::invalid_argument(Message);
    }
    return static_cast<std::int32_t>(local.playBuffer.size / local.playoutChannels);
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
