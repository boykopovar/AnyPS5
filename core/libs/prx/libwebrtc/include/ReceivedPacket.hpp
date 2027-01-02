#pragma once

#include "prx/libwebrtc/include/SocketAddress.hpp"
#include "prx/libwebrtc/include/VideoFrame.hpp"

#include <cstddef>
#include <cstdint>

struct WebRtcByteView {
    const std::uint8_t* data;
    std::size_t size;
};

struct WebRtcReceivedPacket {
    WebRtcByteView payload;
    WebRtcOptionalInt64 arrivalTimeUs;
    const WebRtcSocketAddress* sourceAddress;
    std::int32_t ecn;
    std::int32_t decryptionInfo;
};

static_assert(sizeof(WebRtcByteView) == 16);
static_assert(sizeof(WebRtcReceivedPacket) == 48);
static_assert(offsetof(WebRtcReceivedPacket, arrivalTimeUs) == 16);
static_assert(offsetof(WebRtcReceivedPacket, sourceAddress) == 32);
static_assert(offsetof(WebRtcReceivedPacket, ecn) == 40);
static_assert(offsetof(WebRtcReceivedPacket, decryptionInfo) == 44);
