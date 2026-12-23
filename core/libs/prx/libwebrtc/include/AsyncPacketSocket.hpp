#pragma once

#include "prx/libwebrtc/include/CallbackListReceivers.hpp"
#include "prx/libwebrtc/include/Sigslot.hpp"
#include "prx/libwebrtc/include/Thread.hpp"

#include <cstddef>

struct WebRtcAsyncPacketSocket {
    WebRtcSigslotHasSlots slots;
    WebRtcSigslotSignal signalSentPacket;
    WebRtcSigslotSignal signalReadyToSend;
    WebRtcSigslotSignal signalAddressReady;
    WebRtcSigslotSignal signalConnect;
    WebRtcCallbackListReceivers onClose;
    WebRtcAnyInvocable receivedPacketCallback;
};

static_assert(sizeof(WebRtcAsyncPacketSocket) == 352);
static_assert(alignof(WebRtcAsyncPacketSocket) == 16);
static_assert(offsetof(WebRtcAsyncPacketSocket, signalSentPacket) == 56);
static_assert(offsetof(WebRtcAsyncPacketSocket, signalReadyToSend) == 112);
static_assert(offsetof(WebRtcAsyncPacketSocket, signalAddressReady) == 168);
static_assert(offsetof(WebRtcAsyncPacketSocket, signalConnect) == 224);
static_assert(offsetof(WebRtcAsyncPacketSocket, onClose) == 280);
static_assert(offsetof(WebRtcAsyncPacketSocket, receivedPacketCallback) == 320);
