/*
 *  Copyright 2015 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright 2020 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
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

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/async_packet_socket.cc */
/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/callback_list.cc */
/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/ip_address.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

constexpr std::size_t GetLocalAddressSlot = 2;
constexpr std::uint8_t AnyInvocableDispose = 1;
constexpr std::uint64_t Ipv4OverheadBytes = 20;
constexpr std::uint64_t Ipv6OverheadBytes = 40;
constexpr std::size_t SignalOffsets[] = {
    offsetof(WebRtcAsyncPacketSocket, signalConnect),
    offsetof(WebRtcAsyncPacketSocket, signalAddressReady),
    offsetof(WebRtcAsyncPacketSocket, signalReadyToSend),
    offsetof(WebRtcAsyncPacketSocket, signalSentPacket),
};

using AnyInvocableManager = decltype(WebRtcAnyInvocable::manager);
using ReceivedPacketInvoker = void (APS5_VABI*)(WebRtcAnyInvocableState* state, WebRtcAsyncPacketSocket* socket, const void* packet);
using UntypedFunctionDelete = void (APS5_VABI*)(void* function);
using GetLocalAddressFunction = void (APS5_VABI*)(WebRtcSocketAddress* result, const WebRtcAsyncPacketSocket* socket);

template <typename T>
T* Field(const void* object, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(object) + offset);
}

template <typename T>
T Read(const void* address, const char* message) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value))
        throw std::invalid_argument(message);
    return value;
}

template <typename T>
void Write(void* address, const T& value, const char* message) {
    if (!GuestPtr<T>(address).CopyOut(value))
        throw std::invalid_argument(message);
}

WebRtcAnyInvocable* ReceivedPacketCallback(const WebRtcAsyncPacketSocket* socket) {
    return Field<WebRtcAnyInvocable>(socket, offsetof(WebRtcAsyncPacketSocket, receivedPacketCallback));
}

WebRtcSigslotSignal* Signal(WebRtcAsyncPacketSocket* socket, std::size_t offset) {
    return Field<WebRtcSigslotSignal>(socket, offset);
}

AnyInvocableManager PacketCallbackManager(WebRtcAsyncPacketSocket* socket) {
    auto* callback = ReceivedPacketCallback(socket);
    const auto manager = Read<AnyInvocableManager>(Field<AnyInvocableManager>(callback, offsetof(WebRtcAnyInvocable, manager)),
                                                   "rtc::AsyncPacketSocket::~AsyncPacketSocket requires a readable packet callback");
    if (!manager)
        throw std::invalid_argument("rtc::AsyncPacketSocket::~AsyncPacketSocket requires a packet callback manager");
    return manager;
}

WebRtcCallbackListReceivers CloseCallbacks(WebRtcAsyncPacketSocket* socket) {
    const auto receivers = Read<WebRtcCallbackListReceivers>(Field<WebRtcCallbackListReceivers>(socket, offsetof(WebRtcAsyncPacketSocket, onClose)),
                                                             "rtc::AsyncPacketSocket::~AsyncPacketSocket requires readable close callbacks");
    if (receivers.sendInProgress != 0)
        throw std::runtime_error("webrtc::callback_list_impl::CallbackListReceivers::~CallbackListReceivers: RTC_CHECK(!send_in_progress_) failed");
    const auto begin = reinterpret_cast<std::uintptr_t>(receivers.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(receivers.end);
    const auto capacity = reinterpret_cast<std::uintptr_t>(receivers.capacity);
    const bool wellFormed = begin ? begin <= end && end <= capacity && (end - begin) % sizeof(WebRtcCallbackListCallback) == 0 &&
                                        (capacity - begin) % sizeof(WebRtcCallbackListCallback) == 0
                                  : !end && !capacity;
    void* allocation = nullptr;
    if (!wellFormed || (begin && capacity - begin >= GuestStringStorage::LargeAllocation &&
                        (!GuestPtr<void* const>(reinterpret_cast<void* const*>(begin) - 1).CopyIn(allocation) || !allocation)))
        throw std::invalid_argument("rtc::AsyncPacketSocket::~AsyncPacketSocket requires well-formed close callbacks");
    for (auto callback = begin; callback != end; callback += sizeof(WebRtcCallbackListCallback))
        Read<WebRtcCallbackListCallback>(reinterpret_cast<const void*>(callback), "rtc::AsyncPacketSocket::~AsyncPacketSocket requires a readable close callback");
    return receivers;
}

void DestroyCloseCallbacks(const WebRtcCallbackListReceivers& receivers) {
    const auto begin = reinterpret_cast<std::uintptr_t>(receivers.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(receivers.end);
    for (auto callback = end; callback != begin;) {
        callback -= sizeof(WebRtcCallbackListCallback);
        const auto destroy = Read<void*>(Field<void*>(reinterpret_cast<void*>(callback), offsetof(WebRtcCallbackListCallback, destroy)),
                                         "rtc::AsyncPacketSocket::~AsyncPacketSocket requires a readable close callback");
        if (destroy)
            reinterpret_cast<UntypedFunctionDelete>(destroy)(Field<void>(reinterpret_cast<void*>(callback), offsetof(WebRtcCallbackListCallback, function)));
    }
    GuestStringStorage::Deallocate(receivers.begin, reinterpret_cast<std::uintptr_t>(receivers.capacity) - begin);
}

std::uint64_t Overhead(std::int32_t family) {
    if (family == WebRtcAfInet)
        return Ipv4OverheadBytes;
    if (family == WebRtcAfInet6)
        return Ipv6OverheadBytes;
    return 0;
}

bool WellFormed(const WebRtcGuestString& hostname) {
    if (hostname.capacity < WebRtcGuestStringInlineCapacity || hostname.size > hostname.capacity)
        return false;
    if (hostname.capacity == WebRtcGuestStringInlineCapacity)
        return true;
    if (!hostname.pointer || hostname.capacity == std::numeric_limits<std::uint64_t>::max())
        return false;
    void* allocation = nullptr;
    return hostname.capacity + 1 < GuestStringStorage::LargeAllocation ||
           (GuestPtr<void* const>(reinterpret_cast<void* const*>(hostname.pointer) - 1).CopyIn(allocation) && allocation);
}

void ReleaseHostname(const WebRtcGuestString& hostname) {
    if (hostname.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(hostname.pointer, hostname.capacity + 1);
}

}

extern "C" {

void APS5_VABI _ZN3rtc17AsyncPacketSocketD2Ev_nid_postfix(WebRtcAsyncPacketSocket* socket) {
    if (!socket)
        throw std::invalid_argument("rtc::AsyncPacketSocket::~AsyncPacketSocket requires a socket");
    const auto manager = PacketCallbackManager(socket);
    CloseCallbacks(socket);
    for (const auto offset : SignalOffsets)
        WebRtcSigslotCheckSignal(Signal(socket, offset));
    auto* slots = Field<WebRtcSigslotHasSlots>(socket, offsetof(WebRtcAsyncPacketSocket, slots));
    WebRtcSigslotCheckHasSlots(slots);
    auto* state = Field<WebRtcAnyInvocableState>(ReceivedPacketCallback(socket), offsetof(WebRtcAnyInvocable, state));
    manager(AnyInvocableDispose, state, state);
    const auto receivers = CloseCallbacks(socket);
    for (const auto offset : SignalOffsets)
        WebRtcSigslotCheckSignal(Signal(socket, offset));
    WebRtcSigslotCheckHasSlots(slots);
    DestroyCloseCallbacks(receivers);
    for (const auto offset : SignalOffsets)
        WebRtcSigslotDestroySignal(Signal(socket, offset));
    WebRtcSigslotDestroyHasSlots(slots);
}

void APS5_VABI _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(WebRtcAsyncPacketSocket* socket, const void* packet) {
    if (!socket || !packet)
        throw std::invalid_argument("rtc::AsyncPacketSocket::NotifyPacketReceived requires a socket and a packet");
    auto* callback = ReceivedPacketCallback(socket);
    const auto invoker = Read<void*>(Field<void*>(callback, offsetof(WebRtcAnyInvocable, invoker)),
                                     "rtc::AsyncPacketSocket::NotifyPacketReceived requires a readable packet callback");
    if (!invoker)
        return;
    reinterpret_cast<ReceivedPacketInvoker>(invoker)(Field<WebRtcAnyInvocableState>(callback, offsetof(WebRtcAnyInvocable, state)), socket, packet);
}

void APS5_VABI _ZN3rtc33CopySocketInformationToPacketInfoEmRKNS_17AsyncPacketSocketEPNS_10PacketInfoE_nid_postfix(
    std::size_t packetSizeBytes, const WebRtcAsyncPacketSocket* socket, WebRtcPacketInfo* info) {
    if (!socket || !info)
        throw std::invalid_argument("rtc::CopySocketInformationToPacketInfo requires a socket and a packet info");
    Write<std::uint64_t>(Field<std::uint64_t>(info, offsetof(WebRtcPacketInfo, packetSizeBytes)), packetSizeBytes,
                         "rtc::CopySocketInformationToPacketInfo requires a writable packet info");
    const auto vtable = Read<void* const*>(socket, "rtc::CopySocketInformationToPacketInfo requires a readable socket");
    if (!vtable)
        throw std::invalid_argument("rtc::CopySocketInformationToPacketInfo requires a socket vtable");
    const auto getLocalAddress = Read<void*>(vtable + GetLocalAddressSlot, "rtc::CopySocketInformationToPacketInfo requires a readable GetLocalAddress");
    if (!getLocalAddress)
        throw std::invalid_argument("rtc::CopySocketInformationToPacketInfo requires GetLocalAddress");
    WebRtcSocketAddress address{};
    reinterpret_cast<GetLocalAddressFunction>(getLocalAddress)(&address, socket);
    if (!WellFormed(address.hostname))
        throw std::invalid_argument("rtc::CopySocketInformationToPacketInfo: GetLocalAddress returned a malformed hostname");
    try {
        Write<std::uint64_t>(Field<std::uint64_t>(info, offsetof(WebRtcPacketInfo, ipOverheadBytes)), Overhead(address.ip.family),
                             "rtc::CopySocketInformationToPacketInfo requires a writable packet info");
    } catch (...) {
        ReleaseHostname(address.hostname);
        throw;
    }
    ReleaseHostname(address.hostname);
}

}
