/* Derived from modules/audio_mixer/audio_mixer_impl.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/* Derived from modules/audio_mixer/default_output_rate_calculator.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2012 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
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
#include "prx/libwebrtc/include/ModuleStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t DroppedLastRef = 0;
constexpr std::int32_t OtherRefsRemained = 1;
constexpr std::int32_t DefaultFrequency = 48000;
constexpr std::array<std::int32_t, 4> NativeRates{8000, 16000, 32000, 48000};
constexpr std::size_t GetAudioFrameWithInfoSlot = 0;
constexpr std::size_t PreferredSampleRateSlot = 2;
constexpr std::size_t CalculateSlot = 0;
constexpr std::size_t DeleteCalculatorSlot = 2;
constexpr std::int32_t FrameNormal = 0;
constexpr std::int32_t FrameError = 2;
constexpr char SourceFile[] = "../../modules/audio_mixer/audio_mixer_impl.cc";
constexpr std::uint32_t FrameErrorLine = 137;

using GetAudioFrameWithInfoFunction = std::int32_t(APS5_VABI*)(WebRtcAudioMixerSource*, std::int32_t, WebRtcAudioFrame*);
using PreferredSampleRateFunction = std::int32_t(APS5_VABI*)(const WebRtcAudioMixerSource*);
using CalculateFunction = std::int32_t(APS5_VABI*)(WebRtcOutputRateCalculator*, const std::int32_t*, std::size_t);
using DeleteCalculatorFunction = void(APS5_VABI*)(WebRtcOutputRateCalculator*);

void Check(int result, const char* call) {
    if (result != 0)
        throw std::runtime_error(std::string("AudioMixerImpl: ") + call + " failed with " + std::to_string(result));
}

template<typename TFunction> TFunction SourceSlot(const WebRtcAudioMixerSource* source, std::size_t slot, const char* message) {
    const void* vtable = nullptr;
    const void* entry = nullptr;
    if (!GuestPtr<const void*>(source).CopyIn(vtable) || !vtable ||
        !GuestPtr<const void*>(static_cast<const void* const*>(vtable) + slot).CopyIn(entry) || !entry)
        throw std::invalid_argument(message);
    return reinterpret_cast<TFunction>(const_cast<void*>(entry));
}

template<typename TFunction> TFunction OwnSlot(const void* object, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(static_cast<const void* const*>(*static_cast<const void* const*>(object))[slot]));
}

class MixerLock {
public:
    explicit MixerLock(WebRtcAudioMixerImpl* mixer) : mutex(&mixer->mutex) {
        Check(pthread_mutex_lock_nid_postfix(mutex), "pthread_mutex_lock");
    }
    ~MixerLock() { pthread_mutex_unlock_nid_postfix(mutex); }
    MixerLock(const MixerLock&) = delete;
    MixerLock& operator=(const MixerLock&) = delete;

private:
    PthreadMutex* mutex;
};

template<typename T> void Reserve(T*& first, T*& last, T*& end, std::size_t needed) {
    const auto capacity = static_cast<std::size_t>(end - first);
    if (needed <= capacity)
        return;
    const std::size_t grown = std::max(needed, capacity + capacity / 2);
    const auto size = static_cast<std::size_t>(last - first);
    auto* storage = static_cast<T*>(WebRtcModuleStorage::Allocate(grown * sizeof(T)));
    if (size != 0)
        std::memcpy(storage, first, size * sizeof(T));
    WebRtcModuleStorage::Free(first, capacity * sizeof(T));
    first = storage;
    last = storage + size;
    end = storage + grown;
}

template<typename T> void Resize(T*& first, T*& last, T*& end, std::size_t size) {
    const auto current = static_cast<std::size_t>(last - first);
    Reserve(first, last, end, size);
    if (size > current)
        std::fill(first + current, first + size, T{});
    last = first + size;
}

template<typename T> void FreeStorage(T* first, T* end) {
    WebRtcModuleStorage::Free(first, static_cast<std::size_t>(end - first) * sizeof(T));
}

void DeleteSourceStatus(WebRtcAudioMixerSourceStatus* status) {
    ReleaseRtpPacketInfos(static_cast<WebRtcRtpPacketInfosData*>(status->audioFrame.packetInfos));
    _ZdlPv_nid_postfix(status);
}

void LogFrameError() {
    if (_ZN3rtc10LogMessage6IsNoopENS_15LoggingSeverityE_nid_postfix(WebRtcLsWarning))
        return;
    static constexpr WebRtcLogArgType Format[] = {
        WebRtcLogArgType::LogMetadata, WebRtcLogArgType::CharP, WebRtcLogArgType::CharP, WebRtcLogArgType::CharP, WebRtcLogArgType::End};
    const WebRtcLogMetadata metadata{SourceFile, FrameErrorLine << 3 | static_cast<std::uint32_t>(WebRtcLsWarning)};
    _ZN3rtc19webrtc_logging_impl3LogEPKNS0_10LogArgTypeEz_nid_postfix(
        Format, metadata, "GetAudioFromSources", ": ", "failed to GetAudioFrameWithInfo() from source");
}

std::int32_t APS5_VABI CalculateOutputRateFromRange_nid_no_patch(WebRtcOutputRateCalculator*, const std::int32_t* rates, std::size_t count) {
    if (count == 0)
        return DefaultFrequency;
    const std::int32_t maximum = *std::max_element(rates, rates + count);
    const auto rounded = std::lower_bound(NativeRates.begin(), NativeRates.end(), maximum);
    if (rounded == NativeRates.end())
        NotImplemented_nid_no_patch("DefaultOutputRateCalculator::CalculateOutputRateFromRange above 48000 Hz");
    return *rounded;
}

void APS5_VABI DestroyCalculator_nid_no_patch(WebRtcOutputRateCalculator*) {}

void APS5_VABI DeleteCalculator_nid_no_patch(WebRtcOutputRateCalculator* calculator) {
    _ZdlPv_nid_postfix(calculator);
}

void* const CalculatorVtable[] = {
    nullptr, nullptr,
    reinterpret_cast<void*>(&CalculateOutputRateFromRange_nid_no_patch),
    reinterpret_cast<void*>(&DestroyCalculator_nid_no_patch),
    reinterpret_cast<void*>(&DeleteCalculator_nid_no_patch),
};

WebRtcAudioMixerImpl* Mutable(const WebRtcAudioMixerImpl* mixer) {
    return const_cast<WebRtcAudioMixerImpl*>(mixer);
}

void APS5_VABI AddRef_nid_no_patch(const WebRtcAudioMixerImpl* mixer) {
    Mutable(mixer)->refCount.fetch_add(1, std::memory_order_relaxed);
}

void APS5_VABI Destroy_nid_no_patch(WebRtcAudioMixerImpl* mixer) {
    _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(&mixer->frameCombiner);
    WebRtcAudioMixerHelperContainers* helpers = mixer->helperContainers;
    FreeStorage(helpers->preferredRatesFirst, helpers->preferredRatesEnd);
    FreeStorage(helpers->audioToMixFirst, helpers->audioToMixEnd);
    _ZdlPv_nid_postfix(helpers);
    for (WebRtcAudioMixerSourceStatus** status = mixer->sourcesFirst; status != mixer->sourcesLast; ++status)
        DeleteSourceStatus(*status);
    FreeStorage(mixer->sourcesFirst, mixer->sourcesEnd);
    OwnSlot<DeleteCalculatorFunction>(mixer->outputRateCalculator, DeleteCalculatorSlot)(mixer->outputRateCalculator);
    pthread_mutex_destroy_nid_postfix(&mixer->mutex);
}

void APS5_VABI Delete_nid_no_patch(WebRtcAudioMixerImpl* mixer) {
    Destroy_nid_no_patch(mixer);
    _ZdlPv_nid_postfix(mixer);
}

std::int32_t APS5_VABI Release_nid_no_patch(const WebRtcAudioMixerImpl* mixer) {
    if (Mutable(mixer)->refCount.fetch_sub(1, std::memory_order_acq_rel) - 1 != 0)
        return OtherRefsRemained;
    Delete_nid_no_patch(Mutable(mixer));
    return DroppedLastRef;
}

bool APS5_VABI AddSource_nid_no_patch(WebRtcAudioMixerImpl* mixer, WebRtcAudioMixerSource* source) {
    const MixerLock lock(mixer);
    auto* status = static_cast<WebRtcAudioMixerSourceStatus*>(_Znwm_nid_postfix(sizeof(WebRtcAudioMixerSourceStatus)));
    status->audioSource = source;
    try {
        _ZN6webrtc10AudioFrameC1Ev_nid_postfix(&status->audioFrame);
    } catch (...) {
        _ZdlPv_nid_postfix(status);
        throw;
    }
    const auto size = static_cast<std::size_t>(mixer->sourcesLast - mixer->sourcesFirst) + 1;
    try {
        Reserve(mixer->sourcesFirst, mixer->sourcesLast, mixer->sourcesEnd, size);
        WebRtcAudioMixerHelperContainers* helpers = mixer->helperContainers;
        Resize(helpers->audioToMixFirst, helpers->audioToMixLast, helpers->audioToMixEnd, size);
        Resize(helpers->preferredRatesFirst, helpers->preferredRatesLast, helpers->preferredRatesEnd, size);
    } catch (...) {
        DeleteSourceStatus(status);
        throw;
    }
    *mixer->sourcesLast++ = status;
    mixer->maxSourceCountEver = std::max(mixer->maxSourceCountEver, size);
    return true;
}

void APS5_VABI RemoveSource_nid_no_patch(WebRtcAudioMixerImpl* mixer, WebRtcAudioMixerSource* source) {
    const MixerLock lock(mixer);
    WebRtcAudioMixerSourceStatus** found = std::find_if(mixer->sourcesFirst, mixer->sourcesLast,
        [source](const WebRtcAudioMixerSourceStatus* status) { return status->audioSource == source; });
    if (found == mixer->sourcesLast)
        NotImplemented_nid_no_patch("AudioMixerImpl::RemoveSource of a source the mixer does not hold");
    WebRtcAudioMixerSourceStatus* const removed = *found;
    std::move(found + 1, mixer->sourcesLast, found);
    --mixer->sourcesLast;
    DeleteSourceStatus(removed);
}

void APS5_VABI Mix_nid_no_patch(WebRtcAudioMixerImpl* mixer, std::size_t numberOfChannels, WebRtcAudioFrame* frame) {
    const MixerLock lock(mixer);
    WebRtcAudioMixerHelperContainers* helpers = mixer->helperContainers;
    const auto streams = static_cast<std::size_t>(mixer->sourcesLast - mixer->sourcesFirst);
    for (std::size_t i = 0; i < streams; ++i) {
        const WebRtcAudioMixerSource* source = mixer->sourcesFirst[i]->audioSource;
        helpers->preferredRatesFirst[i] =
            SourceSlot<PreferredSampleRateFunction>(source, PreferredSampleRateSlot, "AudioMixerImpl::Mix requires sources with PreferredSampleRate")(source);
    }
    const std::int32_t frequency = OwnSlot<CalculateFunction>(mixer->outputRateCalculator, CalculateSlot)(
        mixer->outputRateCalculator, helpers->preferredRatesFirst, streams);
    std::size_t mixed = 0;
    for (std::size_t i = 0; i < streams; ++i) {
        WebRtcAudioMixerSourceStatus* status = mixer->sourcesFirst[i];
        const std::int32_t info = SourceSlot<GetAudioFrameWithInfoFunction>(
            status->audioSource, GetAudioFrameWithInfoSlot, "AudioMixerImpl::Mix requires sources with GetAudioFrameWithInfo")(
            status->audioSource, frequency, &status->audioFrame);
        if (info == FrameError)
            LogFrameError();
        else if (info == FrameNormal)
            helpers->audioToMixFirst[mixed++] = &status->audioFrame;
    }
    _ZN6webrtc13FrameCombiner7CombineEN3rtc9ArrayViewIKPNS_10AudioFrameELln4711EEEmimS4__nid_postfix(
        &mixer->frameCombiner, {helpers->audioToMixFirst, mixed}, numberOfChannels, frequency, streams, frame);
}

bool APS5_VABI HasOneRef_nid_no_patch(const WebRtcAudioMixerImpl* mixer) {
    return mixer->refCount.load(std::memory_order_acquire) == 1;
}

void* const MixerVtable[] = {
    nullptr, nullptr,
    reinterpret_cast<void*>(&AddRef_nid_no_patch), reinterpret_cast<void*>(&Release_nid_no_patch),
    reinterpret_cast<void*>(&Destroy_nid_no_patch), reinterpret_cast<void*>(&Delete_nid_no_patch),
    reinterpret_cast<void*>(&AddSource_nid_no_patch), reinterpret_cast<void*>(&RemoveSource_nid_no_patch),
    reinterpret_cast<void*>(&Mix_nid_no_patch), reinterpret_cast<void*>(&HasOneRef_nid_no_patch),
};

static_assert(sizeof(MixerVtable) / sizeof(void*) == 10);

void InitializeMutex(PthreadMutex* mutex) {
    PthreadMutexattr attribute = nullptr;
    Check(pthread_mutexattr_init_nid_postfix(&attribute), "pthread_mutexattr_init");
    int initialized = 0;
    try {
        initialized = pthread_mutex_init_nid_postfix(mutex, &attribute);
    } catch (...) {
        pthread_mutexattr_destroy_nid_postfix(&attribute);
        throw;
    }
    const int destroyed = pthread_mutexattr_destroy_nid_postfix(&attribute);
    Check(initialized, "pthread_mutex_init");
    if (destroyed != 0) {
        pthread_mutex_destroy_nid_postfix(mutex);
        Check(destroyed, "pthread_mutexattr_destroy");
    }
}

bool WritableResult(WebRtcAudioMixerImpl** result) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(result, sizeof(*result));
        writable = guard.Open() && GuestWritable_nid_no_patch(result, sizeof(*result));
    }
    errno = savedErrno;
    return writable;
}

}

extern "C" {

WebRtcAudioMixerImpl** APS5_VABI _ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(WebRtcAudioMixerImpl** result) {
    if (!result || !WritableResult(result))
        throw std::invalid_argument("AudioMixerImpl::Create requires a writable result");
    auto* calculator = static_cast<WebRtcOutputRateCalculator*>(_Znwm_nid_postfix(sizeof(WebRtcOutputRateCalculator)));
    calculator->vtable = CalculatorVtable + 2;
    WebRtcAudioMixerImpl* mixer = nullptr;
    try {
        mixer = static_cast<WebRtcAudioMixerImpl*>(_Znwm_nid_postfix(sizeof(WebRtcAudioMixerImpl)));
    } catch (...) {
        _ZdlPv_nid_postfix(calculator);
        throw;
    }
    std::memset(static_cast<void*>(mixer), 0, sizeof(*mixer));
    mixer->vtable = MixerVtable + 2;
    try {
        InitializeMutex(&mixer->mutex);
    } catch (...) {
        _ZdlPv_nid_postfix(mixer);
        _ZdlPv_nid_postfix(calculator);
        throw;
    }
    mixer->outputRateCalculator = calculator;
    try {
        mixer->helperContainers = static_cast<WebRtcAudioMixerHelperContainers*>(_Znwm_nid_postfix(sizeof(WebRtcAudioMixerHelperContainers)));
        std::memset(static_cast<void*>(mixer->helperContainers), 0, sizeof(WebRtcAudioMixerHelperContainers));
        _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(&mixer->frameCombiner, true);
    } catch (...) {
        if (mixer->helperContainers)
            _ZdlPv_nid_postfix(mixer->helperContainers);
        pthread_mutex_destroy_nid_postfix(&mixer->mutex);
        _ZdlPv_nid_postfix(mixer);
        _ZdlPv_nid_postfix(calculator);
        throw;
    }
    mixer->refCount.store(1, std::memory_order_relaxed);
    bool published = false;
    try {
        published = GuestPtr<WebRtcAudioMixerImpl*>(result).CopyOut(mixer);
    } catch (...) {
        Delete_nid_no_patch(mixer);
        throw;
    }
    if (!published) {
        Delete_nid_no_patch(mixer);
        throw std::invalid_argument("AudioMixerImpl::Create requires a writable result");
    }
    return result;
}

}
