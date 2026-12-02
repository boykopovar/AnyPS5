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

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

WebRtcSigslotSignal* Signal(WebRtcNetwork* network, std::size_t offset) {
    return reinterpret_cast<WebRtcSigslotSignal*>(reinterpret_cast<std::uintptr_t>(network) + offset);
}

bool WellFormedAllocation(const void* storage, std::size_t bytes) {
    void* allocation = nullptr;
    return bytes < GuestStringStorage::LargeAllocation ||
           (GuestPtr<void* const>(static_cast<void* const*>(storage) - 1).CopyIn(allocation) && allocation);
}

bool WellFormed(const WebRtcGuestString& string) {
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity)
        return false;
    if (string.capacity == WebRtcGuestStringInlineCapacity)
        return true;
    if (!string.pointer || string.capacity == std::numeric_limits<std::uint64_t>::max())
        return false;
    return WellFormedAllocation(string.pointer, string.capacity + 1);
}

void Release(const WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
}

bool WellFormedAddresses(const WebRtcNetwork& network) {
    const auto begin = reinterpret_cast<std::uintptr_t>(network.ipsBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(network.ipsEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(network.ipsCapacity);
    if (!begin)
        return !end && !capacity;
    return begin <= end && end <= capacity && (end - begin) % sizeof(WebRtcInterfaceAddress) == 0 &&
           (capacity - begin) % sizeof(WebRtcInterfaceAddress) == 0 && WellFormedAllocation(network.ipsBegin, capacity - begin);
}

std::size_t AddressBytes(const WebRtcNetwork& network) {
    return reinterpret_cast<std::uintptr_t>(network.ipsCapacity) - reinterpret_cast<std::uintptr_t>(network.ipsBegin);
}

}

extern "C" {

void APS5_VABI _ZN3rtc7NetworkD1Ev_nid_postfix(WebRtcNetwork* network) {
    if (!network)
        throw std::invalid_argument("rtc::Network::~Network requires a network");
    WebRtcNetwork image{};
    if (!GuestPtr<const WebRtcNetwork>(network).CopyIn(image))
        throw std::invalid_argument("rtc::Network::~Network requires a readable network");
    if (!WellFormedAddresses(image) || !WellFormed(image.key) || !WellFormed(image.description) || !WellFormed(image.name))
        throw std::invalid_argument("rtc::Network::~Network requires a well-formed network");
    WebRtcSigslotCheckSignal(Signal(network, offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)));
    WebRtcSigslotCheckSignal(Signal(network, offsetof(WebRtcNetwork, signalTypeChanged)));
    GuestStringStorage::Deallocate(image.ipsBegin, AddressBytes(image));
    Release(image.key);
    Release(image.description);
    Release(image.name);
    WebRtcSigslotDestroySignal(Signal(network, offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)));
    WebRtcSigslotDestroySignal(Signal(network, offsetof(WebRtcNetwork, signalTypeChanged)));
}

}
