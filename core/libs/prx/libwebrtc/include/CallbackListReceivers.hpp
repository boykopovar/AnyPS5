#pragma once

#include <cstddef>
#include <cstdint>

struct WebRtcCallbackListReceivers {
    void* begin;
    void* end;
    void* capacity;
    std::uint8_t sendInProgress;
};

static_assert(sizeof(WebRtcCallbackListReceivers) == 32);
static_assert(alignof(WebRtcCallbackListReceivers) == 8);
static_assert(offsetof(WebRtcCallbackListReceivers, begin) == 0);
static_assert(offsetof(WebRtcCallbackListReceivers, end) == 8);
static_assert(offsetof(WebRtcCallbackListReceivers, capacity) == 16);
static_assert(offsetof(WebRtcCallbackListReceivers, sendInProgress) == 24);

struct WebRtcCallbackListCallback {
    const void* removalTag;
    alignas(16) unsigned char function[32];
    void* call;
    void* destroy;
};

static_assert(sizeof(WebRtcCallbackListCallback) == 64);
static_assert(alignof(WebRtcCallbackListCallback) == 16);
static_assert(offsetof(WebRtcCallbackListCallback, function) == 16);
static_assert(offsetof(WebRtcCallbackListCallback, call) == 48);
static_assert(offsetof(WebRtcCallbackListCallback, destroy) == 56);
