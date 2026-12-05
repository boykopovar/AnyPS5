#pragma once

#include <cstddef>
#include <cstdint>

struct WebRtcAudioTransport;

struct WebRtcAudioDeviceBuffer {
    const void* vtable;
    std::uint8_t mainThreadChecker;
    std::uint8_t reserved0[7];
    std::uint64_t lock;
    std::uint64_t taskQueue;
    WebRtcAudioTransport* audioTransportCallback;
    std::uint32_t recordingSampleRate;
    std::uint32_t playoutSampleRate;
    std::uint64_t recordingChannels;
    std::uint64_t playoutChannels;
    bool playing;
    bool recording;
};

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
