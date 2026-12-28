#pragma once

#include "SceTypes.hpp"
#include "prx/libwebrtc/include/AudioFrame.hpp"
#include "prx/libwebrtc/include/FrameCombiner.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

struct WebRtcAudioMixerSource {
    const void* vtable;
};

struct WebRtcAudioMixerSourceStatus {
    WebRtcAudioMixerSource* audioSource;
    WebRtcAudioFrame audioFrame;
};

struct WebRtcAudioMixerHelperContainers {
    WebRtcAudioFrame** audioToMixFirst;
    WebRtcAudioFrame** audioToMixLast;
    WebRtcAudioFrame** audioToMixEnd;
    std::int32_t* preferredRatesFirst;
    std::int32_t* preferredRatesLast;
    std::int32_t* preferredRatesEnd;
};

struct WebRtcOutputRateCalculator {
    const void* vtable;
};

struct WebRtcAudioMixerImpl {
    const void* vtable;
    PthreadMutex mutex;
    WebRtcOutputRateCalculator* outputRateCalculator;
    WebRtcAudioMixerSourceStatus** sourcesFirst;
    WebRtcAudioMixerSourceStatus** sourcesLast;
    WebRtcAudioMixerSourceStatus** sourcesEnd;
    WebRtcAudioMixerHelperContainers* helperContainers;
    WebRtcFrameCombiner frameCombiner;
    std::size_t maxSourceCountEver;
    std::atomic<std::int32_t> refCount;
};

static_assert(sizeof(WebRtcAudioMixerSourceStatus) == 15464);
static_assert(offsetof(WebRtcAudioMixerSourceStatus, audioFrame) == 8);
static_assert(sizeof(WebRtcAudioMixerHelperContainers) == 48);
static_assert(offsetof(WebRtcAudioMixerImpl, mutex) == 8);
static_assert(offsetof(WebRtcAudioMixerImpl, outputRateCalculator) == 16);
static_assert(offsetof(WebRtcAudioMixerImpl, sourcesFirst) == 24);
static_assert(offsetof(WebRtcAudioMixerImpl, helperContainers) == 48);
static_assert(offsetof(WebRtcAudioMixerImpl, frameCombiner) == 56);
static_assert(offsetof(WebRtcAudioMixerImpl, maxSourceCountEver) == 17560);
static_assert(offsetof(WebRtcAudioMixerImpl, refCount) == 17568);
static_assert(sizeof(WebRtcAudioMixerImpl) == 17576);
