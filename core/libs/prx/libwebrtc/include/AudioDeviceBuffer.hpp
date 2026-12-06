#pragma once

#include "SceTypes.hpp"
#include "prx/libwebrtc/include/VideoFrame.hpp"

#include <cstddef>
#include <cstdint>

struct WebRtcAudioTransport;
struct WebRtcTaskQueueBase;
struct WebRtcTaskQueueFactory;

struct WebRtcAudioDeviceBufferSamples {
    std::uint64_t size;
    std::uint64_t capacity;
    std::int16_t* data;
};

struct WebRtcAudioDeviceBufferStats {
    std::uint64_t recCallbacks;
    std::uint64_t playCallbacks;
    std::uint64_t recSamples;
    std::uint64_t playSamples;
    std::int16_t maxRecLevel;
    std::int16_t maxPlayLevel;
};

struct WebRtcTimestampAligner {
    std::int32_t framesSeen;
    std::int64_t offsetUs;
    std::int64_t clipBiasUs;
    std::int64_t prevTranslatedTimeUs;
    std::int64_t prevTimeOffsetUs;
};

struct WebRtcAudioDeviceBuffer {
    const void* vtable;
    std::uint8_t mainThreadChecker;
    PthreadMutex lock;
    WebRtcTaskQueueBase* taskQueue;
    WebRtcAudioTransport* audioTransportCallback;
    std::uint32_t recordingSampleRate;
    std::uint32_t playoutSampleRate;
    std::uint64_t recordingChannels;
    std::uint64_t playoutChannels;
    bool playing;
    bool recording;
    WebRtcAudioDeviceBufferSamples playBuffer;
    WebRtcAudioDeviceBufferSamples recBuffer;
    bool typingStatus;
    std::int32_t playDelayMs;
    std::int32_t recDelayMs;
    WebRtcOptionalInt64 captureTimestampNs;
    WebRtcOptionalInt64 alignOffsyncEstimationTime;
    std::uint64_t numStatReports;
    std::int64_t lastTimerTaskTime;
    std::int16_t recStatCount;
    std::int16_t playStatCount;
    std::int64_t playStartTime;
    std::int64_t recStartTime;
    WebRtcAudioDeviceBufferStats stats;
    WebRtcAudioDeviceBufferStats lastStats;
    bool onlySilenceRecorded;
    bool logStats;
    WebRtcTimestampAligner timestampAligner;
};

static_assert(sizeof(PthreadMutex) == 8);
static_assert(sizeof(WebRtcOptionalInt64) == 16);
static_assert(offsetof(WebRtcOptionalInt64, engaged) == 8);
static_assert(sizeof(WebRtcAudioDeviceBufferSamples) == 24);
static_assert(offsetof(WebRtcAudioDeviceBufferSamples, capacity) == 8);
static_assert(offsetof(WebRtcAudioDeviceBufferSamples, data) == 16);
static_assert(sizeof(WebRtcAudioDeviceBufferStats) == 40);
static_assert(offsetof(WebRtcAudioDeviceBufferStats, maxRecLevel) == 32);
static_assert(offsetof(WebRtcAudioDeviceBufferStats, maxPlayLevel) == 34);
static_assert(sizeof(WebRtcTimestampAligner) == 40);
static_assert(offsetof(WebRtcTimestampAligner, offsetUs) == 8);
static_assert(offsetof(WebRtcTimestampAligner, prevTranslatedTimeUs) == 24);
static_assert(offsetof(WebRtcTimestampAligner, prevTimeOffsetUs) == 32);
static_assert(sizeof(WebRtcAudioDeviceBuffer) == 336);
static_assert(offsetof(WebRtcAudioDeviceBuffer, vtable) == 0);
static_assert(offsetof(WebRtcAudioDeviceBuffer, mainThreadChecker) == 8);
static_assert(offsetof(WebRtcAudioDeviceBuffer, lock) == 16);
static_assert(offsetof(WebRtcAudioDeviceBuffer, taskQueue) == 24);
static_assert(offsetof(WebRtcAudioDeviceBuffer, audioTransportCallback) == 32);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recordingSampleRate) == 40);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playoutSampleRate) == 44);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recordingChannels) == 48);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playoutChannels) == 56);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playing) == 64);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recording) == 65);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playBuffer) == 72);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recBuffer) == 96);
static_assert(offsetof(WebRtcAudioDeviceBuffer, typingStatus) == 120);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playDelayMs) == 124);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recDelayMs) == 128);
static_assert(offsetof(WebRtcAudioDeviceBuffer, captureTimestampNs) == 136);
static_assert(offsetof(WebRtcAudioDeviceBuffer, alignOffsyncEstimationTime) == 152);
static_assert(offsetof(WebRtcAudioDeviceBuffer, numStatReports) == 168);
static_assert(offsetof(WebRtcAudioDeviceBuffer, lastTimerTaskTime) == 176);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recStatCount) == 184);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playStatCount) == 186);
static_assert(offsetof(WebRtcAudioDeviceBuffer, playStartTime) == 192);
static_assert(offsetof(WebRtcAudioDeviceBuffer, recStartTime) == 200);
static_assert(offsetof(WebRtcAudioDeviceBuffer, stats) == 208);
static_assert(offsetof(WebRtcAudioDeviceBuffer, lastStats) == 248);
static_assert(offsetof(WebRtcAudioDeviceBuffer, onlySilenceRecorded) == 288);
static_assert(offsetof(WebRtcAudioDeviceBuffer, logStats) == 289);
static_assert(offsetof(WebRtcAudioDeviceBuffer, timestampAligner) == 296);
